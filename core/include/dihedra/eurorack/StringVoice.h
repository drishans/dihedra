// Copyright 2014-2016 Emilie Gillet.
//
// Author: Emilie Gillet (emilie.o.gillet@gmail.com)
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in
// all copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
// THE SOFTWARE.
//
// See http://creativecommons.org/licenses/MIT/ for more information.
//
// -----------------------------------------------------------------------------
//
// Extended Karplus-Strong: a comb filter string with a damping filter, a
// curved bridge or dispersion, excited by a burst of noise or by dust.
//
// Ported to Dihedra from pichenettes/eurorack at f4cfa76: StringVoice from
// plaits/dsp/physical_modelling/string_voice.cc, String from
// plaits/dsp/physical_modelling/string.cc and DelayLine from
// plaits/dsp/physical_modelling/delay_line.h. Upstream's StringEngine
// (plaits/dsp/engine/string_engine.cc) rotates three of these voices; here
// the caller keeps one voice per note instead.
//
// The synthesis is unchanged. The delay lines own their memory rather than
// taking it from an allocator, and the voice owns its random generator,
// which upstream shares between all voices. Header-only. Changes are under
// the same license.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

#include "dihedra/eurorack/ModalVoice.h"
#include "dihedra/eurorack/Stmlib.h"
#include "dihedra/eurorack/Tables.h"

namespace dihedra::eurorack {

inline constexpr float kStringSampleRate = 48000.0f;

template <typename T, size_t maxDelay>
class DelayLine {
 public:
  void reset() {
    std::fill(&line_[0], &line_[maxDelay], T(0));
    writePtr_ = 0;
  }

  void write(const T sample) {
    line_[writePtr_] = sample;
    writePtr_ = (writePtr_ - 1 + maxDelay) % maxDelay;
  }

  T allpass(const T sample, size_t delay, const T coefficient) {
    const T read = line_[(writePtr_ + delay) % maxDelay];
    const T w = sample + coefficient * read;
    write(w);
    return -w * coefficient + read;
  }

  T read(float delay) const {
    const int32_t integral = static_cast<int32_t>(delay);
    const float fractional = delay - static_cast<float>(integral);
    const T a = line_[(writePtr_ + static_cast<size_t>(integral)) % maxDelay];
    const T b = line_[(writePtr_ + static_cast<size_t>(integral) + 1) % maxDelay];
    return a + (b - a) * T(fractional);
  }

  T readHermite(float delay) const {
    const int32_t integral = static_cast<int32_t>(delay);
    const float fractional = delay - static_cast<float>(integral);
    const size_t t = writePtr_ + static_cast<size_t>(integral) + maxDelay;
    const T xm1 = line_[(t - 1) % maxDelay];
    const T x0 = line_[(t) % maxDelay];
    const T x1 = line_[(t + 1) % maxDelay];
    const T x2 = line_[(t + 2) % maxDelay];
    const T c = (x1 - xm1) * 0.5f;
    const T v = x0 - x1;
    const T w = c + v;
    const T a = w + v + (x2 - x0) * 0.5f;
    const T bNeg = w + a;
    const T f = fractional;
    return (((a * f) - bNeg) * f + c) * f + x0;
  }

 private:
  size_t writePtr_ = 0;
  T line_[maxDelay] = {};
};

inline constexpr size_t kDelayLineSize = 1024;

// Comb filter / KS string. A lighter version of the one in the same
// repository's resonator module.
class String {
 public:
  void init() {
    delay_ = 100.0f;
    reset();
  }

  void reset() {
    string_.reset();
    stretch_.reset();
    iirDampingFilter_.init();
    dcBlocker_.init(1.0f - 20.0f / kStringSampleRate);
    dispersionNoise_ = 0.0f;
    curvedBridge_ = 0.0f;
    outSample_[0] = outSample_[1] = 0.0f;
    srcPhase_ = 0.0f;
  }

  // Adds size samples of the string to out, excited by in. f0 in cycles per
  // sample. Below 0 nonLinearity curves the bridge (a buzz), above 0 it
  // stiffens the string (dispersion).
  void process(Random& random, float f0, float nonLinearityAmount, float brightness,
               float damping, const float* in, float* out, size_t size) {
    if (nonLinearityAmount <= 0.0f) {
      processInternal<false>(random, f0, -nonLinearityAmount, brightness, damping, in, out, size);
    } else {
      processInternal<true>(random, f0, nonLinearityAmount, brightness, damping, in, out, size);
    }
  }

 private:
  template <bool dispersion>
  void processInternal(Random& random, float f0, float nonLinearityAmount, float brightness,
                       float damping, const float* in, float* out, size_t size) {
    float delay = 1.0f / f0;
    delay = constrain(delay, 4.0f, static_cast<float>(kDelayLineSize) - 4.0f);

    // If there is not enough delay time in the delay line, we play at the
    // lowest possible note and we upsample on the fly with a shitty linear
    // interpolator. We don't care because it's a corner case (f0 < 11.7Hz)
    float srcRatio = delay * f0;
    if (srcRatio >= 0.9999f) {
      // When we are above 11.7 Hz, we make sure that the linear interpolator
      // does not get in the way.
      srcPhase_ = 1.0f;
      srcRatio = 1.0f;
    }

    float dampingCutoff = std::min(12.0f + damping * damping * 60.0f + brightness * 24.0f, 84.0f);
    float dampingF = std::min(f0 * semitonesToRatio(dampingCutoff), 0.499f);

    // Crossfade to infinite decay.
    if (damping >= 0.95f) {
      const float toInfinite = 20.0f * (damping - 0.95f);
      brightness += toInfinite * (1.0f - brightness);
      dampingF += toInfinite * (0.4999f - dampingF);
      dampingCutoff += toInfinite * (128.0f - dampingCutoff);
    }

    iirDampingFilter_.setFQ<FrequencyApproximation::Fast>(dampingF, 0.5f);

    const float dampingCompensation = interpolate(kSvfShift, dampingCutoff, 1.0f);

    // Linearly interpolate delay time.
    ParameterInterpolator delayModulation(&delay_, delay * dampingCompensation, size);

    const float stretchPoint = nonLinearityAmount * (2.0f - nonLinearityAmount) * 0.225f;
    float stretchCorrection = (160.0f / kStringSampleRate) * delay;
    stretchCorrection = constrain(stretchCorrection, 1.0f, 2.1f);

    const float noiseAmountSqrt =
        nonLinearityAmount > 0.75f ? 4.0f * (nonLinearityAmount - 0.75f) : 0.0f;
    const float noiseAmount = noiseAmountSqrt * noiseAmountSqrt * 0.1f;
    const float noiseFilter = 0.06f + 0.94f * brightness * brightness;

    const float bridgeCurvingSqrt = nonLinearityAmount;
    const float bridgeCurving = bridgeCurvingSqrt * bridgeCurvingSqrt * 0.01f;

    const float apGain = -0.618f * nonLinearityAmount / (0.15f + std::fabs(nonLinearityAmount));

    while (size--) {
      srcPhase_ += srcRatio;
      if (srcPhase_ > 1.0f) {
        srcPhase_ -= 1.0f;

        float d = delayModulation.next();
        float s = 0.0f;

        if constexpr (dispersion) {
          const float noise = random.nextFloat() - 0.5f;
          onePole(dispersionNoise_, noise, noiseFilter);
          d *= 1.0f + dispersionNoise_ * noiseAmount;
        } else {
          d *= 1.0f - curvedBridge_ * bridgeCurving;
        }

        if constexpr (dispersion) {
          const float apDelay = d * stretchPoint;
          const float mainDelay =
              d - apDelay * (0.408f - stretchPoint * 0.308f) * stretchCorrection;
          if (apDelay >= 4.0f && mainDelay >= 4.0f) {
            s = string_.read(mainDelay);
            s = stretch_.allpass(s, static_cast<size_t>(apDelay), apGain);
          } else {
            s = string_.readHermite(d);
          }
        } else {
          s = string_.readHermite(d);
        }

        if constexpr (!dispersion) {
          const float value = std::fabs(s) - 0.025f;
          const float sign = s > 0.0f ? 1.0f : -1.5f;
          curvedBridge_ = (std::fabs(value) + value) * sign;
        }

        s += *in;
        s = constrain(s, -20.0f, +20.0f);

        dcBlocker_.process(&s, 1);
        s = iirDampingFilter_.process<FilterMode::LowPass>(s);
        string_.write(s);

        outSample_[1] = outSample_[0];
        outSample_[0] = s;
      }
      *out++ += crossfade(outSample_[1], outSample_[0], srcPhase_);
      in++;
    }
  }

  DelayLine<float, kDelayLineSize> string_;
  DelayLine<float, kDelayLineSize / 4> stretch_;

  Svf iirDampingFilter_;
  DCBlocker dcBlocker_;

  float delay_ = 100.0f;
  float dispersionNoise_ = 0.0f;
  float curvedBridge_ = 0.0f;

  // Very crappy linear interpolation upsampler used for low pitches that
  // do not fit the delay line. Rarely used.
  float srcPhase_ = 0.0f;
  float outSample_[2] = {};
};

class StringVoice {
 public:
  void init() {
    excitationFilter_.init();
    string_.init();
    remainingNoiseSamples_ = 0;
  }

  void reset() { string_.reset(); }

  void seed(uint32_t seed) { random_.seed(seed); }

  // Adds size samples of the string to out and of the exciter to aux.
  // sustain excites it with dust, as upstream does when nothing is patched
  // into the trigger; otherwise trigger plucks it with a burst of noise one
  // period long. f0 is in cycles per sample; structure, brightness and
  // damping run from 0 to 1. temp holds size samples of scratch.
  void render(bool sustain, bool trigger, float accent, float f0, float structure,
              float brightness, float damping, float* temp, float* out, float* aux,
              size_t size) {
    const float density = brightness * brightness;

    brightness += 0.25f * accent * (1.0f - brightness);
    damping += 0.25f * accent * (1.0f - damping);

    // Synthesize excitation signal.
    if (trigger || sustain) {
      const float range = 72.0f;
      const float f = 4.0f * f0;
      const float cutoff = std::min(
          f * semitonesToRatio((brightness * (2.0f - brightness) - 0.5f) * range), 0.499f);
      const float q = sustain ? 1.0f : 0.5f;
      remainingNoiseSamples_ = static_cast<size_t>(1.0f / f0);
      excitationFilter_.setFQ<FrequencyApproximation::Dirty>(cutoff, q);
    }

    if (sustain) {
      const float dustF = 0.00005f + 0.99995f * density * density;
      for (size_t i = 0; i < size; ++i) {
        temp[i] = dust(random_, dustF) * (8.0f - dustF * 6.0f) * accent;
      }
    } else if (remainingNoiseSamples_) {
      size_t noiseSamples = std::min(remainingNoiseSamples_, size);
      remainingNoiseSamples_ -= noiseSamples;
      size_t tail = size - noiseSamples;
      float* start = temp;
      while (noiseSamples--) {
        *start++ = 2.0f * random_.nextFloat() - 1.0f;
      }
      while (tail--) {
        *start++ = 0.0f;
      }
    } else {
      std::fill(&temp[0], &temp[size], 0.0f);
    }

    excitationFilter_.process<FilterMode::LowPass>(temp, temp, size);
    for (size_t i = 0; i < size; ++i) {
      aux[i] += temp[i];
    }

    const float nonLinearity = structure < 0.24f
                                   ? (structure - 0.24f) * 4.166f
                                   : (structure > 0.26f ? (structure - 0.26f) * 1.35135f : 0.0f);
    string_.process(random_, f0, nonLinearity, brightness, damping, temp, out, size);
  }

 private:
  Svf excitationFilter_;
  String string_;
  size_t remainingNoiseSamples_ = 0;
  Random random_;
};

}  // namespace dihedra::eurorack
