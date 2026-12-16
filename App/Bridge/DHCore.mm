#import "DHCore.h"

#include <algorithm>
#include <atomic>
#include <memory>

#include "dihedra/Engine.h"
#include "dihedra/Fold.h"
#include "dihedra/HingeMapper.h"
#include "dihedra/Ripples.h"
#include "dihedra/Spring.h"
#include "dihedra/Touches.h"
#include "dihedra/Tuning.h"

static_assert(DH_VOICE_LIGHTS == dihedra::kVoices, "one light a voice");
static_assert(static_cast<int>(DHInstrumentGlass) == static_cast<int>(dihedra::Instrument::Glass));
static_assert(static_cast<int>(DHInstrumentBells) == static_cast<int>(dihedra::Instrument::Bells));
static_assert(static_cast<int>(DHInstrumentStrings) ==
              static_cast<int>(dihedra::Instrument::Strings));

namespace {

dihedra::HingeStatus ToCore(DHHingeStatus status) {
  switch (status) {
    case DHHingeStatusClosed:
      return dihedra::HingeStatus::Closed;
    case DHHingeStatusFullyOpen:
      return dihedra::HingeStatus::FullyOpen;
    case DHHingeStatusPartiallyOpen:
    default:
      return dihedra::HingeStatus::PartiallyOpen;
  }
}

}  // namespace

@implementation DHCore {
  std::unique_ptr<dihedra::Engine> _engine;
  dihedra::HingeMapper _mapper;
  dihedra::Spring _visualK;
  dihedra::Spring _visualFine;
  dihedra::Spring _visualMorph;
  float _morph;
  DHInstrument _instrument;
  dihedra::Touches _touches;
  dihedra::Ripples _ripples;
  // The looks cross over on the same springs as the drones.
  dihedra::Crossfade _looks;
  dihedra::MapperOutput _lastOutput;
  double _lastFrameTime;
}

+ (double)sampleRate {
  return dihedra::Engine::kSampleRate;
}

+ (double)steepDegrees {
  return dihedra::tuning::kSteepDegrees;
}

+ (double)flatDegrees {
  return dihedra::tuning::kFlatDegrees;
}

- (instancetype)init {
  if ((self = [super init])) {
    _engine = std::make_unique<dihedra::Engine>();
    _visualK.omega = dihedra::tuning::kSymmetryOmega;
    _visualFine.omega = dihedra::tuning::kFineOmega;
    _visualMorph.omega = dihedra::tuning::kMorphOmega;
    _visualK.reset(1.0f);
    _visualFine.reset(0.0f);
    _visualMorph.reset(0.0f);
    _morph = 0.0f;
    _instrument = DHInstrumentGlass;
    _lastOutput = {1.0f, 0.0f};
    _lastFrameTime = -1.0;
  }
  return self;
}

- (BOOL)detentsEnabled {
  return _mapper.config().detents;
}

- (void)setDetentsEnabled:(BOOL)detentsEnabled {
  _mapper.setDetents(detentsEnabled);
}

- (BOOL)isHeld {
  return _mapper.held();
}

- (void)setHeld:(BOOL)held {
  _mapper.setHeld(held);
}

- (DHInstrument)instrument {
  return _instrument;
}

- (void)setInstrument:(DHInstrument)instrument {
  _instrument = static_cast<DHInstrument>(
      std::clamp<NSInteger>(instrument, DHInstrumentGlass, DHInstrumentStrings));
  _engine->controls().instrument.store(static_cast<int>(_instrument), std::memory_order_relaxed);
}

- (float)morph {
  return _morph;
}

- (void)setMorph:(float)morph {
  _morph = std::clamp(morph, 0.0f, 1.0f);
  _engine->controls().morphTarget.store(_morph, std::memory_order_relaxed);
}

- (void)touchBeganWithID:(NSInteger)touchID x:(float)x y:(float)y {
  _touches.began(static_cast<long>(touchID), {x, y}, static_cast<dihedra::Instrument>(_instrument),
                 _engine->controls());
}

- (void)touchMovedWithID:(NSInteger)touchID x:(float)x y:(float)y {
  _touches.moved(static_cast<long>(touchID), {x, y}, _engine->controls());
}

- (void)touchEndedWithID:(NSInteger)touchID {
  _touches.ended(static_cast<long>(touchID), _engine->controls());
}

- (void)endAllTouches {
  _touches.endAll(_engine->controls());
}

- (AVAudioSourceNode *)makeSourceNodeWithFormat:(AVAudioFormat *)format {
  NSAssert(format.sampleRate == dihedra::Engine::kSampleRate,
           @"Dihedra renders at %.0f Hz", dihedra::Engine::kSampleRate);
  // Raw pointer: the block must not retain self or touch Objective-C objects.
  // DHCore owns the engine and outlives the source node (AudioController
  // holds both and stops the engine before letting either go).
  dihedra::Engine *engine = _engine.get();
  return [[AVAudioSourceNode alloc]
      initWithFormat:format
         renderBlock:^OSStatus(BOOL *isSilence, const AudioTimeStamp *timestamp,
                               AVAudioFrameCount frameCount, AudioBufferList *outputData) {
           (void)timestamp;
           AudioBuffer *buffers = outputData->mBuffers;
           float *left = static_cast<float *>(buffers[0].mData);
           float *right =
               outputData->mNumberBuffers > 1 ? static_cast<float *>(buffers[1].mData) : nullptr;
           engine->render(left, right, frameCount);
           *isSilence = NO;
           return noErr;
         }];
}

- (void)publish:(dihedra::MapperOutput)output {
  auto &controls = _engine->controls();
  controls.kTarget.store(output.kTarget, std::memory_order_relaxed);
  controls.fineTarget.store(output.fine, std::memory_order_relaxed);
  _lastOutput = output;
}

- (void)hingeChangedToDegrees:(double)degrees status:(DHHingeStatus)status time:(double)time {
  _mapper.onHinge(static_cast<float>(degrees), ToCore(status), time);
  // Publish right away too, so a close is latched even if no frame renders
  // (for example when the screen locks with background audio on).
  [self publish:_mapper.tick(time)];
}

- (DHFrame)frameAtTime:(double)time {
  const dihedra::MapperOutput output = _mapper.tick(time);
  [self publish:output];

  float dt = 0.0f;
  if (_lastFrameTime >= 0.0) dt = static_cast<float>(std::clamp(time - _lastFrameTime, 0.0, 0.1));
  _lastFrameTime = time;

  DHFrame frame = {};
  frame.k = _visualK.step(output.kTarget, dt);
  frame.fine = _visualFine.step(output.fine, dt);
  frame.kTarget = output.kTarget;
  const float push = _visualMorph.step(_morph, dt);
  _looks.step(static_cast<int>(_instrument), dt);
  frame.lookGlass = _looks.weight(0);
  frame.lookBells = _looks.weight(1);
  frame.lookStrings = _looks.weight(2);
  // Rough feedback, and so the seam, belongs to the glass.
  frame.foldK = dihedra::foldK(frame.k, push * frame.lookGlass);

  _touches.step(dt);
  _ripples.step(_touches, push, dt);
  const dihedra::Wake wake = dihedra::wakeOf(_touches, frame.foldK);
  frame.wakeX = wake.at.x;
  frame.wakeY = wake.at.y;
  frame.wakeVX = wake.velocity.x;
  frame.wakeVY = wake.velocity.y;
  for (int i = 0; i < dihedra::kVoices; ++i) {
    const dihedra::Ripple &r = _ripples.ripple(i);
    frame.lights[i] = {r.at.x, r.at.y, r.radius, r.light, r.glowAt.x, r.glowAt.y, r.glow, r.hue};
  }
  return frame;
}

- (void)setGainTarget:(float)gain {
  _engine->controls().gainTarget.store(gain, std::memory_order_relaxed);
}

@end
