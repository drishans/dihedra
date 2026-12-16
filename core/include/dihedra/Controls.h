// Dihedra: what the main thread tells the audio thread.
//
// Everything crosses through relaxed atomics. Values that must arrive
// together share one atomic word.
#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>

namespace dihedra {

// What plays: the FM voice (the stained glass), struck bells (the modal
// resonator) or plucked strings. A two-finger swipe moves between them.
enum class Instrument : int { Glass = 0, Bells = 1, Strings = 2 };
inline constexpr int kInstruments = 3;

// Notes that can ring at once, one a finger.
inline constexpr int kVoices = 6;

// A finger's note, as the audio thread reads it. count goes up with every
// new note on the voice, so a strike is never missed or played twice.
struct Strike {
  uint32_t count = 0;  // wraps at kCountMask
  bool held = false;
  Instrument instrument = Instrument::Glass;
  int note = 0;        // from 0, the center, to kNotes - 1
  float pan = 0.0f;    // -1 (left) to 1 (right)
};

inline constexpr uint32_t kCountMask = 0x1FFF;

// One word, so the count, the note, the pan and whether the finger is still
// down always arrive together: a held flag from a new note never lands on
// the last one.
inline uint32_t pack(const Strike& s) {
  const float pan = std::clamp(s.pan, -1.0f, 1.0f);
  const auto panBits = static_cast<uint32_t>(std::lround((pan + 1.0f) * 127.5f));
  return (s.count & kCountMask) << 19 | (s.held ? 1u : 0u) << 18 |
         (static_cast<uint32_t>(s.instrument) & 3u) << 16 |
         (static_cast<uint32_t>(s.note) & 0xFFu) << 8 | panBits;
}

inline Strike unpack(uint32_t w) {
  Strike s;
  s.count = (w >> 19) & kCountMask;
  s.held = ((w >> 18) & 1u) != 0;
  s.instrument = static_cast<Instrument>(std::min<uint32_t>((w >> 16) & 3u, kInstruments - 1));
  s.note = static_cast<int>((w >> 8) & 0xFFu);
  s.pan = static_cast<float>(w & 0xFFu) / 127.5f - 1.0f;
  return s;
}

struct VoiceControls {
  std::atomic<uint32_t> strike{0};
  // Where the finger's stroke has got to on screen, in total since the app
  // started, so a new note never has to reset it. Each axis is its own
  // atomic; a torn pair only lands the target a frame early on one axis.
  // A float's step stays far below a frame's travel for hundreds of meters
  // of stroking.
  std::atomic<float> strokeX{0.0f};
  std::atomic<float> strokeY{0.0f};
};

struct SharedControls {
  std::atomic<float> kTarget{1.0f};
  std::atomic<float> fineTarget{0.0f};
  std::atomic<float> gainTarget{0.0f};
  // How far the thumb pushes, from 0 to 1 (the module's morph): rough
  // feedback on the glass, longer rings on bells and strings.
  std::atomic<float> morphTarget{0.0f};
  std::atomic<int> instrument{0};
  VoiceControls voices[kVoices];
};
static_assert(std::atomic<float>::is_always_lock_free, "atomic<float> must be lock-free");
static_assert(std::atomic<uint32_t>::is_always_lock_free, "atomic<uint32_t> must be lock-free");
static_assert(std::atomic<int>::is_always_lock_free, "atomic<int> must be lock-free");

}  // namespace dihedra
