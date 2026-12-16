// Dihedra core tests. Build and run with `make -C core test` (macOS or Linux).
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <new>
#include <vector>

#include "dihedra/Engine.h"
#include "dihedra/Fold.h"
#include "dihedra/HighPass.h"
#include "dihedra/HingeMapper.h"
#include "dihedra/OneEuroFilter.h"
#include "dihedra/Spring.h"
#include "dihedra/Stroke.h"
#include "dihedra/Ripples.h"
#include "dihedra/Touches.h"
#include "dihedra/eurorack/LowPassGate.h"
#include "dihedra/eurorack/ModalVoice.h"
#include "dihedra/eurorack/StringVoice.h"

// Count heap allocations so we can prove render() never allocates.
// GCC inlines the delete below and reports free() on memory from operator
// new, not seeing that this file's operator new allocates with malloc.
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"
#endif
static std::atomic<long> gAllocations{0};
void* operator new(std::size_t size) {
  gAllocations.fetch_add(1, std::memory_order_relaxed);
  if (void* p = std::malloc(size ? size : 1)) return p;
  throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

static int gFailures = 0;
#define CHECK(cond)                                                          \
  do {                                                                       \
    if (!(cond)) {                                                           \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);            \
      ++gFailures;                                                           \
    }                                                                        \
  } while (0)
#define CHECK_NEAR(a, b, tol) CHECK(std::fabs((a) - (b)) <= (tol))

using namespace dihedra;

// Drive the mapper like the app does: hinge events plus a tick per frame.
struct Rig {
  HingeMapper mapper;
  double t = 0.0;
  MapperOutput out{1.0f, 0.0f};
  explicit Rig(MapperConfig c = {}) : mapper(c) {}
  void hold(float degrees, double seconds, HingeStatus s = HingeStatus::PartiallyOpen) {
    const double dt = 1.0 / 120.0;
    for (double end = t + seconds; t < end; t += dt) {
      mapper.onHinge(degrees, s, t);
      out = mapper.tick(t);
    }
  }
  void sweep(float from, float to, double seconds) {
    const double dt = 1.0 / 120.0;
    const int steps = static_cast<int>(seconds / dt);
    for (int i = 0; i <= steps; ++i, t += dt) {
      const float a = static_cast<float>(i) / static_cast<float>(steps);
      mapper.onHinge(from + (to - from) * a, HingeStatus::PartiallyOpen, t);
      out = mapper.tick(t);
    }
  }
};

// One detent band in degrees, and the hinge angle at the center of band k.
static constexpr float kBand = (tuning::kFlatDegrees - tuning::kSteepDegrees) /
                               (static_cast<float>(tuning::kMaxK - tuning::kMinK) + 0.5f);
static float bandCenter(int k) { return tuning::kFlatDegrees - kBand * static_cast<float>(k - 1); }

static void testSpringExactness() {
  Spring a, b;
  a.omega = b.omega = 7.0f;
  a.reset(1.0f);
  b.reset(1.0f);
  a.step(5.0f, 0.1f);
  for (int i = 0; i < 10; ++i) b.step(5.0f, 0.01f);
  CHECK_NEAR(a.value, b.value, 1e-4f);
  CHECK_NEAR(a.velocity, b.velocity, 1e-3f);
  for (int i = 0; i < 200; ++i) a.step(5.0f, 0.01f);
  CHECK_NEAR(a.value, 5.0f, 1e-3f);
  // Critically damped: never overshoots a step.
  Spring c;
  c.omega = 7.0f;
  c.reset(1.0f);
  float peak = 1.0f;
  for (int i = 0; i < 1000; ++i) peak = std::max(peak, c.step(2.0f, 0.005f));
  CHECK(peak <= 2.0f + 1e-5f);
}

static void testOneEuro() {
  OneEuroFilter f;
  for (int i = 0; i < 100; ++i) CHECK_NEAR(f.filter(90.0f, i / 120.0), 90.0f, 1e-5f);
  // Step input converges.
  double t = 1.0;
  float y = 0.0f;
  for (int i = 0; i < 240; ++i, t += 1.0 / 120.0) y = f.filter(120.0f, t);
  CHECK_NEAR(y, 120.0f, 0.5f);
  // Duplicate timestamp returns the previous value.
  CHECK_NEAR(f.filter(0.0f, t - 1.0 / 120.0), y, 1e-6f);
}

static void testPosition() {
  HingeMapper m;
  CHECK_NEAR(m.position(180.0f), 1.0f, 1e-5f);
  CHECK_NEAR(m.position(tuning::kSteepDegrees), 8.5f, 1e-5f);
  CHECK_NEAR(m.position(10.0f), 8.5f, 1e-5f);   // clamps
  CHECK_NEAR(m.position(200.0f), 0.5f, 1e-5f);  // clamps
  for (int k = 1; k <= 8; ++k) CHECK_NEAR(m.position(bandCenter(k)), static_cast<float>(k), 1e-4f);
}

static void testDetentCommitAfterDwell() {
  Rig r;
  r.hold(bandCenter(1), 0.5);
  CHECK_NEAR(r.out.kTarget, 1.0f, 1e-6f);
  // Jump to band 3: after 0.1 s not committed yet (filter lag plus dwell).
  r.hold(bandCenter(3), 0.1);
  CHECK_NEAR(r.out.kTarget, 1.0f, 1e-6f);
  r.hold(bandCenter(3), 0.6);
  CHECK_NEAR(r.out.kTarget, 3.0f, 1e-6f);
  CHECK(std::fabs(r.out.fine) < 0.1f);
}

static void testHysteresis() {
  Rig r;
  r.hold(bandCenter(3), 1.0);
  CHECK_NEAR(r.out.kTarget, 3.0f, 1e-6f);
  // Sit right on the 3/4 boundary with +-1 degree jitter: stays at 3.
  const float boundary = tuning::kFlatDegrees - kBand * 2.5f;
  const double dt = 1.0 / 120.0;
  for (int i = 0; i < 600; ++i, r.t += dt) {
    r.mapper.onHinge(boundary + ((i % 2) ? 1.0f : -1.0f), HingeStatus::PartiallyOpen, r.t);
    r.out = r.mapper.tick(r.t);
    CHECK_NEAR(r.out.kTarget, 3.0f, 1e-6f);
  }
  // Fine reports where we are inside the band.
  CHECK(r.out.fine > 0.5f);
}

static void testQuickSweepCommitsNothing() {
  Rig r;
  r.hold(bandCenter(2), 1.0);
  r.sweep(bandCenter(2), bandCenter(7), 0.3);  // about 190 deg/s
  r.hold(bandCenter(7), 0.05);
  CHECK_NEAR(r.out.kTarget, 2.0f, 1e-6f);  // passed bands 3..6 without committing
  r.hold(bandCenter(7), 0.8);
  CHECK_NEAR(r.out.kTarget, 7.0f, 1e-6f);
}

static void testClosingLatchesRestedState() {
  Rig r;
  r.hold(bandCenter(3), 1.5);
  CHECK_NEAR(r.out.kTarget, 3.0f, 1e-6f);
  r.sweep(bandCenter(3), 8.0f, 0.4);  // fast close; status still says partiallyOpen
  CHECK_NEAR(r.out.kTarget, 3.0f, 1e-6f);  // under kClosedDegrees counts as closed
  r.hold(5.0f, 2.0, HingeStatus::Closed);
  CHECK_NEAR(r.out.kTarget, 3.0f, 1e-6f);
  // Reopen to band 5 and settle.
  r.hold(bandCenter(5), 1.0);
  CHECK_NEAR(r.out.kTarget, 5.0f, 1e-6f);
}

static void testLaggingStatusCountsAsClosed() {
  // Closing that slows to a stop before the status says closed. iOS has
  // reported closed by 66 degrees at the latest, so 55 counts as closed
  // anyway, and the end of closing never becomes the remembered state.
  Rig r;
  r.hold(bandCenter(3), 1.5);
  const float nearlyShut = 55.0f;
  r.sweep(bandCenter(3), nearlyShut, 0.4);
  r.hold(nearlyShut, 1.0);  // status still partiallyOpen
  CHECK_NEAR(r.out.kTarget, 3.0f, 1e-6f);
  r.hold(5.0f, 1.0, HingeStatus::Closed);
  CHECK_NEAR(r.out.kTarget, 3.0f, 1e-6f);
}

static void testTopBandBeforeCoverScreen() {
  // iOS reports closed, and moves the app to the cover screen, from about
  // 85 degrees. k = 8 must be reached above that, and closing keeps it.
  Rig r;
  r.hold(bandCenter(1), 1.0);
  r.hold(90.0f, 1.0);
  CHECK_NEAR(r.out.kTarget, 8.0f, 1e-6f);
  r.hold(84.0f, 1.0, HingeStatus::Closed);
  CHECK_NEAR(r.out.kTarget, 8.0f, 1e-6f);
}

static void testFullyOpenIsSingleMirror() {
  Rig r;
  r.hold(bandCenter(4), 1.0);
  r.hold(180.0f, 1.0, HingeStatus::FullyOpen);
  CHECK_NEAR(r.out.kTarget, 1.0f, 1e-6f);
}

static void testContinuousMode() {
  MapperConfig c;
  c.detents = false;
  Rig r(c);
  r.hold(tuning::kFlatDegrees - kBand * 2.3f, 2.0);  // x = 3.3
  CHECK_NEAR(r.out.kTarget, 3.3f, 0.02f);
  CHECK_NEAR(r.out.fine, 0.0f, 1e-6f);
}

static void testHoldFreezesThenFollows() {
  Rig r;
  r.hold(bandCenter(3), 1.0);
  CHECK_NEAR(r.out.kTarget, 3.0f, 1e-6f);
  const float fine = r.out.fine;
  r.mapper.setHeld(true);
  CHECK(r.mapper.held());
  // Folding while held changes nothing, not even the fine offset.
  r.sweep(bandCenter(3), bandCenter(6), 0.5);
  r.hold(bandCenter(6), 1.0);
  CHECK_NEAR(r.out.kTarget, 3.0f, 1e-6f);
  CHECK_NEAR(r.out.fine, fine, 1e-6f);
  // The mapper tracked the hinge underneath, so release lands on band 6
  // at once instead of waiting out another dwell.
  r.mapper.setHeld(false);
  r.hold(bandCenter(6), 1.0 / 120.0);
  CHECK_NEAR(r.out.kTarget, 6.0f, 1e-6f);

  // Closing while held keeps the held state, and it stays latched after
  // release until the phone opens again.
  r.hold(bandCenter(6), 1.0);
  r.mapper.setHeld(true);
  r.hold(bandCenter(2), 1.0);
  r.hold(5.0f, 1.0, HingeStatus::Closed);
  CHECK_NEAR(r.out.kTarget, 6.0f, 1e-6f);
  r.mapper.setHeld(false);
  r.hold(5.0f, 1.0, HingeStatus::Closed);
  CHECK_NEAR(r.out.kTarget, 6.0f, 1e-6f);
  r.hold(bandCenter(4), 1.0);
  CHECK_NEAR(r.out.kTarget, 4.0f, 1e-6f);
}

// Plays the engine as DHCore does: fingers through Touches, a 400-sample
// render per 120 Hz frame, and the picture's step after it.
struct Hands {
  Engine& e;
  Touches touches;
  std::vector<float> left = std::vector<float>(400);
  std::vector<float> right = std::vector<float>(400);
  std::vector<float> recorded;  // the left channel, while record is set
  bool record = false;
  explicit Hands(Engine& engine) : e(engine) {}
  int down(long id, Vec2 p, Instrument i = Instrument::Glass) {
    return touches.began(id, p, i, e.controls());
  }
  void move(long id, Vec2 p) { touches.moved(id, p, e.controls()); }
  void up(long id) { touches.ended(id, e.controls()); }
  void frames(int n) {
    for (int f = 0; f < n; ++f) {
      e.render(left.data(), right.data(), 400);
      touches.step(1.0f / 120.0f);
      if (record) recorded.insert(recorded.end(), left.begin(), left.end());
    }
  }
};

static void testEngine() {
  Engine e;
  std::vector<float> left(8192), right(8192);

  // Silent until the gain target is raised.
  e.render(left.data(), right.data(), 512);
  float peak = 0.0f;
  for (int i = 0; i < 512; ++i) peak = std::max(peak, std::fabs(left[i]));
  CHECK(peak == 0.0f);

  e.controls().gainTarget.store(1.0f);
  e.controls().kTarget.store(3.0f);
  e.controls().morphTarget.store(1.0f);  // the thumb's full push

  // Odd buffer sizes exercise the partial-block path. Every instrument plays,
  // its drone and its notes, held, bowed and stolen. No allocations allowed.
  Touches touches;
  const size_t sizes[] = {1, 7, 12, 13, 256, 511, 1024, 4096};
  const long before = gAllocations.load();
  bool finite = true;
  float maxAbs = 0.0f;
  long id = 0;
  for (int rep = 0; rep < 60; ++rep) {
    const auto instrument = static_cast<Instrument>((rep / 20) % kInstruments);
    e.controls().instrument.store(static_cast<int>(instrument));
    if (rep % 20 < 14) {
      touches.began(++id, {0.1f * static_cast<float>(rep % 7), 0.3f}, instrument, e.controls());
    }
    touches.moved(id, {0.4f * std::cos(0.7f * static_cast<float>(rep)), 0.5f}, e.controls());
    if (rep % 3 == 0) touches.ended(id - 2, e.controls());
    for (size_t n : sizes) {
      e.render(left.data(), right.data(), n);
      for (size_t i = 0; i < n; ++i) {
        finite = finite && std::isfinite(left[i]) && std::isfinite(right[i]);
        maxAbs = std::max(maxAbs, std::max(std::fabs(left[i]), std::fabs(right[i])));
      }
    }
  }
  touches.endAll(e.controls());
  CHECK(gAllocations.load() == before);
  CHECK(finite);
  CHECK(maxAbs > 0.1f);
  // The limiter holds the output near 0.8, and the ceiling under 1, however
  // many notes ring.
  CHECK(maxAbs <= 1.0f);
  CHECK_NEAR(e.currentK(), 3.0f, 1e-3f);
  CHECK(e.currentGain() > 0.99f);

  // Mono buffer path.
  e.render(left.data(), nullptr, 100);
  CHECK(std::isfinite(left[99]));

  // Release is fast: 150 ms after the target drops, the level is near silent.
  e.controls().gainTarget.store(0.0f);
  e.render(left.data(), right.data(), 7200);
  CHECK(e.currentGain() < 0.01f);
}

static void testEurorackFMMatchesUpstream() {
  // Samples rendered by the upstream engine (plaits/dsp/engine/fm_engine.cc
  // at f4cfa76) from these frequencies, depth and feedback, with its ramps
  // starting at zero. The port's own sine table differs from upstream's in
  // the last bit of 4 values, which moves the output by about 3e-5.
  struct Case {
    float carrier, modulator, amount, feedback;
    float out[8], aux[8];  // samples 59, 119, ... 479
  };
  const Case cases[] = {
      {0.00153358269f, 0.00283042877f, 0.720000029f, 0.0f,
       {-0.6806858f, 0.5981702f, -0.5234749f, -0.7511883f, 0.3455241f, 0.9097989f, -0.6815007f,
        0.2881171f},
       {0.2600222f, 0.2718256f, 0.3741468f, -0.4887782f, -0.2313416f, 0.9972638f, 0.7937097f,
        -0.02845994f}},
      {0.000766791345f, 0.00265594199f, 1.28000009f, 0.700000048f,
       {0.04804746f, -0.01446873f, -0.2436055f, -0.6484803f, 0.4451418f, -0.7192175f, -0.2283236f,
        -0.3256709f},
       {0.3315334f, 0.8284703f, 0.9242604f, 0.7657452f, -0.3898287f, 0.9243024f, -0.3749707f,
        -0.5108317f}},
      {0.00306716538f, 0.00372652407f, 0.5f, -0.600000024f,
       {0.8990485f, -0.6020702f, -0.9744546f, -0.9590811f, -0.02433852f, -0.8897436f, 0.9594715f,
        -0.969029f},
       {0.3600428f, -0.6922646f, -0.348891f, 0.9220534f, -0.9544218f, 0.356387f, -0.834824f,
        -0.9768583f}},
  };
  for (const Case& c : cases) {
    eurorack::FMEngine fm;
    fm.init();
    float out[480], aux[480];
    for (int b = 0; b < 40; ++b) {
      fm.render(c.carrier, c.modulator, c.amount, c.feedback, out + 12 * b, aux + 12 * b, 12);
    }
    for (int i = 0; i < 8; ++i) {
      CHECK_NEAR(out[59 + 60 * i], c.out[i], 1e-4f);
      CHECK_NEAR(aux[59 + 60 * i], c.aux[i], 1e-4f);
    }
  }
}

static void testEurorackVoicesMatchUpstream() {
  // Samples rendered by the upstream voices at f4cfa76 (ModalVoice and
  // StringVoice from plaits/dsp/physical_modelling, LPGEnvelope and
  // LowPassGate from plaits/dsp/envelope.h and fx/low_pass_gate.h), in
  // 12-sample blocks with the outputs cleared each block, struck in the
  // first. The ports render bit for bit the same with the same compiler;
  // the tolerance allows for another's rounding.
  struct Case {
    bool strings, sustain;
    float accent, hz, structure, brightness, damping;
    float out[8];  // samples 59, 299, ... 1739
  };
  const Case cases[] = {
      {false, false, 0.8f, 330.0f, 0.7f, 0.6f, 0.8f,
       {0.1900341f, 0.4933375f, 0.03350248f, 0.05074693f, -0.0585574f, -0.01079601f,
        0.2376921f, -0.03159624f}},
      {false, true, 0.6f, 146.83f, 0.45f, 0.35f, 0.8f,
       {0.08954268f, -0.1134331f, 0.01737202f, 0.1036256f, 0.0956036f, 0.02173783f,
        0.2465063f, 0.1979679f}},
      {true, false, 0.8f, 196.0f, 0.7f, 0.5f, 0.6f,
       {0.1393331f, -0.08011432f, -0.2027455f, -0.2603827f, 0.1863337f, 0.04427905f,
        -0.07321842f, 0.02473222f}},
      {true, false, 0.8f, 146.83f, 0.08f, 0.4f, 0.97f,
       {-0.379163f, -0.08828792f, 0.03859759f, 0.08668447f, -0.07446706f, -0.1377597f,
        0.08602691f, 0.248379f}},
      {true, true, 0.6f, 146.83f, 0.3f, 0.4f, 0.8f,
       {0.2020829f, 0.006808006f, 0.6899396f, -0.06410882f, -0.2341156f, 0.7063915f,
        0.719918f, -0.08433177f}},
  };
  for (const Case& c : cases) {
    auto modal = std::make_unique<eurorack::ModalVoice>();
    auto string = std::make_unique<eurorack::StringVoice>();
    modal->init();
    string->init();
    std::vector<float> out;
    float temp[12], block[12], aux[12];
    for (int b = 0; b < 150; ++b) {
      std::fill(block, block + 12, 0.0f);
      std::fill(aux, aux + 12, 0.0f);
      if (c.strings) {
        string->render(c.sustain, b == 0, c.accent, c.hz / 48000.0f, c.structure, c.brightness,
                       c.damping, temp, block, aux, 12);
      } else {
        modal->render(c.sustain, b == 0, c.accent, c.hz / 48000.0f, c.structure, c.brightness,
                      c.damping, temp, block, aux, 12);
      }
      out.insert(out.end(), block, block + 12);
    }
    for (int i = 0; i < 8; ++i) CHECK_NEAR(out[59 + 240 * i], c.out[i], 1e-4f);
  }

  // The gate on a 660 Hz sine: struck, struck again, held open at 0.6, then
  // let go, with voice.cc's decay times for decay 0.75 and colour 0.5.
  const float gatePins[8] = {-0.4241359f, 0.2880848f, 0.945333f, -0.285443f,
                             -0.9054796f, 0.2661628f, 0.867749f, -0.2214223f};
  eurorack::LPGEnvelope envelope;
  eurorack::LowPassGate gate;
  envelope.init();
  gate.init();
  const eurorack::GateDecay decay = eurorack::gateDecay(0.75f, 0.5f);
  const float f0 = 220.0f / 48000.0f;
  envelope.trigger();
  std::vector<float> gated;
  double phase = 0.0;
  for (int b = 0; b < 400; ++b) {
    float x[12];
    for (float& v : x) {
      v = static_cast<float>(std::sin(phase));
      phase += 2.0 * M_PI * f0 * 3.0;
    }
    if (b < 150) {
      envelope.processPing(eurorack::gateAttack(f0), decay.shortDecay, decay.decayTail, 0.5f);
    } else {
      envelope.processLP(b < 250 ? 0.6f : 0.0f, decay.shortDecay, decay.decayTail, 0.5f);
    }
    if (b == 100) envelope.trigger();
    gate.process(envelope.gain(), envelope.frequency(), envelope.hfBleed(), x, 12);
    gated.insert(gated.end(), x, x + 12);
  }
  for (int i = 0; i < 8; ++i) CHECK_NEAR(gated[59 + 600 * i], gatePins[i], 1e-4f);
}

// Power at hz in one second of x, from a Hann-windowed DFT.
static double power(const std::vector<float>& x, double hz) {
  double re = 0, im = 0;
  for (size_t i = 0; i < x.size(); ++i) {
    const double w = 0.5 - 0.5 * std::cos(2.0 * M_PI * i / (x.size() - 1));
    const double ph = 2.0 * M_PI * hz * i / 48000.0;
    re += w * x[i] * std::cos(ph);
    im += w * x[i] * std::sin(ph);
  }
  return re * re + im * im;
}

static void testHarmonicAtIntegerK() {
  // With the voice an octave down, a whole number k puts every partial on a
  // multiple of half the root. Between whole numbers they leave that grid.
  auto settle = [](float k) {
    Engine e;
    e.controls().gainTarget.store(1.0f);
    e.controls().kTarget.store(k);
    std::vector<float> left(48000), right(48000);
    e.render(left.data(), right.data(), 48000);  // settle
    e.render(left.data(), right.data(), 48000);
    return left;
  };
  // Powers relative to the carrier's.
  const double root = tuning::kRootHz;
  const std::vector<float> two = settle(2.0f);
  const double carrier = power(two, root);
  CHECK(power(two, root * 3.0) > 0.1 * carrier);   // carrier + modulator
  CHECK(power(two, root * 0.5) > 0.1 * carrier);   // the sub voice
  CHECK(power(two, root * 2.25) < 1e-4 * carrier);  // nothing off the grid

  const std::vector<float> between = settle(2.3f);
  CHECK(power(between, root * 3.3) > 0.1 * power(between, root));
}

// Frequency of the strongest partial within span Hz of hz, to 0.05 Hz.
static double peakNear(const std::vector<float>& x, double hz, double span) {
  double best = hz, bestPower = -1.0;
  for (double f = hz - span; f <= hz + span; f += 0.05) {
    const double p = power(x, f);
    if (p > bestPower) {
      bestPower = p;
      best = f;
    }
  }
  return best;
}

static void testRoughFeedbackMapping() {
  CHECK(roughFeedback(0.0f) == 0.0f);
  CHECK(roughFeedback(-1.0f) == 0.0f);
  CHECK_NEAR(roughFeedback(1.0f), tuning::kRoughFeedback, 1e-6f);
  CHECK_NEAR(roughFeedback(2.0f), tuning::kRoughFeedback, 1e-6f);
  CHECK(roughFeedback(0.5f) < roughFeedback(0.25f));  // more push, more (negative) feedback
}

static void testRoughFeedbackDrifts() {
  // The thumb's push pulls whole-number k flat, evenly with the push, and on
  // release the spring brings it back in tune. k = 1 stays in tune, which is
  // why the shader keeps the seam shut there. The breath changes the FM
  // depth, which changes the drift, so each push gets its own engine and
  // all are compared at the same moment.
  const double root = tuning::kRootHz * (1.0 - tuning::kDetune);  // the left voice
  auto engine = [](float k, float push) {
    auto e = std::make_unique<Engine>();
    e->controls().gainTarget.store(1.0f);
    e->controls().kTarget.store(k);
    e->controls().morphTarget.store(push);
    return e;
  };
  auto partial = [&](Engine& e, double seconds, double hz) {
    std::vector<float> left(48000), right(48000);
    for (double t = 0.0; t < seconds; t += 1.0) e.render(left.data(), right.data(), 48000);
    return peakNear(left, hz, 2.5);  // in the last second
  };

  const double sum = root * 4.0;  // at k = 3, carrier + modulator
  auto rest = engine(3.0f, 0.0f), half = engine(3.0f, 0.5f), full = engine(3.0f, 1.0f);
  const double inTune = partial(*rest, 3.0, sum);
  const double halfDrift = partial(*half, 3.0, sum) - inTune;
  const double fullDrift = partial(*full, 3.0, sum) - inTune;
  CHECK(fullDrift < -1.0);
  CHECK_NEAR(halfDrift, 0.5 * fullDrift, 0.2 * std::fabs(fullDrift));

  full->controls().morphTarget.store(0.0f);
  CHECK_NEAR(partial(*full, 2.0, sum), partial(*rest, 2.0, sum), 0.1);

  auto single = engine(1.0f, 0.0f), singlePushed = engine(1.0f, 1.0f);
  CHECK_NEAR(partial(*singlePushed, 3.0, root * 2.0), partial(*single, 3.0, root * 2.0), 0.1);
}

static void testMorphSpringMatchesPicture() {
  // DHCore steps the picture's spring once a frame and the engine steps its
  // own once a block. The spring's exact step keeps the two together.
  Engine e;
  e.controls().morphTarget.store(1.0f);
  std::vector<float> left(12000), right(12000);
  e.render(left.data(), right.data(), 12000);  // 0.25 s
  Spring picture;
  picture.omega = tuning::kMorphOmega;
  for (int frame = 0; frame < 30; ++frame) picture.step(1.0f, 0.25f / 30.0f);
  CHECK_NEAR(e.currentMorph(), picture.value, 1e-3f);

  e.controls().morphTarget.store(0.0f);
  std::vector<float> second(48000), secondRight(48000);
  e.render(second.data(), secondRight.data(), 48000);
  CHECK(e.currentMorph() < 0.01f);
}

static void testFoldK() {
  CHECK(foldK(3.0f, 0.0f) == 3.0f);
  CHECK_NEAR(foldK(3.0f, 1.0f), 3.0f - tuning::kSeamOpen, 1e-6f);
  CHECK_NEAR(foldK(3.0f, 0.5f), 3.0f - 0.5f * tuning::kSeamOpen, 1e-6f);
  CHECK(foldK(1.0f, 1.0f) == 1.0f);  // a single mirror stays shut
  CHECK_NEAR(foldK(1.5f, 1.0f), 1.5f - 0.5f * tuning::kSeamOpen, 1e-6f);
  CHECK(foldK(0.5f, 0.0f) == 1.0f);
}

static void testFoldVectorFollowsTheFold() {
  // Inside a wedge the fold is a turn or a mirror, so a small step folds
  // exactly as foldVector says, and keeps its length. That's what keeps the
  // glass under a finger moving with the finger.
  unsigned seed = 12345;
  auto uniform = [&seed](float lo, float hi) {
    seed = seed * 1664525u + 1013904223u;
    return lo + (hi - lo) * static_cast<float>(seed >> 8) / 16777216.0f;
  };
  auto inWedge = [](Vec2 p, float k) {
    const float w = 3.14159265f / k;
    const float a = std::fmod(std::atan2(p.x, p.y) + 3.14159265f, w);
    return a > 0.01f && a < w - 0.01f;
  };
  int checked = 0;
  for (float k : {1.0f, 2.0f, 2.5f, 3.0f, 5.3f, 8.0f}) {
    for (int i = 0; i < 400; ++i) {
      const Vec2 p = {uniform(-1.5f, 1.5f), uniform(-1.5f, 1.5f)};
      const float r = std::hypot(p.x, p.y);
      const float angle = uniform(0.0f, 6.2831853f);
      const Vec2 v = {std::cos(angle), std::sin(angle)};
      constexpr float eps = 1e-3f;
      const Vec2 q = {p.x + eps * v.x, p.y + eps * v.y};
      if (r < 0.1f || !inWedge(p, k) || !inWedge(q, k)) continue;
      const Vec2 a = fold(p, k), b = fold(q, k);
      const Vec2 fv = foldVector(p, v, k);
      CHECK_NEAR((b.x - a.x) / eps, fv.x, 2e-3f);
      CHECK_NEAR((b.y - a.y) / eps, fv.y, 2e-3f);
      CHECK_NEAR(std::hypot(fv.x, fv.y), 1.0f, 1e-5f);
      ++checked;
    }
  }
  CHECK(checked > 1500);
}

static double rms(const std::vector<float>& x, size_t from, size_t to) {
  double sum = 0.0;
  for (size_t i = from; i < to; ++i) sum += static_cast<double>(x[i]) * x[i];
  return std::sqrt(sum / static_cast<double>(to - from));
}

// One second's samples, by index.
static size_t at(double seconds) { return static_cast<size_t>(seconds * 48000.0); }

// The notes alone: an engine played by hands, less the same engine with no
// fingers, whose drone (and dust) is identical sample for sample.
static std::vector<float> noteAlone(Instrument instrument, float k,
                                    void (*play)(Hands&), int frames) {
  auto played = std::make_unique<Engine>(), drone = std::make_unique<Engine>();
  for (Engine* e : {played.get(), drone.get()}) {
    e->controls().gainTarget.store(1.0f);
    e->controls().kTarget.store(k);
    e->controls().instrument.store(static_cast<int>(instrument));
    std::vector<float> l(48000), r(48000);
    e->render(l.data(), r.data(), 48000);  // settle the gain and the drone
    e->render(l.data(), r.data(), 48000);
  }
  Hands hands(*played), silent(*drone);
  hands.record = silent.record = true;
  play(hands);
  silent.frames(static_cast<int>(hands.recorded.size() / 400));
  hands.frames(frames - static_cast<int>(hands.recorded.size() / 400));
  silent.frames(frames - static_cast<int>(silent.recorded.size() / 400));
  std::vector<float> out(hands.recorded.size());
  for (size_t i = 0; i < out.size(); ++i) out[i] = hands.recorded[i] - silent.recorded[i];
  return out;
}

static void testStrikePacking() {
  Strike s;
  s.count = 4097;
  s.held = true;
  s.instrument = Instrument::Strings;
  s.note = tuning::kNotes - 1;
  s.pan = -0.5f;
  const Strike u = unpack(pack(s));
  CHECK(u.count == 4097);
  CHECK(u.held);
  CHECK(u.instrument == Instrument::Strings);
  CHECK(u.note == tuning::kNotes - 1);
  CHECK_NEAR(u.pan, -0.5f, 1.0f / 127.0f);
  CHECK_NEAR(unpack(pack(Strike{})).pan, 0.0f, 1.0f / 127.0f);
  // The starting word strikes nothing, and the count wraps.
  CHECK(unpack(0).count == 0 && !unpack(0).held);
  s.count = kCountMask + 1;
  CHECK(unpack(pack(s)).count == 0);
}

static void testNotesByRadius() {
  // Rings from the center out, up a pentatonic scale from the root. The
  // fold keeps the radius, so a note's mirror images are the same note.
  CHECK(noteAt({0.0f, 0.0f}) == 0);
  CHECK(noteAt({0.0f, 0.09f}) == 0);
  CHECK(noteAt({0.09f, 0.12f}) == 1);  // r = 0.15
  CHECK(noteAt({0.0f, 0.55f}) == 5);
  CHECK(noteAt({3.0f, 3.0f}) == tuning::kNotes - 1);
  CHECK(noteAt({0.3f, -0.4f}) == noteAt(fold({0.3f, -0.4f}, 3.0f)));
  CHECK_NEAR(noteHz(0), tuning::kRootHz, 1e-3f);
  CHECK_NEAR(noteHz(3), tuning::kRootHz * std::exp2(7.0f / 12.0f), 1e-2f);  // the fifth
  CHECK_NEAR(noteHz(5), 2.0f * tuning::kRootHz, 1e-2f);                     // the octave
  CHECK(noteHz(-3) == noteHz(0) && noteHz(99) == noteHz(tuning::kNotes - 1));
  CHECK(panAt({-2.0f, 0.0f}) == -tuning::kPanWidth);
  CHECK(panAt({0.0f, 1.0f}) == 0.0f);
}

static void testTouchesPickVoices() {
  SharedControls c;
  Touches t;
  auto word = [&](int i) { return unpack(c.voices[i].strike.load()); };

  const int a = t.began(1, {0.0f, 0.2f}, Instrument::Bells, c);
  CHECK(word(a).held && word(a).count == 1 && word(a).note == 2);
  CHECK(word(a).instrument == Instrument::Bells);
  const int b = t.began(2, {0.5f, 0.0f}, Instrument::Glass, c);
  CHECK(a != b);
  CHECK(word(b).pan > 0.0f);

  // The stroke adds up the finger's travel.
  const float x = c.voices[b].strokeX.load();
  t.moved(2, {0.6f, 0.1f}, c);
  CHECK_NEAR(c.voices[b].strokeX.load() - x, 0.1f, 1e-6f);
  CHECK(word(b).count == 1);  // moving strikes nothing

  t.ended(1, c);
  CHECK(!word(a).held && word(a).count == 1);
  t.ended(1, c);  // a second lift changes nothing
  CHECK(word(a).count == 1);

  // Fill every voice; the one lifted longest ago goes first.
  for (long id = 3; id < 3 + kVoices - 2; ++id) t.began(id, {0.0f, 0.3f}, Instrument::Glass, c);
  CHECK(t.heldCount() == kVoices - 1);
  t.step(0.5f);
  t.ended(4, c);
  t.step(0.1f);
  const int next = t.began(20, {0.0f, 0.3f}, Instrument::Glass, c);
  CHECK(next == a);
  CHECK(word(a).count == 2);

  // With every voice held, the oldest note gives way.
  const int last = t.began(21, {0.0f, 0.3f}, Instrument::Glass, c);
  CHECK(t.heldCount() == kVoices);
  const int stolen = t.began(22, {0.0f, 0.3f}, Instrument::Glass, c);
  CHECK(stolen == b);
  CHECK(t.find(2) < 0);
  CHECK(last != stolen);
  t.moved(2, {0.9f, 0.9f}, c);  // the lost finger moves nothing
  CHECK(t.slot(stolen).id == 22);

  t.endAll(c);
  CHECK(t.heldCount() == 0);
}

static void testStrikePlaysItsNote() {
  // A finger on the octave ring plays the octave above the root, on every
  // instrument. At k = 1 all three are harmonic. Upstream's string runs about
  // 7 cents sharp in the lower octaves (its loop's filters shorten the
  // period a little), so it gets a looser check.
  const double octave = 2.0 * tuning::kRootHz;
  for (int i = 0; i < kInstruments; ++i) {
    const auto instrument = static_cast<Instrument>(i);
    static Instrument current;
    current = instrument;
    const std::vector<float> note = noteAlone(
        instrument, 1.0f,
        [](Hands& h) {
          h.down(1, {0.0f, 0.55f}, current);
          h.frames(6);
          h.up(1);
        },
        150);
    std::vector<float> second(note.begin() + at(0.1), note.begin() + at(1.1));
    const double cents = 1200.0 * std::log2(peakNear(second, octave, 8.0) / octave);
    CHECK(std::fabs(cents) < (instrument == Instrument::Strings ? 9.0 : 1.5));
    CHECK(rms(note, 0, at(0.25)) > 0.05);
  }
}

static void testHoldSustainsAndLiftReleases() {
  // A tap rings out; a held glass note stays open until the finger lifts.
  const std::vector<float> tap = noteAlone(
      Instrument::Glass, 1.0f,
      [](Hands& h) {
        h.down(1, {0.0f, 0.55f});
        h.frames(6);
        h.up(1);
      },
      240);
  const std::vector<float> held = noteAlone(
      Instrument::Glass, 1.0f,
      [](Hands& h) {
        h.down(1, {0.0f, 0.55f});
        h.frames(180);
        h.up(1);
      },
      300);
  const double attack = rms(tap, 0, at(0.25));
  CHECK(rms(tap, at(1.5), at(2.0)) < 0.15 * attack);
  CHECK(rms(held, at(1.0), at(1.5)) > 0.5 * attack);
  CHECK(rms(held, at(2.0), at(2.5)) < 0.5 * rms(held, at(1.0), at(1.5)));

  // Bells ring longer held, as if the finger kept them from damping.
  const std::vector<float> bellTap = noteAlone(
      Instrument::Bells, 1.0f,
      [](Hands& h) {
        h.down(1, {0.0f, 0.55f}, Instrument::Bells);
        h.frames(6);
        h.up(1);
      },
      240);
  const std::vector<float> bellHeld = noteAlone(
      Instrument::Bells, 1.0f,
      [](Hands& h) {
        h.down(1, {0.0f, 0.55f}, Instrument::Bells);
        h.frames(240);
      },
      240);
  CHECK(rms(bellHeld, at(1.5), at(2.0)) > 1.2 * rms(bellTap, at(1.5), at(2.0)));
}

// A held finger circling at 2.5 half sides a second, for frames frames.
static void circle(Hands& h, long id, Vec2 center, int frames) {
  for (int f = 0; f < frames; ++f) {
    const float angle = 2.5f / 0.3f * static_cast<float>(f) / 120.0f;
    h.move(id, {center.x + 0.3f * std::cos(angle), center.y + 0.3f * std::sin(angle)});
    h.frames(1);
  }
}

// The energy in a signal's second difference, where clicks and plucks show.
static double crackle(const std::vector<float>& x, size_t from, size_t to) {
  double sum = 0.0;
  for (size_t i = from + 1; i + 1 < to; ++i) {
    const double d2 = x[i + 1] - 2.0 * x[i] + x[i - 1];
    sum += d2 * d2;
  }
  return sum;
}

static void testBowingSings() {
  // Circling a held bell or string keeps it sounding, like a bow (or a
  // finger round a singing bowl's rim), and lifting lifts the bow: the
  // note rings out, with no pluck.
  for (Instrument instrument : {Instrument::Bells, Instrument::Strings}) {
    static Instrument current;
    current = instrument;
    const std::vector<float> still = noteAlone(
        instrument, 1.0f,
        [](Hands& h) {
          h.down(1, {0.0f, 0.55f}, current);
          h.frames(240);
        },
        240);
    const std::vector<float> bowed = noteAlone(
        instrument, 1.0f,
        [](Hands& h) {
          h.down(1, {0.0f, 0.55f}, current);
          circle(h, 1, {0.0f, 0.55f}, 240);
          h.up(1);
        },
        480);
    CHECK(rms(bowed, at(1.5), at(2.0)) > 1.3 * rms(still, at(1.5), at(2.0)));
    double previous = rms(bowed, at(2.0), at(2.25));
    for (double t = 2.25; t < 3.9; t += 0.25) {
      const double next = rms(bowed, at(t), at(t + 0.25));
      CHECK(next < 1.1 * previous);
      previous = next;
    }
    // Upstream's string plucks itself when its dust stops; here it never does.
    const size_t lift = 240 * 400;
    CHECK(crackle(bowed, lift, lift + 480) < 2.0 * crackle(bowed, lift - 480, lift));

    Engine e;
    Hands h(e);
    h.down(1, {0.0f, 0.55f}, instrument);
    circle(h, 1, {0.0f, 0.55f}, 120);
    CHECK(e.note(0).dust() > 0.0f);
    h.up(1);
    h.frames(1);
    CHECK(e.note(0).dust() == 0.0f);
  }
}

static void testBowBrightensInTune() {
  // Bowing a held glass note at a brisk 2.5 brightens and swells it.
  // Whole-number k stays on the harmonic grid, and when the stroke coasts
  // to a stop the bow is gone.
  auto play = [](bool bow) {
    static bool bowing;
    bowing = bow;
    return noteAlone(
        Instrument::Glass, 3.0f,
        [](Hands& h) {
          h.down(1, {0.0f, 0.05f});  // the root
          if (bowing) {
            circle(h, 1, {0.0f, 0.05f}, 360);
          } else {
            h.frames(360);
          }
        },
        360);
  };
  const std::vector<float> still = play(false), bowed = play(true);
  const std::vector<float> stillTail(still.begin() + at(2.0), still.end());
  const std::vector<float> bowedTail(bowed.begin() + at(2.0), bowed.end());
  const double swell = rms(bowedTail, 0, bowedTail.size()) / rms(stillTail, 0, stillTail.size());
  CHECK(swell > 1.15 && swell < 2.0);

  // k = 3 puts sidebands at 1 +- 3n times the root: n = 2 is 5 and 7.
  const double root = tuning::kRootHz;
  const double brightStill = power(stillTail, root * 7.0) / power(stillTail, root);
  const double brightBowed = power(bowedTail, root * 7.0) / power(bowedTail, root);
  CHECK(brightBowed > 3.0 * brightStill);
  CHECK(power(bowedTail, root * 2.25) < 1e-4 * power(bowedTail, root));  // nothing off the grid

  // The stroke's spring rounds the circle off a little: it follows a turn at
  // w = 2.5 / 0.3 a second with gain omega^2 / (omega^2 + w^2).
  Engine e;
  Hands h(e);
  h.down(1, {0.0f, 0.05f});
  circle(h, 1, {0.0f, 0.05f}, 120);
  const float w = 2.5f / 0.3f, omega2 = tuning::kStrokeOmega * tuning::kStrokeOmega;
  CHECK_NEAR(e.note(0).bow(), bowEnergy(2.5f * omega2 / (omega2 + w * w)), 0.01f);
  h.up(1);
  h.frames(600);
  CHECK(e.note(0).bow() < 0.01f);
}

static void testStrokeCoasts() {
  // Held, the stroke follows the finger at its speed. Let go, it keeps that
  // speed and friction slows it: a third left after kStrokeCoastSeconds, and
  // it travels about speed * kStrokeCoastSeconds in all.
  Engine e;
  Hands h(e);
  h.down(1, {0.0f, 0.3f});
  for (int f = 1; f <= 120; ++f) {
    h.move(1, {2.0f * static_cast<float>(f) / 120.0f, 0.3f});
    h.frames(1);
  }
  const Glide& stroke = e.note(0).stroke();
  CHECK_NEAR(stroke.velocity().x, 2.0f, 0.05f);
  CHECK_NEAR(stroke.velocity().y, 0.0f, 1e-4f);
  // A critically damped spring trails a steady drag by 2 v / omega.
  CHECK_NEAR(stroke.offset().x, e.controls().voices[0].strokeX.load() - 2.0f * 2.0f / tuning::kStrokeOmega,
             0.02f);

  h.up(1);
  const float speed = stroke.speed(), start = stroke.offset().x;
  std::vector<float> left(48000), right(48000);
  e.render(left.data(), right.data(), static_cast<size_t>(tuning::kStrokeCoastSeconds * 48000.0f));
  CHECK_NEAR(stroke.speed(), speed / std::exp(1.0f), 0.01f);
  for (int i = 0; i < 8; ++i) e.render(left.data(), right.data(), 48000);
  CHECK(stroke.speed() < 1e-3f);
  CHECK_NEAR(stroke.offset().x - start, speed * tuning::kStrokeCoastSeconds, 0.01f);

  // A finger that stops while still down stops the stroke, quickly.
  Engine held;
  Hands still(held);
  still.down(1, {0.0f, 0.3f});
  for (int f = 1; f <= 60; ++f) {
    still.move(1, {2.0f * static_cast<float>(f) / 120.0f, 0.3f});
    still.frames(1);
  }
  still.frames(24);  // 0.2 s
  CHECK(held.note(0).stroke().speed() < 0.05f);
}

static void testStrokeMatchesPicture() {
  // Touches steps its copy of each stroke once a frame and the engine steps
  // its own once a block, from the same targets, through a stroke, a coast
  // and a second note on the same voice, which starts where the first left
  // its stroke. The engine takes hold of the stroke where it finds it at its
  // first block after the strike, so a move in the same frame as the touch
  // puts it up to a frame's travel ahead; the two meet within a few frames
  // and step together from then on.
  Engine e;
  Hands h(e);
  float x = 0.0f, y = 0.3f;
  for (int note = 0; note < 2; ++note) {
    if (note == 1) {
      // Five other fingers take the other voices, so this one comes back.
      for (long id = 10; id < 15; ++id) h.down(id, {0.5f, 0.0f});
    }
    const int voice = h.down(1, {x, y});
    CHECK(voice == 0);
    for (int f = 0; f < 240; ++f) {
      if (f < 150) {
        x += 2.5f * std::cos(static_cast<float>(f) * 0.05f) / 120.0f;
        y += 2.5f * std::sin(static_cast<float>(f) * 0.05f) / 120.0f;
        h.move(1, {x, y});
      } else if (f == 150) {
        h.up(1);
      }
      h.frames(1);
      const Glide& picture = h.touches.slot(voice).stroke;
      const Glide& engine = e.note(voice).stroke();
      if (f == 3) {
        // Neither stroke flares the bow at the strike, as one that started
        // anywhere else would.
        CHECK(engine.speed() < 2.5f && picture.speed() < 2.5f);
        CHECK_NEAR(engine.offset().x, picture.offset().x, 2.5f / 120.0f);
        CHECK_NEAR(engine.offset().y, picture.offset().y, 2.5f / 120.0f);
      }
      if (f == 60 || f == 239) {
        CHECK_NEAR(engine.offset().x, picture.offset().x, 1e-3f);
        CHECK_NEAR(engine.offset().y, picture.offset().y, 1e-3f);
        CHECK_NEAR(engine.speed(), picture.speed(), 1e-3f);
      }
    }
  }
}

static void testRipplesSpreadAndFade() {
  // A strike sends a ring out from where it landed at kRippleSpeed, fading
  // over about kRippleSeconds, and the thumb's push makes it linger. The
  // ring stays where the strike landed while the finger moves on, and the
  // glow follows the finger.
  for (float push : {0.0f, 1.0f}) {
    SharedControls c;
    Touches t;
    Ripples r;
    const float dt = 1.0f / 120.0f;
    t.began(1, {0.3f, 0.0f}, Instrument::Bells, c);
    CHECK(r.ripple(0).light == 0.0f);
    t.step(dt);
    r.step(t, push, dt);
    CHECK(r.ripple(0).light == 1.0f && r.ripple(0).radius == 0.0f);
    CHECK_NEAR(r.ripple(0).hue, 3.0f / (tuning::kNotes - 1), 1e-6f);
    for (int f = 0; f < 120; ++f) {
      t.moved(1, {0.3f, 0.002f * static_cast<float>(f)}, c);
      t.step(dt);
      r.step(t, push, dt);
    }
    const Ripple& ring = r.ripple(0);
    CHECK_NEAR(ring.radius, tuning::kRippleSpeed * 1.0f, 1e-3f);
    const float seconds = push > 0.0f ? tuning::kRippleLinger : tuning::kRippleSeconds;
    CHECK_NEAR(ring.light, std::exp(-1.0f / seconds), 1e-3f);
    CHECK(ring.at.x == 0.3f && ring.at.y == 0.0f);
    CHECK_NEAR(ring.glowAt.y, 0.002f * 119.0f, 1e-6f);
  }
}

static void testGlowFollowsTheFinger() {
  // A held finger glows, brighter as it bows; lifted, the glow fades over
  // about kGlowSeconds and the ring keeps going.
  SharedControls c;
  Touches t;
  Ripples r;
  const float dt = 1.0f / 120.0f;
  t.began(1, {0.0f, 0.5f}, Instrument::Glass, c);
  t.step(dt);
  r.step(t, 0.0f, dt);
  CHECK_NEAR(r.ripple(0).glow, tuning::kGlowHeld, 1e-3f);
  Vec2 p = {0.0f, 0.5f};
  for (int f = 0; f < 60; ++f) {
    p.x += 2.5f / 120.0f;
    t.moved(1, p, c);
    t.step(dt);
    r.step(t, 0.0f, dt);
  }
  const float bowed = r.ripple(0).glow;
  CHECK(bowed > tuning::kGlowHeld + 0.3f * (1.0f - tuning::kGlowHeld));
  CHECK_NEAR(bowed, tuning::kGlowHeld + (1.0f - tuning::kGlowHeld) * bowEnergy(t.slot(0).stroke.speed()), 1e-5f);
  t.ended(1, c);
  const float ring = r.ripple(0).light;
  for (int f = 0; f < 48; ++f) {
    t.step(dt);
    r.step(t, 0.0f, dt);
  }
  CHECK_NEAR(r.ripple(0).glow, bowed * std::exp(-0.4f / tuning::kGlowSeconds), 1e-3f);
  CHECK(r.ripple(0).light > 0.0f && r.ripple(0).light < ring);
  // Long gone, both are dark, and a new strike on the voice lights them again.
  for (int f = 0; f < 120 * 20; ++f) {
    t.step(dt);
    r.step(t, 0.0f, dt);
  }
  CHECK(r.ripple(0).glow == 0.0f && r.ripple(0).light == 0.0f);
  const int voice = t.began(2, {-0.2f, 0.0f}, Instrument::Glass, c);
  t.step(dt);
  r.step(t, 0.0f, dt);
  CHECK(r.ripple(voice).light == 1.0f && r.ripple(voice).glow > 0.0f);
}

static void testWakeFollowsFastestStroke() {
  // The wake sits at the fastest stroke's finger with its motion folded
  // into the first wedge, as the shader folds the picture; at rest there's
  // none.
  SharedControls c;
  Touches t;
  CHECK(wakeOf(t, 3.0f).velocity.x == 0.0f && wakeOf(t, 3.0f).velocity.y == 0.0f);
  t.began(1, {0.2f, 0.3f}, Instrument::Glass, c);
  t.began(2, {-0.4f, -0.3f}, Instrument::Glass, c);
  Vec2 slow = {0.2f, 0.3f}, fast = {-0.4f, -0.3f};
  for (int f = 0; f < 30; ++f) {
    slow.x += 0.5f / 120.0f;
    fast.y += 2.0f / 120.0f;
    t.moved(1, slow, c);
    t.moved(2, fast, c);
    t.step(1.0f / 120.0f);
  }
  const Wake w = wakeOf(t, 3.0f);
  const Touches::Slot& s = t.slot(t.find(2));
  CHECK(w.at.x == fast.x && w.at.y == fast.y);
  const Vec2 folded = foldVector(fast, s.stroke.velocity(), 3.0f);
  CHECK_NEAR(w.velocity.x, folded.x, 1e-6f);
  CHECK_NEAR(w.velocity.y, folded.y, 1e-6f);
  CHECK_NEAR(std::hypot(w.velocity.x, w.velocity.y), s.stroke.speed(), 1e-4f);
}

static void testStealIsSmooth() {
  // With every voice held, a new finger takes the oldest note, which fades
  // out over a couple of milliseconds rather than cutting off. Where a cut
  // lands in the old note's wave is luck, so try a dozen moments: as the new
  // strike arrives, the sound never jumps further than the old note's own
  // largest step. A cut jumps five to fifteen times that.
  for (Instrument instrument : {Instrument::Glass, Instrument::Bells, Instrument::Strings}) {
    for (int trial = 0; trial < 12; ++trial) {
      NoteVoice voice;
      voice.init(7);
      Strike s;
      s.count = 1;
      s.held = true;
      s.instrument = instrument;
      s.note = 1;
      std::vector<float> out;
      float l[12], r[12];
      auto block = [&] {
        std::fill(l, l + 12, 0.0f);
        std::fill(r, r + 12, 0.0f);
        voice.update(pack(s), {0.0f, 0.0f}, 12.0f / 48000.0f);
        voice.render(l, r, 12, NoteShared{});
        out.insert(out.end(), l, l + 12);
      };
      for (int b = 0; b < 2000 + 7 * trial; ++b) block();  // about half a second
      const size_t steal = out.size();
      s.count = 2;
      for (int b = 0; b < 400; ++b) block();
      float step = 0.0f;
      for (size_t i = steal - 2400; i < steal; ++i) {
        step = std::max(step, std::fabs(out[i] - out[i - 1]));
      }
      CHECK(std::fabs(out[steal] - out[steal - 1]) < step);
      // And the new note arrives.
      CHECK(rms(out, steal + 2400, steal + 4800) > 0.1 * rms(out, steal - 2400, steal));
    }
  }
}

static void testSwitchCrossfades() {
  // A swipe to bells crosses the drones over on the same spring as the
  // picture's look, without a jump in the sound.
  Engine e;
  e.controls().gainTarget.store(1.0f);
  std::vector<float> l(48000), r(48000);
  e.render(l.data(), r.data(), 48000);
  e.render(l.data(), r.data(), 48000);
  CHECK(e.drone(0) > 0.999f && e.drone(1) < 1e-3f);
  const std::vector<float> glass = l;

  e.controls().instrument.store(static_cast<int>(Instrument::Bells));
  Crossfade picture;
  std::vector<float> out;
  for (int f = 0; f < 240; ++f) {
    e.render(l.data(), r.data(), 400);
    picture.step(1, 1.0f / 120.0f);
    out.insert(out.end(), l.begin(), l.begin() + 400);
    if (f == 30) {
      CHECK(e.drone(0) > 0.1f && e.drone(0) < 0.9f);
      CHECK(e.drone(1) > 0.1f && e.drone(1) < 0.9f);
    }
  }
  CHECK(e.drone(0) < 0.01f && e.drone(1) > 0.99f);
  for (int i = 0; i < kInstruments; ++i) CHECK_NEAR(e.drone(i), picture.weight(i), 1e-3f);
  // No click as they cross. The bells' grains bend the wave a few times more
  // sharply than the glass drone alone; a hard switch, a hundred times.
  auto bend = [](const std::vector<float>& x) {
    float m = 0.0f;
    for (size_t i = 1; i + 1 < x.size(); ++i) {
      m = std::max(m, std::fabs(x[i + 1] - 2.0f * x[i] + x[i - 1]));
    }
    return m;
  };
  CHECK(bend(out) < 10.0f * bend(glass));
}

static void testQuietVoicesRest() {
  // A note that has rung out stops rendering until the next strike.
  Engine e;
  e.controls().gainTarget.store(1.0f);
  Hands h(e);
  h.down(1, {0.0f, 0.3f});
  h.frames(3);
  CHECK(e.note(0).active());
  h.up(1);
  h.frames(120 * 15);
  CHECK(!e.note(0).active());
  h.down(2, {0.0f, 0.3f});
  h.frames(1);
  const int voice = h.touches.find(2);
  CHECK(voice >= 0 && e.note(voice).active());
}

// Share of a signal's energy below hz, from a Hann-windowed DFT with 1 Hz
// bins (the signal is one second long).
static double lowShare(const std::vector<float>& x, int hz) {
  const size_t n = x.size();
  std::vector<double> w(n);
  double total = 0.0;
  for (size_t i = 0; i < n; ++i) {
    w[i] = (0.5 - 0.5 * std::cos(2.0 * M_PI * i / (n - 1))) * x[i];
    total += w[i] * w[i];
  }
  double low = 0.0;
  for (int f = 0; f <= hz; ++f) {
    double re = 0.0, im = 0.0;
    for (size_t i = 0; i < n; ++i) {
      const double ph = 2.0 * M_PI * f * static_cast<double>(i) / static_cast<double>(n);
      re += w[i] * std::cos(ph);
      im += w[i] * std::sin(ph);
    }
    low += (f == 0 ? 1.0 : 2.0) * (re * re + im * im);
  }
  return low / (static_cast<double>(n) * total);
}

static void testHighPass() {
  const float sr = Engine::kSampleRate;
  auto gainAt = [&](float hz) {
    HighPass hp;
    hp.init(tuning::kHighPassHz, sr);
    double in = 0.0, out = 0.0;
    for (int i = 0; i < 2 * 48000; ++i) {
      const float x = hz == 0.0f ? 1.0f : std::sin(2.0f * 3.14159265f * hz * i / sr);
      const float y = hp.process(x);
      if (i >= 48000) {  // skip the settling second
        in += x * x;
        out += y * y;
      }
    }
    return std::sqrt(out / in);
  };
  CHECK_NEAR(gainAt(tuning::kRootHz), 1.0, 0.01);    // the root passes untouched
  CHECK(gainAt(0.5f * tuning::kHighPassHz) < 0.07);  // about -24 dB an octave down
  CHECK(gainAt(0.0f) < 1e-4);                        // no DC
}

static void testNoRumbleNearSingleMirror() {
  // At k = 1 the FM's lower sideband sits at 0 Hz, and while k glides to 1 it
  // sweeps down below hearing. Both must be filtered out.
  Engine e;
  e.controls().gainTarget.store(1.0f);
  std::vector<float> left(48000), right(48000);
  e.render(left.data(), right.data(), 48000);  // settle at k = 1
  e.render(left.data(), right.data(), 48000);
  double meanL = 0.0, meanR = 0.0;
  for (size_t i = 0; i < left.size(); ++i) {
    meanL += left[i];
    meanR += right[i];
  }
  CHECK(std::fabs(meanL / 48000.0) < 1e-3);
  CHECK(std::fabs(meanR / 48000.0) < 1e-3);

  e.controls().kTarget.store(2.0f);
  e.render(left.data(), right.data(), 48000);
  e.controls().kTarget.store(1.0f);
  e.render(left.data(), right.data(), 48000);  // the glide back to 1
  const int subsonic = static_cast<int>(0.5f * tuning::kHighPassHz);
  CHECK(lowShare(left, subsonic) < 1e-3);
  CHECK(lowShare(right, subsonic) < 1e-3);
}

int main() {
  testSpringExactness();
  testOneEuro();
  testPosition();
  testDetentCommitAfterDwell();
  testHysteresis();
  testQuickSweepCommitsNothing();
  testClosingLatchesRestedState();
  testLaggingStatusCountsAsClosed();
  testTopBandBeforeCoverScreen();
  testFullyOpenIsSingleMirror();
  testContinuousMode();
  testHoldFreezesThenFollows();
  testEngine();
  testEurorackFMMatchesUpstream();
  testEurorackVoicesMatchUpstream();
  testHarmonicAtIntegerK();
  testRoughFeedbackMapping();
  testRoughFeedbackDrifts();
  testMorphSpringMatchesPicture();
  testFoldK();
  testFoldVectorFollowsTheFold();
  testStrikePacking();
  testNotesByRadius();
  testTouchesPickVoices();
  testStrikePlaysItsNote();
  testHoldSustainsAndLiftReleases();
  testBowingSings();
  testBowBrightensInTune();
  testStrokeCoasts();
  testStrokeMatchesPicture();
  testRipplesSpreadAndFade();
  testGlowFollowsTheFinger();
  testWakeFollowsFastestStroke();
  testStealIsSmooth();
  testSwitchCrossfades();
  testQuietVoicesRest();
  testHighPass();
  testNoRumbleNearSingleMirror();
  if (gFailures == 0) {
    std::printf("All core tests passed.\n");
    return 0;
  }
  std::printf("%d check(s) failed.\n", gFailures);
  return 1;
}
