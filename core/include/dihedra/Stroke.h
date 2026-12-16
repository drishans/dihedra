// Dihedra: a held finger's stroke, which bows its note.
#pragma once

#include <algorithm>
#include <cmath>
#include <initializer_list>

#include "dihedra/Fold.h"
#include "dihedra/Spring.h"
#include "dihedra/Tuning.h"

namespace dihedra {

// Where a finger's stroke has got to on screen. While the finger holds it, it
// springs after the finger; let go, it keeps its speed and coasts to a stop.
// Its speed is the bow. Both steps are exact, so a step a frame (the
// picture's wake) and a step a block (the engine's bow) agree.
struct Glide {
  Spring x;
  Spring y;

  Glide() { reset(); }

  void reset() { take({0.0f, 0.0f}); }

  // Takes hold of the stroke at p, at rest, as a new note does.
  void take(Vec2 p) {
    x.omega = y.omega = tuning::kStrokeOmega;
    x.reset(p.x);
    y.reset(p.y);
  }

  void step(Vec2 target, bool held, float dt) {
    if (held) {
      x.step(target.x, dt);
      y.step(target.y, dt);
      return;
    }
    const float e = std::exp(-dt / tuning::kStrokeCoastSeconds);
    const float travel = tuning::kStrokeCoastSeconds * (1.0f - e);
    for (Spring* axis : {&x, &y}) {
      axis->value += axis->velocity * travel;
      axis->velocity *= e;
    }
  }

  Vec2 offset() const { return {x.value, y.value}; }
  Vec2 velocity() const { return {x.velocity, y.velocity}; }
  float speed() const { return std::hypot(x.velocity, y.velocity); }
};

// The bow, from 0 to 1, for a held finger's speed: about two thirds at
// kBowSpeed, and it saturates past that, so a flick can't blow up the sound.
inline float bowEnergy(float speed) {
  return 1.0f - std::exp(-std::max(speed, 0.0f) / tuning::kBowSpeed);
}

}  // namespace dihedra
