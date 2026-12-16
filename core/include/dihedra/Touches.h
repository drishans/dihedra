// Dihedra: fingers on the glass, on the main thread.
//
// Each finger that lands strikes a note on one of the kVoices voices, picked
// by where it lands: low at the center, higher toward the edge. Held, the
// note sustains, and the finger's stroke bows it. The picture keeps its own
// copy of each stroke, stepped with the same spring, for the wake and the
// ripples.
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
#include "dihedra/Tuning.h"

namespace dihedra {

// The notes, a major pentatonic scale up from the root, three octaves.
inline constexpr int kScale[5] = {0, 2, 4, 7, 9};

// The note a finger landing at p plays.
inline int noteAt(Vec2 p) {
  const float rings = std::hypot(p.x, p.y) / tuning::kNoteRing;
  return std::clamp(static_cast<int>(rings), 0, tuning::kNotes - 1);
}

inline float noteSemitones(int note) {
  note = std::clamp(note, 0, tuning::kNotes - 1);
  return static_cast<float>(12 * (note / 5) + kScale[note % 5]);
}

inline float noteHz(int note) {
  return tuning::kRootHz * std::exp2(noteSemitones(note) / 12.0f);
}

// Where a note sits left to right, from where the finger landed.
inline float panAt(Vec2 p) { return std::clamp(p.x, -1.0f, 1.0f) * tuning::kPanWidth; }

class Touches {
 public:
  struct Slot {
    long id = -1;          // the touch holding it
    bool held = false;
    Vec2 origin;           // where the strike landed
    Vec2 at;               // where the finger is, or lifted
    Vec2 target;           // the stroke's total travel, which the engine bows with
    Glide stroke;          // the picture's copy of the engine's
    Strike strike;
    float age = 1e6f;      // seconds since the strike
    float released = 1e6f; // seconds since the lift; 0 while held
  };

  // A finger lands: strikes a note on the voice that has rung longest since
  // its lift. With every voice held, the oldest note gives way. Returns the
  // voice.
  int began(long id, Vec2 p, Instrument instrument, SharedControls& c) {
    if (find(id) >= 0) ended(id, c);
    int pick = 0;
    for (int i = 1; i < kVoices; ++i) {
      if (better(slots_[i], slots_[pick])) pick = i;
    }
    Slot& s = slots_[pick];
    s.id = id;
    s.held = true;
    s.origin = p;
    s.at = p;
    s.stroke.take(s.target);
    s.strike.count = (s.strike.count + 1) & kCountMask;
    s.strike.held = true;
    s.strike.instrument = instrument;
    s.strike.note = noteAt(p);
    s.strike.pan = panAt(p);
    s.age = 0.0f;
    s.released = 0.0f;
    publish(pick, c);
    return pick;
  }

  void moved(long id, Vec2 p, SharedControls& c) {
    const int i = find(id);
    if (i < 0) return;
    Slot& s = slots_[i];
    s.target.x += p.x - s.at.x;
    s.target.y += p.y - s.at.y;
    s.at = p;
    publish(i, c);
  }

  void ended(long id, SharedControls& c) {
    const int i = find(id);
    if (i < 0) return;
    Slot& s = slots_[i];
    s.id = -1;
    s.held = false;
    s.strike.held = false;
    publish(i, c);
  }

  void endAll(SharedControls& c) {
    for (const Slot& s : slots_) {
      if (s.id >= 0) ended(s.id, c);
    }
  }

  // Once a frame, for the picture.
  void step(float dt) {
    for (Slot& s : slots_) {
      s.stroke.step(s.target, s.held, dt);
      s.age = std::min(s.age + dt, 1e6f);
      if (!s.held) s.released = std::min(s.released + dt, 1e6f);
    }
  }

  int find(long id) const {
    for (int i = 0; i < kVoices; ++i) {
      if (slots_[i].id == id) return i;
    }
    return -1;
  }

  int heldCount() const {
    int n = 0;
    for (const Slot& s : slots_) n += s.held ? 1 : 0;
    return n;
  }

  const Slot& slot(int i) const { return slots_[i]; }

 private:
  // A free voice beats a held one; among free ones the longest since its
  // lift, and among held ones the oldest note.
  static bool better(const Slot& a, const Slot& b) {
    if (a.held != b.held) return !a.held;
    return a.held ? a.age > b.age : a.released > b.released;
  }

  void publish(int i, SharedControls& c) const {
    const Slot& s = slots_[i];
    VoiceControls& v = c.voices[i];
    v.strokeX.store(s.target.x, std::memory_order_relaxed);
    v.strokeY.store(s.target.y, std::memory_order_relaxed);
    v.strike.store(pack(s.strike), std::memory_order_relaxed);
  }

  Slot slots_[kVoices];
};

}  // namespace dihedra
