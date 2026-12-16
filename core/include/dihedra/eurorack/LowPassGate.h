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
// The low pass gate: a filter and a gain that open and close together, the
// way a vactrol does, so a struck note darkens as it fades.
//
// Ported to Dihedra from pichenettes/eurorack at f4cfa76: LPGEnvelope from
// plaits/dsp/envelope.h and LowPassGate from plaits/dsp/fx/low_pass_gate.h,
// with the decay times and attack that plaits/dsp/voice.cc gives them.
//
// The synthesis is unchanged. LPGEnvelope gains rampingUp(), so a held note
// can keep the gate open once the strike's attack is done. Header-only.
// Changes are under the same license.
#pragma once

#include <cstddef>

#include "dihedra/eurorack/Stmlib.h"

namespace dihedra::eurorack {

inline constexpr float kGateSampleRate = 48000.0f;
inline constexpr float kGateBlockSize = 12.0f;

// The gate's two decay coefficients, per 12-sample block, for upstream's
// decay setting from 0 to 1 and its colour hf (how much the filter stays
// open, from 0 to 1).
struct GateDecay {
  float shortDecay;
  float decayTail;
};

inline GateDecay gateDecay(float decay, float hf) {
  const float shortDecay =
      (200.0f * kGateBlockSize) / kGateSampleRate * semitonesToRatio(-96.0f * decay);
  const float decayTail = (20.0f * kGateBlockSize) / kGateSampleRate *
                              semitonesToRatio(-72.0f * decay + 12.0f * hf) -
                          shortDecay;
  return {shortDecay, decayTail};
}

// The strike's attack per block for a note at f0 cycles per sample.
inline float gateAttack(float f0) { return f0 * kGateBlockSize * 2.0f; }

class LPGEnvelope {
 public:
  void init() {
    vactrolState_ = 0.0f;
    gain_ = 1.0f;
    frequency_ = 0.5f;
    hfBleed_ = 0.0f;
    rampUp_ = false;
  }

  void trigger() { rampUp_ = true; }

  bool rampingUp() const { return rampUp_; }

  void processPing(float attack, float shortDecay, float decayTail, float hf) {
    if (rampUp_) {
      vactrolState_ += attack;
      if (vactrolState_ >= 1.0f) {
        vactrolState_ = 1.0f;
        rampUp_ = false;
      }
    }
    processLP(rampUp_ ? vactrolState_ : 0.0f, shortDecay, decayTail, hf);
  }

  void processLP(float level, float shortDecay, float decayTail, float hf) {
    const float vactrolInput = level;
    const float vactrolError = (vactrolInput - vactrolState_);
    const float vactrolState2 = vactrolState_ * vactrolState_;
    const float vactrolState4 = vactrolState2 * vactrolState2;
    const float tail = 1.0f - vactrolState_;
    const float tail2 = tail * tail;
    const float vactrolCoefficient =
        (vactrolError > 0.0f) ? 0.6f : shortDecay + (1.0f - vactrolState4) * decayTail;
    vactrolState_ += vactrolCoefficient * vactrolError;

    gain_ = vactrolState_;
    frequency_ = 0.003f + 0.3f * vactrolState4 + hf * 0.04f;
    hfBleed_ = (tail2 + (1.0f - tail2) * hf) * hf * hf;
  }

  float gain() const { return gain_; }
  float frequency() const { return frequency_; }
  float hfBleed() const { return hfBleed_; }

 private:
  float vactrolState_ = 0.0f;
  float gain_ = 1.0f;
  float frequency_ = 0.5f;
  float hfBleed_ = 0.0f;
  bool rampUp_ = false;
};

class LowPassGate {
 public:
  void init() {
    previousGain_ = 0.0f;
    filter_.init();
  }

  void process(float gain, float frequency, float hfBleed, float* inOut, size_t size) {
    ParameterInterpolator gainModulation(&previousGain_, gain, size);
    filter_.setFQ<FrequencyApproximation::Dirty>(frequency, 0.4f);
    while (size--) {
      const float s = *inOut * gainModulation.next();
      const float lp = filter_.process<FilterMode::LowPass>(s);
      *inOut++ = lp + (s - lp) * hfBleed;
    }
  }

 private:
  float previousGain_ = 0.0f;
  Svf filter_;
};

}  // namespace dihedra::eurorack
