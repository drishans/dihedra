// Dihedra: Objective-C face of the C++ core. Pure Objective-C so Swift can
// import it through the bridging header without C++ interop mode.
#import <Foundation/Foundation.h>
#import <AVFAudio/AVFAudio.h>

#import "../Render/DHShaderTypes.h"

NS_ASSUME_NONNULL_BEGIN

typedef NS_ENUM(NSInteger, DHHingeStatus) {
  DHHingeStatusClosed = 0,
  DHHingeStatusPartiallyOpen = 1,
  DHHingeStatusFullyOpen = 2,
};

/// What plays. A two-finger swipe moves between them.
typedef NS_ENUM(NSInteger, DHInstrument) {
  DHInstrumentGlass = 0,    // the FM voice, through a low pass gate
  DHInstrumentBells = 1,    // a struck resonator
  DHInstrumentStrings = 2,  // plucked and bowed strings
};

/// What the renderer needs each frame.
typedef struct {
  float k;        // smoothed symmetry (glides between detents)
  float fine;     // smoothed offset inside the current detent, -1..1
  float kTarget;  // committed detent
  float foldK;    // the mirrors' k: k, pulled flat by rough feedback, which opens the seam
  float wakeX;    // the fastest stroke's finger, in the shader's units
  float wakeY;
  float wakeVX;   // and the stroke's motion, folded into the mirrors' first wedge, per second
  float wakeVY;
  float lookGlass;  // how much of each instrument's look, crossing over on a switch
  float lookBells;
  float lookStrings;
  DHVoiceLight lights[DH_VOICE_LIGHTS];  // each voice's ring and glow
} DHFrame;

@interface DHCore : NSObject

/// The core renders at this rate (48 kHz, the eurorack engines' native rate).
@property (class, nonatomic, readonly) double sampleRate;

/// The hinge range the symmetries span, in degrees: the most folded angle
/// (the highest k) and flat (k = 1).
@property (class, nonatomic, readonly) double steepDegrees;
@property (class, nonatomic, readonly) double flatDegrees;

/// Whether the hinge snaps to whole-number symmetries. Main thread.
@property (nonatomic) BOOL detentsEnabled;

/// Freezes the symmetry and the harmony where they are and ignores the
/// hinge until released. Main thread.
@property (nonatomic, getter=isHeld) BOOL held;

/// What a new note plays. Notes already ringing keep their instrument; the
/// drone underneath and the picture's look cross over. Main thread.
@property (nonatomic) DHInstrument instrument;

/// How far the thumb pushes, from 0 to 1: rough feedback on the glass (its
/// sound drifts flat and the seam opens), longer rings on the bells and
/// strings. The sound and the picture spring to it together, and back when
/// it returns to 0. Main thread.
@property (nonatomic) float morph;

/// Fingers on the kaleidoscope, at points in the shader's units: from the
/// screen's center, y up, in half the screen's shorter side. Each finger
/// that lands strikes a note, low at the center and higher toward the edge.
/// Held, the note sustains; moved, the finger bows it. id names the finger
/// until it ends. Main thread.
- (void)touchBeganWithID:(NSInteger)touchID x:(float)x y:(float)y
    NS_SWIFT_NAME(touchBegan(id:x:y:));
- (void)touchMovedWithID:(NSInteger)touchID x:(float)x y:(float)y
    NS_SWIFT_NAME(touchMoved(id:x:y:));
- (void)touchEndedWithID:(NSInteger)touchID NS_SWIFT_NAME(touchEnded(id:));
/// Lifts every finger, as when the gesture is cancelled.
- (void)endAllTouches;

/// Builds the source node. Its render block calls straight into C++ and
/// captures only a raw pointer: no Objective-C, Swift, ARC or allocation
/// on the audio thread. The format's sample rate must equal `sampleRate`.
- (AVAudioSourceNode *)makeSourceNodeWithFormat:(AVAudioFormat *)format
    NS_SWIFT_NAME(makeSourceNode(format:));

/// Main thread. Call for every hinge update; time is CACurrentMediaTime().
- (void)hingeChangedToDegrees:(double)degrees
                       status:(DHHingeStatus)status
                         time:(double)time
    NS_SWIFT_NAME(hingeChanged(degrees:status:time:));

/// Main thread, once per rendered frame. Advances the mapper (filter and
/// detent timers), publishes targets to the audio thread, and returns the
/// smoothed values for the shader.
- (DHFrame)frameAtTime:(double)time NS_SWIFT_NAME(frame(at:));

/// 0 fades out quickly, 1 swells in. Any thread.
- (void)setGainTarget:(float)gain;

@end

NS_ASSUME_NONNULL_END
