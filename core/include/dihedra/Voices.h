// Dihedra: the voices. The drone underneath each instrument, and the notes
// fingers strike. All of it runs on the audio thread: no allocation, locks
// or calls out of C++.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

#include "dihedra/Controls.h"
#include "dihedra/Stroke.h"
#include "dihedra/Touches.h"
#include "dihedra/Tuning.h"
#include "dihedra/eurorack/FMEngine.h"
#include "dihedra/eurorack/LowPassGate.h"
#include "dihedra/eurorack/ModalVoice.h"
#include "dihedra/eurorack/StringVoice.h"

namespace dihedra {

inline constexpr float kVoiceSampleRate = 48000.0f;
// The most samples one render() call takes, as in Plaits.
inline constexpr size_t kMaxFrames = 24;

// The FM feedback for a thumb push from 0 to 1. Rough feedback pulls every
// whole-number k above 1 flat, by about the fourth power of the feedback:
// it bends the modulator's frequency by its square times the carrier's
// mean, which grows with it too. So the feedback is the push's fourth root,
// and the drift, and the beating it brings, grow evenly with the push.
inline float roughFeedback(float push) {
  return tuning::kRoughFeedback * std::sqrt(std::sqrt(std::clamp(push, 0.0f, 1.0f)));
}

// Upstream's structure for the fold's k: the material. k = 1 is harmonic,
// and each detent a step stiffer.
inline float bellStructure(float k) {
  const float t = std::clamp((k - 1.0f) / static_cast<float>(tuning::kMaxK - 1), 0.0f, 1.0f);
  return tuning::kBellStructureFlat + t * (tuning::kStructureFolded - tuning::kBellStructureFlat);
}

inline float stringStructure(float k) {
  const float t = std::clamp((k - 1.0f) / static_cast<float>(tuning::kMaxK - 1), 0.0f, 1.0f);
  return tuning::kStringStructureFlat +
         t * (tuning::kStructureFolded - tuning::kStringStructureFlat);
}

// How long bells and strings ring, as upstream's damping, for the thumb's push.
inline float ringDamping(float push) {
  return tuning::kRingDamping +
         std::clamp(push, 0.0f, 1.0f) * (tuning::kLongDamping - tuning::kRingDamping);
}

// FM depth in turns for the fold, 1.8 radians at k = 1. A lower depth for
// higher ratios keeps the brightness roughly even.
inline float fmDepth(float k, float fine) {
  return (0.2865f / std::sqrt(std::max(k, 1.0f))) * (1.0f + 0.45f * fine);
}

// A slow swell in the drones, once every 14 seconds or so.
class Breath {
 public:
  float step(size_t n) {
    constexpr float kTwoPi = 6.28318530718f;
    phase_ += tuning::kBreathHz * static_cast<float>(n) / kVoiceSampleRate;
    if (phase_ >= 1.0f) phase_ -= 1.0f;
    return 1.0f + 0.2f * std::sin(kTwoPi * phase_);
  }

 private:
  float phase_ = 0.0f;
};

// The glass's drone: a stereo pair of the eurorack two-operator FM engine,
// detuned slightly for width, each with its voice an octave down mixed in.
// The modulator runs at k times the carrier, so the spectrum is harmonic
// exactly when k is a whole number, the same condition under which the
// kaleidoscope closes without a seam.
class FMDrone {
 public:
  void init() {
    for (eurorack::FMEngine& voice : voices_) voice.init();
    breath_ = Breath{};
  }

  // Writes n samples (at most kMaxFrames). The voices glide to k, fine and
  // feedback across the block.
  void render(float* left, float* right, size_t n, float k, float fine, float feedback) {
    const float detune[2] = {1.0f - tuning::kDetune, 1.0f + tuning::kDetune};
    const float amount = fmDepth(k, fine) * breath_.step(n);

    // Frequencies in turns per oversampled step.
    const float step = 1.0f / (static_cast<float>(eurorack::kOversampling) * kVoiceSampleRate);
    float carrier[2][kMaxFrames];
    float sub[2][kMaxFrames];
    for (int ch = 0; ch < 2; ++ch) {
      const float fc = tuning::kRootHz * detune[ch] * step;
      voices_[ch].render(fc, fc * k, amount, feedback, carrier[ch], sub[ch], n);
    }
    for (size_t i = 0; i < n; ++i) {
      left[i] = (carrier[0][i] + tuning::kSubLevel * sub[0][i]) * tuning::kOutputLevel;
      right[i] = (carrier[1][i] + tuning::kSubLevel * sub[1][i]) * tuning::kOutputLevel;
    }
  }

 private:
  // Upstream lowers the FM depth for modulators above about 2 kHz to limit
  // aliasing. Dihedra's stay below that, so the taming is left out.
  static_assert(tuning::kRootHz * (1.0f + tuning::kDetune) * tuning::kMaxK < 2000.0f);

  eurorack::FMEngine voices_[2];
  Breath breath_;
};

// The drone under bells or strings: a stereo pair of resonators at the root,
// excited by sparse dust, as upstream's are with nothing in TRIGGER. Each
// side has its own dust, which makes the width.
template <typename Voice>
class DustDrone {
 public:
  void init(uint32_t seed) {
    for (int ch = 0; ch < 2; ++ch) {
      voices_[ch].init();
      voices_[ch].seed(seed + 977u * static_cast<uint32_t>(ch));
      limiters_[ch].init();
    }
    breath_ = Breath{};
  }

  void render(float* left, float* right, size_t n, float structure, float brightness,
              float damping, float level) {
    const float detune[2] = {1.0f - tuning::kDetune, 1.0f + tuning::kDetune};
    const float bright = std::clamp(brightness * breath_.step(n), 0.0f, 1.0f);
    float* outs[2] = {left, right};
    for (int ch = 0; ch < 2; ++ch) {
      float temp[kMaxFrames];
      float aux[kMaxFrames] = {};
      std::fill(outs[ch], outs[ch] + n, 0.0f);
      const float f0 = tuning::kRootHz * detune[ch] / kVoiceSampleRate;
      voices_[ch].render(true, false, tuning::kBedAccent, f0, structure, bright, damping, temp,
                         outs[ch], aux, n);
      limiters_[ch].process(1.0f, outs[ch], n);
      for (size_t i = 0; i < n; ++i) outs[ch][i] *= level;
    }
  }

 private:
  Voice voices_[2];
  eurorack::Limiter limiters_[2];
  Breath breath_;
};

// What every note shares in a block.
struct NoteShared {
  float k = 1.0f;
  float fine = 0.0f;
  float feedback = 0.0f;  // the glass's rough feedback
  float push = 0.0f;      // the thumb's push, 0 to 1
};

// One finger's note. A new strike takes over the voice; if it is still
// ringing it fades out first, over kStealBlocks, so it never clicks.
class NoteVoice {
 public:
  static constexpr int kStealBlocks = 8;  // 2 ms

  void init(uint32_t seed) {
    fm_.init();
    envelope_.init();
    gate_.init();
    modal_.init();
    modal_.seed(seed);
    string_.init();
    string_.seed(seed + 1u);
    limiter_.init();
    decay_ = eurorack::gateDecay(tuning::kGlassDecay, tuning::kGlassColour);
    structure_ = bellStructure(1.0f);
  }

  // Reads the voice's strike and stroke for this block.
  void update(uint32_t word, Vec2 stroke, float dt) {
    const Strike s = unpack(word);
    if (s.count != count_) {
      count_ = s.count;
      pending_ = s;
      if (active_ && peak_ > 1e-4f) {
        if (fade_ == 0) fade_ = kStealBlocks;
      } else {
        start(s, stroke);
      }
    } else if (fade_ > 0) {
      pending_.held = s.held;
    } else {
      held_ = s.held;
    }
    stroke_.step(stroke, held_ && fade_ == 0, dt);
    lastStroke_ = stroke;
  }

  // Adds n samples (at most kMaxFrames) into left and right.
  void render(float* left, float* right, size_t n, const NoteShared& shared) {
    if (!active_) return;
    float mono[kMaxFrames] = {};
    const bool strike = strike_;
    strike_ = false;
    const float bow = bowEnergy(stroke_.speed());
    const float f0 = hz_ / kVoiceSampleRate;

    float level = 0.0f;
    switch (instrument_) {
      case Instrument::Glass: {
        const float step =
            1.0f / (static_cast<float>(eurorack::kOversampling) * kVoiceSampleRate);
        const float fc = hz_ * step;
        const float amount =
            fmDepth(shared.k, shared.fine) * (1.0f + tuning::kBowBrightness * bow);
        float carrier[kMaxFrames];
        float sub[kMaxFrames];
        fm_.render(fc, fc * shared.k, amount, shared.feedback, carrier, sub, n);
        for (size_t i = 0; i < n; ++i) mono[i] = carrier[i] + tuning::kSubLevel * sub[i];
        if (strike) envelope_.trigger();
        if (held_ && !envelope_.rampingUp()) {
          const float hold = std::min(tuning::kHoldLevel * (1.0f + tuning::kBowSwell * bow), 1.0f);
          envelope_.processLP(hold, decay_.shortDecay, decay_.decayTail, tuning::kGlassColour);
        } else {
          envelope_.processPing(eurorack::gateAttack(f0), decay_.shortDecay, decay_.decayTail,
                                tuning::kGlassColour);
        }
        gate_.process(envelope_.gain(), envelope_.frequency(), envelope_.hfBleed(), mono, n);
        level = tuning::kGlassNoteLevel;
        break;
      }
      case Instrument::Bells:
      case Instrument::Strings: {
        // Once bowed, the exciter stays on, its dust scaled by the bow, until
        // the next strike; lifting the finger lifts the bow. Upstream's
        // string plucks itself whenever its sustain turns off, so it never
        // does here.
        if (held_ && bow > 0.02f) bowed_ = true;
        const float bowAccent = instrument_ == Instrument::Bells ? tuning::kBellBowAccent
                                                                : tuning::kStringBowAccent;
        const float accent =
            bowed_ ? (held_ ? bowAccent * bow : 0.0f) : tuning::kStrikeAccent;
        dust_ = bowed_ ? accent : 0.0f;
        const float damping = held_ ? std::max(tuning::kHeldDamping, ringDamping(shared.push))
                                    : ringDamping(shared.push);
        float temp[kMaxFrames];
        float aux[kMaxFrames] = {};
        if (instrument_ == Instrument::Bells) {
          // Upstream's modal engine smooths the structure.
          eurorack::onePole(structure_, bellStructure(shared.k), 0.01f);
          const float brightness = std::clamp(
              tuning::kBellBrightness + 0.1f * shared.fine + tuning::kBowExcite * bow, 0.0f, 1.0f);
          modal_.render(bowed_, strike, accent, f0, structure_, brightness, damping, temp, mono,
                        aux, n);
          level = tuning::kBellLevel;
        } else {
          const float brightness =
              std::clamp(tuning::kStringBrightness + 0.1f * shared.fine + tuning::kBowExcite * bow,
                         0.0f, 1.0f);
          // Upstream's string engine squares its timbre for the brightness.
          string_.render(bowed_, strike, accent, f0, stringStructure(shared.k),
                         brightness * brightness, damping, temp, mono, aux, n);
          level = tuning::kStringLevel;
        }
        limiter_.process(1.0f, mono, n);
        break;
      }
    }

    // Fade out a note that's giving way, then start the new one.
    float gain = level;
    float gainStep = 0.0f;
    if (fade_ > 0) {
      const float from = static_cast<float>(fade_) / kStealBlocks;
      const float to = static_cast<float>(fade_ - 1) / kStealBlocks;
      gain = level * from;
      gainStep = level * (to - from) / static_cast<float>(n);
    }
    float peak = 0.0f;
    for (size_t i = 0; i < n; ++i) {
      const float v = mono[i] * gain;
      gain += gainStep;
      left[i] += v * panLeft_;
      right[i] += v * panRight_;
      peak = std::max(peak, std::fabs(v));
    }
    peak_ = peak;

    if (fade_ > 0 && --fade_ == 0) {
      start(pending_, lastStroke_);
    } else if (!held_ && peak < 1e-5f) {
      // Quiet for a tenth of a second: stop rendering it until the next note.
      if (++quietBlocks_ > 400) active_ = false;
    } else {
      quietBlocks_ = 0;
    }
  }

  bool active() const { return active_; }
  bool held() const { return held_; }
  Instrument instrument() const { return instrument_; }
  float hz() const { return hz_; }
  float bow() const { return bowEnergy(stroke_.speed()); }
  // How hard the bow's dust excites a bell or string, as upstream's accent:
  // 0 when nothing bows it.
  float dust() const { return dust_; }
  const Glide& stroke() const { return stroke_; }

 private:
  void start(const Strike& s, Vec2 stroke) {
    instrument_ = s.instrument;
    held_ = s.held;
    hz_ = noteHz(s.note);
    // Equal power, and 1 on each side at the center.
    constexpr float kQuarterPi = 0.785398163f;
    const float angle = (std::clamp(s.pan, -1.0f, 1.0f) + 1.0f) * kQuarterPi;
    panLeft_ = std::cos(angle) * 1.41421356f;
    panRight_ = std::sin(angle) * 1.41421356f;
    stroke_.take(stroke);
    bowed_ = false;
    dust_ = 0.0f;
    strike_ = true;
    active_ = true;
    quietBlocks_ = 0;
    fade_ = 0;
    peak_ = 0.0f;
    switch (instrument_) {
      case Instrument::Glass:
        // The FM engine keeps running; the gate opens from closed.
        envelope_.init();
        gate_.init();
        break;
      case Instrument::Bells:
        modal_.init();
        limiter_.init();
        break;
      case Instrument::Strings:
        string_.reset();
        limiter_.init();
        break;
    }
  }

  eurorack::FMEngine fm_;
  eurorack::LPGEnvelope envelope_;
  eurorack::LowPassGate gate_;
  eurorack::GateDecay decay_{};
  eurorack::ModalVoice modal_;
  eurorack::StringVoice string_;
  eurorack::Limiter limiter_;
  Glide stroke_;
  Vec2 lastStroke_;
  Strike pending_;
  Instrument instrument_ = Instrument::Glass;
  uint32_t count_ = 0;
  float hz_ = tuning::kRootHz;
  float panLeft_ = 1.0f;
  float panRight_ = 1.0f;
  float structure_ = 0.0f;
  float peak_ = 0.0f;
  float dust_ = 0.0f;
  int fade_ = 0;
  int quietBlocks_ = 0;
  bool held_ = false;
  bool bowed_ = false;
  bool strike_ = false;
  bool active_ = false;
};

}  // namespace dihedra
