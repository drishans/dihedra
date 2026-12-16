// Dihedra: the light fingers leave in the picture, on the main thread.
//
// Each strike sends a ring of light out from where it landed, and the
// shader repeats it in every mirror. A held finger glows, brighter as it
// bows, and the fastest stroke drags the picture around it in a wake. The
// picture itself holds still: only the light and the wake move.
//
// Points are in the shader's units: from the screen's center, y up, in half
// the screen's shorter side.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "dihedra/Controls.h"
#include "dihedra/Fold.h"
#include "dihedra/Stroke.h"
#include "dihedra/Touches.h"
#include "dihedra/Tuning.h"

namespace dihedra {

// One voice's light.
struct Ripple {
  Vec2 at;              // where the strike landed
  float radius = 0.0f;  // how far the ring has spread
  float light = 0.0f;   // 1 at the strike, fading to 0
  Vec2 glowAt;          // the finger, or where it lifted
  float glow = 0.0f;
  float hue = 0.0f;     // the note, from 0 at the center to 1 at the edge
};

// Where the wake drags the picture: the fastest stroke's finger, and the
// stroke's motion folded into the mirrors' first wedge, where the shader
// works. At rest, no motion.
struct Wake {
  Vec2 at;
  Vec2 velocity;
};

inline Wake wakeOf(const Touches& touches, float foldK) {
  int fastest = -1;
  float best = 1e-4f;
  for (int i = 0; i < kVoices; ++i) {
    const float speed = touches.slot(i).stroke.speed();
    if (speed > best) {
      best = speed;
      fastest = i;
    }
  }
  if (fastest < 0) return {};
  const Touches::Slot& s = touches.slot(fastest);
  return {s.at, foldVector(s.at, s.stroke.velocity(), foldK)};
}

class Ripples {
 public:
  // Below this a ring or a glow counts as gone, so the shader can skip it.
  static constexpr float kDark = 1e-3f;

  // Once a frame, after touches.step(dt). push is the thumb's, from 0 to 1:
  // rings linger with it, the way bells and strings ring longer.
  void step(const Touches& touches, float push, float dt) {
    const float seconds =
        tuning::kRippleSeconds +
        (tuning::kRippleLinger - tuning::kRippleSeconds) * std::clamp(push, 0.0f, 1.0f);
    const float fade = std::exp(-dt / seconds);
    const float glowFade = std::exp(-dt / tuning::kGlowSeconds);
    for (int i = 0; i < kVoices; ++i) {
      const Touches::Slot& s = touches.slot(i);
      Ripple& r = ripples_[i];
      if (s.strike.count != counts_[i]) {
        counts_[i] = s.strike.count;
        r.at = s.origin;
        r.radius = 0.0f;
        r.light = 1.0f;
        r.hue = static_cast<float>(s.strike.note) / static_cast<float>(tuning::kNotes - 1);
      } else if (r.light > 0.0f) {
        r.radius += tuning::kRippleSpeed * dt;
        r.light *= fade;
        if (r.light < kDark) r.light = 0.0f;
      }
      r.glowAt = s.at;
      if (s.held) {
        r.glow = tuning::kGlowHeld + (1.0f - tuning::kGlowHeld) * bowEnergy(s.stroke.speed());
      } else {
        r.glow *= glowFade;
        if (r.glow < kDark) r.glow = 0.0f;
      }
    }
  }

  const Ripple& ripple(int i) const { return ripples_[i]; }

 private:
  Ripple ripples_[kVoices];
  uint32_t counts_[kVoices] = {};
};

}  // namespace dihedra
