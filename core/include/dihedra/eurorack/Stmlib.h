// Copyright 2012-2015 Emilie Gillet.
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
// The parts of stmlib the eurorack voices use.
//
// Ported to Dihedra from pichenettes/stmlib at e3bd7c9 (the submodule of
// pichenettes/eurorack at f4cfa76): ParameterInterpolator from
// dsp/parameter_interpolator.h, SemitonesToRatio from dsp/units.h,
// Interpolate, Crossfade, ONE_POLE and SLOPE from dsp/dsp.h, OnePole::tan,
// Svf and DCBlocker from dsp/filter.h, the approximate CosineOscillator from
// dsp/cosine_oscillator.h, Limiter from dsp/limiter.h and Random from
// utils/random.h.
//
// The arithmetic is unchanged. Upstream's random generator is one global;
// here each voice owns one, seeded the same, so voices don't share a
// sequence. The macros are inline functions. Header-only. Changes are under
// the same license.
#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>

#include "dihedra/eurorack/Tables.h"

namespace dihedra::eurorack {

// float(M_PI), and M_PI itself for upstream's double constants.
inline constexpr float kPiF = 3.14159265358979323846f;
inline constexpr double kPiD = 3.14159265358979323846;

// Ramps from *state to a new value across a block, and stores where it got to.
class ParameterInterpolator {
 public:
  ParameterInterpolator(float* state, float newValue, size_t size)
      : state_(state),
        value_(*state),
        increment_((newValue - *state) / static_cast<float>(size)) {}
  ~ParameterInterpolator() { *state_ = value_; }
  ParameterInterpolator(const ParameterInterpolator&) = delete;
  ParameterInterpolator& operator=(const ParameterInterpolator&) = delete;

  float next() {
    value_ += increment_;
    return value_;
  }

 private:
  float* state_;
  float value_;
  float increment_;
};

// The ratio for a pitch interval, within plus or minus 128 semitones.
inline float semitonesToRatio(float semitones) {
  const float pitch = semitones + 128.0f;
  const int32_t integral = static_cast<int32_t>(pitch);
  const float fractional = pitch - static_cast<float>(integral);
  return kPitchRatioHigh[integral] * kPitchRatioLow[static_cast<int32_t>(fractional * 256.0f)];
}

// table read at index * size, linearly interpolated.
inline float interpolate(const float* table, float index, float size) {
  index *= size;
  const int32_t integral = static_cast<int32_t>(index);
  const float fractional = index - static_cast<float>(integral);
  const float a = table[integral];
  const float b = table[integral + 1];
  return a + (b - a) * fractional;
}

inline float crossfade(float a, float b, float fade) { return a + (b - a) * fade; }

inline float constrain(float x, float lo, float hi) { return x < lo ? lo : (x > hi ? hi : x); }

// ONE_POLE: out moves toward in by coefficient.
inline void onePole(float& out, float in, float coefficient) { out += coefficient * (in - out); }

// SLOPE: out moves toward in by rise when below it and by fall when above.
inline void slope(float& out, float in, float rise, float fall) {
  const float error = in - out;
  out += (error > 0 ? rise : fall) * error;
}

enum class FilterMode { LowPass, BandPass, BandPassNormalized, HighPass };

enum class FrequencyApproximation { Exact, Accurate, Fast, Dirty };

// tan(pi f), for f in cycles per sample.
template <FrequencyApproximation approximation>
inline float tanPi(float f) {
  if constexpr (approximation == FrequencyApproximation::Exact) {
    // Clip coefficient to about 100.
    f = f < 0.497f ? f : 0.497f;
    return std::tan(kPiF * f);
  } else if constexpr (approximation == FrequencyApproximation::Dirty) {
    // Optimized for frequencies below 8kHz.
    const float a = static_cast<float>(3.736e-01f * kPiD * kPiD * kPiD);
    return f * (kPiF + a * f * f);
  } else if constexpr (approximation == FrequencyApproximation::Fast) {
    // The usual tangent approximation uses 3.1755e-01 and 2.033e-01, but
    // the coefficients used here are optimized to minimize error for the
    // 16Hz to 16kHz range, with a sample rate of 48kHz.
    const float a = static_cast<float>(3.260e-01f * kPiD * kPiD * kPiD);
    const float b = static_cast<float>(1.823e-01f * kPiD * kPiD * kPiD * kPiD * kPiD);
    const float f2 = f * f;
    return f * (kPiF + f2 * (a + b * f2));
  } else {
    // These coefficients don't need to be tweaked for the audio range.
    const float a = static_cast<float>(3.333314036e-01f * kPiD * kPiD * kPiD);
    const float b = static_cast<float>(1.333923995e-01f * kPiD * kPiD * kPiD * kPiD * kPiD);
    const float c =
        static_cast<float>(5.33740603e-02f * kPiD * kPiD * kPiD * kPiD * kPiD * kPiD * kPiD);
    const float d = static_cast<float>(2.900525e-03f * kPiD * kPiD * kPiD * kPiD * kPiD * kPiD *
                                       kPiD * kPiD * kPiD);
    const float e = static_cast<float>(9.5168091e-03f * kPiD * kPiD * kPiD * kPiD * kPiD * kPiD *
                                       kPiD * kPiD * kPiD * kPiD * kPiD);
    const float f2 = f * f;
    return f * (kPiF + f2 * (a + f2 * (b + f2 * (c + f2 * (d + f2 * e)))));
  }
}

// State variable filter, trapezoidal.
class Svf {
 public:
  void init() {
    setFQ<FrequencyApproximation::Dirty>(0.01f, 100.0f);
    reset();
  }

  void reset() { state1_ = state2_ = 0.0f; }

  // Frequency in cycles per sample and resonance in true units.
  template <FrequencyApproximation approximation>
  void setFQ(float f, float resonance) {
    g_ = tanPi<approximation>(f);
    r_ = 1.0f / resonance;
    h_ = 1.0f / (1.0f + r_ * g_ + g_ * g_);
  }

  template <FilterMode mode>
  float process(float in) {
    float hp, bp, lp;
    hp = (in - r_ * state1_ - g_ * state1_ - state2_) * h_;
    bp = g_ * hp + state1_;
    state1_ = g_ * hp + bp;
    lp = g_ * bp + state2_;
    state2_ = g_ * bp + lp;
    return pick<mode>(hp, bp, lp);
  }

  template <FilterMode mode>
  void process(const float* in, float* out, size_t size) {
    float hp, bp, lp;
    float state1 = state1_;
    float state2 = state2_;
    while (size--) {
      hp = (*in - r_ * state1 - g_ * state1 - state2) * h_;
      bp = g_ * hp + state1;
      state1 = g_ * hp + bp;
      lp = g_ * bp + state2;
      state2 = g_ * bp + lp;
      *out = pick<mode>(hp, bp, lp);
      ++out;
      ++in;
    }
    state1_ = state1;
    state2_ = state2;
  }

 private:
  template <FilterMode mode>
  float pick(float hp, float bp, float lp) const {
    if constexpr (mode == FilterMode::LowPass) {
      return lp;
    } else if constexpr (mode == FilterMode::BandPass) {
      return bp;
    } else if constexpr (mode == FilterMode::BandPassNormalized) {
      return bp * r_;
    } else {
      return hp;
    }
  }

  float g_ = 0.0f;
  float r_ = 0.0f;
  float h_ = 0.0f;
  float state1_ = 0.0f;
  float state2_ = 0.0f;
};

class DCBlocker {
 public:
  void init(float pole) {
    x_ = 0.0f;
    y_ = 0.0f;
    pole_ = pole;
  }

  void process(float* inOut, size_t size) {
    float x = x_;
    float y = y_;
    const float pole = pole_;
    while (size--) {
      const float oldX = x;
      x = *inOut;
      *inOut++ = y = y * pole + x - oldX;
    }
    x_ = x;
    y_ = y;
  }

 private:
  float pole_ = 0.0f;
  float x_ = 0.0f;
  float y_ = 0.0f;
};

// A cosine between 0 and 1 from a two-pole recursion, with upstream's
// approximate coefficient.
class CosineOscillator {
 public:
  void initApproximate(float frequency) {
    float sign = 16.0f;
    frequency -= 0.25f;
    if (frequency < 0.0f) {
      frequency = -frequency;
    } else {
      if (frequency > 0.5f) {
        frequency -= 0.5f;
      } else {
        sign = -16.0f;
      }
    }
    iirCoefficient_ = sign * frequency * (1.0f - 2.0f * frequency);
    initialAmplitude_ = iirCoefficient_ * 0.25f;
    y1_ = initialAmplitude_;
    y0_ = 0.5f;
  }

  float next() {
    const float temp = y0_;
    y0_ = iirCoefficient_ * y0_ - y1_;
    y1_ = temp;
    return temp + 0.5f;
  }

 private:
  float y1_ = 0.0f;
  float y0_ = 0.0f;
  float iirCoefficient_ = 0.0f;
  float initialAmplitude_ = 0.0f;
};

// Scales a signal down while its peak is above 1, then by 0.8.
class Limiter {
 public:
  void init() { peak_ = 0.5f; }

  void process(float preGain, float* inOut, size_t size) {
    while (size--) {
      const float s = *inOut * preGain;
      slope(peak_, std::fabs(s), 0.05f, 0.00002f);
      const float gain = (peak_ <= 1.0f ? 1.0f : 1.0f / peak_);
      *inOut++ = s * gain * 0.8f;
    }
  }

 private:
  float peak_ = 0.5f;
};

// Linear congruential generator.
class Random {
 public:
  void seed(uint32_t seed) { state_ = seed; }

  uint32_t word() {
    state_ = state_ * 1664525u + 1013904223u;
    return state_;
  }

  float nextFloat() { return static_cast<float>(word()) / 4294967296.0f; }

 private:
  uint32_t state_ = 0x21;
};

}  // namespace dihedra::eurorack
