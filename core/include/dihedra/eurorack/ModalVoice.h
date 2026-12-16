// Copyright 2016 Emilie Gillet.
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
// Simple modal synthesis voice with a mallet exciter:
// click -> LPF -> resonator.
//
// The click is replaced by randomly clocked dust when the trigger input of
// the module is not patched.
//
// Ported to Dihedra from pichenettes/eurorack at f4cfa76: ModalVoice from
// plaits/dsp/physical_modelling/modal_voice.cc, ResonatorSvf and Resonator
// from plaits/dsp/physical_modelling/resonator.h and .cc (taken from the
// resonator code of the same repository, with a fixed position), and Dust
// from plaits/dsp/noise/dust.h. ModalEngine (plaits/dsp/engine/modal_engine.cc)
// only smooths the structure and fills the outputs with zeros; the caller
// does both.
//
// The synthesis is unchanged. The voice owns its random generator, which
// upstream shares between all voices. Header-only. Changes are under the
// same license.
#pragma once

#include <algorithm>
#include <cstddef>

#include "dihedra/eurorack/Stmlib.h"
#include "dihedra/eurorack/Tables.h"

namespace dihedra::eurorack {

inline constexpr int kMaxNumModes = 24;
inline constexpr int kModeBatchSize = 4;

// Randomly clocked samples: about frequency of them a sample, each a random
// height up to 1.
inline float dust(Random& random, float frequency) {
  const float invFrequency = 1.0f / frequency;
  const float u = random.nextFloat();
  if (u < frequency) {
    return u * invFrequency;
  } else {
    return 0.0f;
  }
}

// batchSize state variable filters in parallel, summed. Four at a time fit
// the registers.
template <int batchSize>
class ResonatorSvf {
 public:
  void init() {
    for (int i = 0; i < batchSize; ++i) state1_[i] = state2_[i] = 0.0f;
  }

  template <FilterMode mode, bool add>
  void process(const float* f, const float* q, const float* gain, const float* in, float* out,
               size_t size) {
    float g[batchSize];
    float r[batchSize];
    float rPlusG[batchSize];
    float h[batchSize];
    float state1[batchSize];
    float state2[batchSize];
    float gains[batchSize];
    for (int i = 0; i < batchSize; ++i) {
      g[i] = tanPi<FrequencyApproximation::Fast>(f[i]);
      r[i] = 1.0f / q[i];
      h[i] = 1.0f / (1.0f + r[i] * g[i] + g[i] * g[i]);
      rPlusG[i] = r[i] + g[i];
      state1[i] = state1_[i];
      state2[i] = state2_[i];
      gains[i] = gain[i];
    }

    while (size--) {
      const float sIn = *in++;
      float sOut = 0.0f;
      for (int i = 0; i < batchSize; ++i) {
        const float hp = (sIn - rPlusG[i] * state1[i] - state2[i]) * h[i];
        const float bp = g[i] * hp + state1[i];
        state1[i] = g[i] * hp + bp;
        const float lp = g[i] * bp + state2[i];
        state2[i] = g[i] * bp + lp;
        sOut += gains[i] * ((mode == FilterMode::LowPass) ? lp : bp);
      }
      if (add) {
        *out++ += sOut;
      } else {
        *out++ = sOut;
      }
    }
    for (int i = 0; i < batchSize; ++i) {
      state1_[i] = state1[i];
      state2_[i] = state2[i];
    }
  }

 private:
  float state1_[batchSize] = {};
  float state2_[batchSize] = {};
};

class Resonator {
 public:
  void init(float position, int resolution) {
    resolution_ = std::min(resolution, kMaxNumModes);

    CosineOscillator amplitudes;
    amplitudes.initApproximate(position);

    for (int i = 0; i < resolution; ++i) {
      modeAmplitude_[i] = amplitudes.next() * 0.25f;
    }

    for (int i = 0; i < kMaxNumModes / kModeBatchSize; ++i) {
      modeFilters_[i].init();
    }
  }

  // Adds the resonance of in to out. f0 in cycles per sample. structure sets
  // the stiffness: from 0.25 to 0.3 the modes are harmonic, above it they
  // stretch apart like a bar's or a bell's, below it they squeeze together.
  void process(float f0, float structure, float brightness, float damping, const float* in,
               float* out, size_t size) {
    float stiffness = interpolate(kStiffness, structure, 64.0f);
    f0 *= nthHarmonicCompensation(3, stiffness);

    float harmonic = f0;
    float stretchFactor = 1.0f;
    const float qSqrt = semitonesToRatio(damping * 79.7f);
    float q = 500.0f * qSqrt * qSqrt;
    brightness *= 1.0f - structure * 0.3f;
    brightness *= 1.0f - damping * 0.3f;
    const float qLoss = brightness * (2.0f - brightness) * 0.85f + 0.15f;

    float modeQ[kModeBatchSize];
    float modeF[kModeBatchSize];
    float modeA[kModeBatchSize];
    int batchCounter = 0;

    ResonatorSvf<kModeBatchSize>* batchProcessor = &modeFilters_[0];

    for (int i = 0; i < resolution_; ++i) {
      float modeFrequency = harmonic * stretchFactor;
      if (modeFrequency >= 0.499f) {
        modeFrequency = 0.499f;
      }
      const float modeAttenuation = 1.0f - modeFrequency * 2.0f;

      modeF[batchCounter] = modeFrequency;
      modeQ[batchCounter] = 1.0f + modeFrequency * q;
      modeA[batchCounter] = modeAmplitude_[i] * modeAttenuation;
      ++batchCounter;

      if (batchCounter == kModeBatchSize) {
        batchCounter = 0;
        batchProcessor->process<FilterMode::BandPass, true>(modeF, modeQ, modeA, in, out, size);
        ++batchProcessor;
      }

      stretchFactor += stiffness;
      if (stiffness < 0.0f) {
        // Make sure that the partials do not fold back into negative frequencies.
        stiffness *= 0.93f;
      } else {
        // This helps adding a few extra partials in the highest frequencies.
        stiffness *= 0.98f;
      }
      harmonic += f0;
      q *= qLoss;
    }
  }

 private:
  static float nthHarmonicCompensation(int n, float stiffness) {
    float stretchFactor = 1.0f;
    for (int i = 0; i < n - 1; ++i) {
      stretchFactor += stiffness;
      if (stiffness < 0.0f) {
        stiffness *= 0.93f;
      } else {
        stiffness *= 0.98f;
      }
    }
    return 1.0f / stretchFactor;
  }

  int resolution_ = kMaxNumModes;
  float modeAmplitude_[kMaxNumModes] = {};
  ResonatorSvf<kModeBatchSize> modeFilters_[kMaxNumModes / kModeBatchSize];
};

class ModalVoice {
 public:
  void init() {
    excitationFilter_.init();
    resonator_.init(0.015f, kMaxNumModes);
  }

  void seed(uint32_t seed) { random_.seed(seed); }

  // Adds size samples of the resonance to out and of the exciter to aux.
  // sustain excites the resonator with dust, as upstream does when nothing
  // is patched into the trigger; otherwise trigger strikes it once. f0 is in
  // cycles per sample; structure, brightness and damping run from 0 to 1.
  // temp holds size samples of scratch.
  void render(bool sustain, bool trigger, float accent, float f0, float structure,
              float brightness, float damping, float* temp, float* out, float* aux,
              size_t size) {
    const float density = brightness * brightness;

    brightness += 0.25f * accent * (1.0f - brightness);
    damping += 0.25f * accent * (1.0f - damping);

    const float range = sustain ? 36.0f : 60.0f;
    const float f = sustain ? 4.0f * f0 : 2.0f * f0;
    const float cutoff =
        std::min(f * semitonesToRatio((brightness * (2.0f - brightness) - 0.5f) * range), 0.499f);
    const float q = sustain ? 0.7f : 1.5f;

    // Synthesize excitation signal.
    if (sustain) {
      const float dustF = 0.00005f + 0.99995f * density * density;
      for (size_t i = 0; i < size; ++i) {
        temp[i] = dust(random_, dustF) * (4.0f - dustF * 3.0f) * accent;
      }
    } else {
      std::fill(&temp[0], &temp[size], 0.0f);
      if (trigger) {
        const float attenuation = 1.0f - damping * 0.5f;
        const float amplitude = (0.12f + 0.08f * accent) * attenuation;
        temp[0] = amplitude * semitonesToRatio(cutoff * cutoff * 24.0f) / cutoff;
      }
    }
    const float one = 1.0f;
    excitationFilter_.process<FilterMode::LowPass, false>(&cutoff, &q, &one, temp, temp, size);
    for (size_t i = 0; i < size; ++i) {
      aux[i] += temp[i];
    }

    resonator_.process(f0, structure, brightness, damping, temp, out, size);
  }

 private:
  ResonatorSvf<1> excitationFilter_;
  Resonator resonator_;
  Random random_;
};

}  // namespace dihedra::eurorack
