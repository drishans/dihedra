// Dihedra: real-time audio engine.
//
// render() runs on the audio thread. It never allocates, locks, or calls
// into Objective-C or Swift. Control values arrive through relaxed atomics
// written on the main thread (Controls.h).
#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>

#include "dihedra/Controls.h"
#include "dihedra/HighPass.h"
#include "dihedra/Spring.h"
#include "dihedra/Tuning.h"
#include "dihedra/Voices.h"
#include "dihedra/eurorack/Stmlib.h"

namespace dihedra {

// How much of each instrument's drone, and of its look in the picture, while
// they cross over. Audio and picture step the same springs.
struct Crossfade {
  Spring weights[kInstruments];

  Crossfade() {
    for (int i = 0; i < kInstruments; ++i) {
      weights[i].omega = tuning::kSwitchOmega;
      weights[i].reset(i == 0 ? 1.0f : 0.0f);
    }
  }

  void step(int instrument, float dt) {
    for (int i = 0; i < kInstruments; ++i) {
      weights[i].step(i == instrument ? 1.0f : 0.0f, dt);
    }
  }

  // Never below 0: the spring is critically damped, so it doesn't overshoot,
  // but the clamp keeps a rounding step from inverting a drone.
  float weight(int i) const { return std::clamp(weights[i].value, 0.0f, 1.0f); }
};

// The output bends smoothly toward 1 above 0.9, so the limiter's attack
// never clips.
inline float ceiling(float x) {
  const float a = std::fabs(x);
  if (a <= 0.9f) return x;
  const float y = 0.9f + 0.1f * std::tanh((a - 0.9f) / 0.1f);
  return x < 0.0f ? -y : y;
}

class Engine {
 public:
  // Like Plaits: 48 kHz, in 12-sample blocks.
  static constexpr float kSampleRate = 48000.0f;
  static constexpr size_t kBlockSize = 12;
  static_assert(kBlockSize <= kMaxFrames);
  static_assert(kSampleRate == kVoiceSampleRate);

  Engine() {
    kSpring_.omega = tuning::kSymmetryOmega;
    fineSpring_.omega = tuning::kFineOmega;
    morphSpring_.omega = tuning::kMorphOmega;
    kSpring_.reset(1.0f);
    fineSpring_.reset(0.0f);
    morphSpring_.reset(0.0f);
    drone_.init();
    bellDrone_.init(0x5eed1u);
    stringDrone_.init(0x5eed2u);
    for (int i = 0; i < kVoices; ++i) notes_[i].init(0x1000u + 31u * static_cast<uint32_t>(i));
    for (HighPass& hp : highPass_) hp.init(tuning::kHighPassHz, kSampleRate);
    for (eurorack::Limiter& l : limiters_) l.init();
    bellStructure_ = bellStructure(1.0f);
    gainAttack_ = 1.0f - std::exp(-1.0f / (tuning::kGainAttackSeconds * kSampleRate));
    gainRelease_ = 1.0f - std::exp(-1.0f / (tuning::kGainReleaseSeconds * kSampleRate));
  }

  SharedControls& controls() { return controls_; }

  // Audio thread. right may be null for a mono buffer.
  void render(float* left, float* right, size_t frames) noexcept {
    size_t done = 0;
    while (done < frames) {
      const size_t n = std::min(kBlockSize, frames - done);
      renderBlock(left + done, right ? right + done : nullptr, n);
      done += n;
    }
  }

  // For tests.
  float currentK() const { return kSpring_.value; }
  float currentMorph() const { return morphSpring_.value; }
  float currentGain() const { return gain_; }
  float drone(int instrument) const { return crossfade_.weight(instrument); }
  const NoteVoice& note(int i) const { return notes_[i]; }

 private:
  void renderBlock(float* left, float* right, size_t n) {
    const float dt = static_cast<float>(n) / kSampleRate;
    const float k = kSpring_.step(controls_.kTarget.load(std::memory_order_relaxed), dt);
    const float fine = fineSpring_.step(controls_.fineTarget.load(std::memory_order_relaxed), dt);
    const float push =
        morphSpring_.step(controls_.morphTarget.load(std::memory_order_relaxed), dt);
    const int instrument =
        std::clamp(controls_.instrument.load(std::memory_order_relaxed), 0, kInstruments - 1);
    float from[kInstruments];
    for (int i = 0; i < kInstruments; ++i) from[i] = crossfade_.weight(i);
    crossfade_.step(instrument, dt);

    const NoteShared shared{k, fine, roughFeedback(push), push};

    float mixL[kMaxFrames] = {};
    float mixR[kMaxFrames] = {};

    // The drones, each ramped across the block from its last weight.
    float droneL[kMaxFrames];
    float droneR[kMaxFrames];
    eurorack::onePole(bellStructure_, bellStructure(k), 0.01f);
    for (int i = 0; i < kInstruments; ++i) {
      const float to = crossfade_.weight(i);
      if (from[i] < 1e-5f && to < 1e-5f) continue;
      switch (static_cast<Instrument>(i)) {
        case Instrument::Glass:
          drone_.render(droneL, droneR, n, k, fine, shared.feedback);
          break;
        case Instrument::Bells:
          bellDrone_.render(droneL, droneR, n, bellStructure_,
                            tuning::kBedBrightness + 0.1f * fine, ringDamping(push),
                            tuning::kBellBedLevel);
          break;
        case Instrument::Strings:
          stringDrone_.render(droneL, droneR, n, stringStructure(k),
                              tuning::kBedBrightness + 0.1f * fine, ringDamping(push),
                              tuning::kStringBedLevel);
          break;
      }
      const float step = (to - from[i]) / static_cast<float>(n);
      float w = from[i];
      for (size_t j = 0; j < n; ++j) {
        w += step;
        mixL[j] += droneL[j] * w;
        mixR[j] += droneR[j] * w;
      }
    }

    for (int i = 0; i < kVoices; ++i) {
      const VoiceControls& v = controls_.voices[i];
      const Vec2 stroke = {v.strokeX.load(std::memory_order_relaxed),
                           v.strokeY.load(std::memory_order_relaxed)};
      notes_[i].update(v.strike.load(std::memory_order_relaxed), stroke, dt);
      notes_[i].render(mixL, mixR, n, shared);
    }

    // The gain eases toward its target sample by sample, then the high-pass,
    // a limiter that leaves anything below 0.8 untouched, and the ceiling.
    const float gainTarget = controls_.gainTarget.load(std::memory_order_relaxed);
    const float coeff = gainTarget > gain_ ? gainAttack_ : gainRelease_;
    for (size_t j = 0; j < n; ++j) {
      gain_ += coeff * (gainTarget - gain_);
      mixL[j] *= gain_;
      mixR[j] *= gain_;
    }
    if (right) {
      for (size_t j = 0; j < n; ++j) {
        left[j] = highPass_[0].process(mixL[j]);
        right[j] = highPass_[1].process(mixR[j]);
      }
      limiters_[0].process(kLimiterGain, left, n);
      limiters_[1].process(kLimiterGain, right, n);
      for (size_t j = 0; j < n; ++j) {
        left[j] = ceiling(left[j]);
        right[j] = ceiling(right[j]);
      }
    } else {
      for (size_t j = 0; j < n; ++j) left[j] = highPass_[0].process(0.5f * (mixL[j] + mixR[j]));
      limiters_[0].process(kLimiterGain, left, n);
      for (size_t j = 0; j < n; ++j) left[j] = ceiling(left[j]);
    }
  }

  // The limiter scales by 0.8 after its pre-gain, so 1.25 makes it unity
  // until the peak passes 0.8.
  static constexpr float kLimiterGain = 1.25f;

  SharedControls controls_;
  Spring kSpring_;
  Spring fineSpring_;
  Spring morphSpring_;
  Crossfade crossfade_;
  FMDrone drone_;
  DustDrone<eurorack::ModalVoice> bellDrone_;
  DustDrone<eurorack::StringVoice> stringDrone_;
  NoteVoice notes_[kVoices];
  HighPass highPass_[2];
  eurorack::Limiter limiters_[2];
  float bellStructure_ = 0.0f;
  float gain_ = 0.0f;
  float gainAttack_ = 0.0f;
  float gainRelease_ = 0.0f;
};

}  // namespace dihedra
