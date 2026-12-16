// Dihedra: the kaleidoscope's fold, for the touch.
//
// Shaders.metal folds every pixel into the mirrors' first wedge the same way;
// keep the two in step. The main thread folds a finger's motion with it, so
// the glass under the finger follows the finger, and every mirror repeats the
// stroke, mirrored.
//
// Points are in the shader's units: from the screen's center, y up, in half
// the screen's shorter side.
#pragma once

#include <algorithm>
#include <cmath>

#include "dihedra/Tuning.h"

namespace dihedra {

struct Vec2 {
  float x = 0.0f;
  float y = 0.0f;
};

// The mirrors' k. Rough feedback pulls every whole-number k above 1 flat, by
// an amount that grows evenly with the push, so the fold drops below k with
// it and the seam opens. At k = 1 the sound stays in tune, and so does the
// picture.
inline float foldK(float k, float rough) {
  k = std::max(k, 1.0f);
  return k - tuning::kSeamOpen * std::clamp(rough, 0.0f, 1.0f) * std::clamp(k - 1.0f, 0.0f, 1.0f);
}

namespace detail {

inline constexpr float kPi = 3.14159265358979f;

// The angle from straight up, clockwise, in (0, 2 pi], and where it lands in
// the first wedge, from 0 to pi / k. mirrored is set when the wedge is a
// mirror image, so the fold flips it.
struct Folded {
  float m;
  bool mirrored;
};

inline Folded foldAngle(Vec2 p, float k) {
  const float a = std::atan2(p.x, p.y) + kPi;
  const float w = kPi / k;
  float m = std::fmod(a, 2.0f * w);
  const bool mirrored = m > w;
  if (mirrored) m = 2.0f * w - m;
  return {m, mirrored};
}

}  // namespace detail

// The point p folded into the first wedge. The wrap, and the seam when k
// isn't whole, sits at 6 o'clock.
inline Vec2 fold(Vec2 p, float k) {
  const float r = std::hypot(p.x, p.y);
  const float m = detail::foldAngle(p, k).m;
  return {r * std::cos(m), r * std::sin(m)};
}

// A motion v at point p, folded the same way. Each wedge lands on the first
// turned or mirrored, so v keeps its length and its part along the radius,
// and a mirror image flips its part across the radius.
inline Vec2 foldVector(Vec2 p, Vec2 v, float k) {
  const float r = std::hypot(p.x, p.y);
  if (r < 1e-6f) return v;
  const detail::Folded f = detail::foldAngle(p, k);
  const float along = (v.x * p.x + v.y * p.y) / r;
  // Clockwise on screen is the way the angle grows.
  const float across = (v.x * p.y - v.y * p.x) / r * (f.mirrored ? -1.0f : 1.0f);
  const float c = std::cos(f.m), s = std::sin(f.m);
  return {along * c - across * s, along * s + across * c};
}

}  // namespace dihedra
