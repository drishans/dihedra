// Dihedra: tuning constants shared by the audio and visual paths.
#pragma once

namespace dihedra::tuning {

// Hinge range. 180 degrees is flat. From about 85 degrees iOS reports the
// phone closed and moves the app to the cover screen (it flickers between
// the screens there), so the symmetry range is stretched across
// [kSteep, kFlat], which keeps every k on the inner screen with a margin.
inline constexpr float kFlatDegrees = 180.0f;
inline constexpr float kSteepDegrees = 95.0f;
// Below this the phone counts as closed even if the status lags. iOS has
// reported closed as late as 66 degrees.
inline constexpr float kClosedDegrees = 60.0f;

// Symmetry k = 180 / mirror angle. k = 1 is a single mirror.
inline constexpr int kMinK = 1;
inline constexpr int kMaxK = 8;

// Detents. One unit is one band, about 11 degrees of hinge travel.
inline constexpr float kHysteresis = 0.2f;     // about 2 degrees
inline constexpr double kDwellSeconds = 0.2;   // hold this long before committing
inline constexpr float kRestSpeed = 12.0f;     // deg/s; slower than this counts as resting

// One Euro filter on the raw hinge angle (degrees).
inline constexpr float kFilterMinCutoff = 1.0f;  // Hz
inline constexpr float kFilterBeta = 0.02f;
inline constexpr float kFilterDCutoff = 1.0f;    // Hz

// Critically damped springs (rad/s). Audio and visuals use the same values
// so the picture and the sound glide together.
inline constexpr float kSymmetryOmega = 7.0f;  // about 0.7 s between detents
inline constexpr float kFineOmega = 14.0f;
// The thumb's push (the module's morph), and its spring back: rough feedback
// on the glass, longer rings on bells and strings.
inline constexpr float kMorphOmega = 8.0f;
// The bow's stroke follows the finger on a stiff spring, so it feels held.
inline constexpr float kStrokeOmega = 30.0f;

// Let go, the stroke coasts and friction slows it, to about a third of its
// speed every kStrokeCoastSeconds. The wake in the glass coasts with it.
inline constexpr float kStrokeCoastSeconds = 0.8f;

// The bow: a held finger's speed, in half the screen's shorter side per
// second, brightens and swells its note. A gentle stroke is about 0.5, a
// brisk one about 2.5. The bow reaches about two thirds at kBowSpeed and
// saturates past it.
inline constexpr float kBowSpeed = 2.0f;
// At the bow's full, a glass note's FM depth doubles and its gate opens by
// kBowSwell more. Depth only moves the sidebands' levels, never their
// frequencies, so whole-number k stays in tune however hard you bow.
inline constexpr float kBowBrightness = 1.0f;
inline constexpr float kBowSwell = 0.35f;

// Instruments. A two-finger swipe moves between them; the drone underneath
// and the picture's look cross over on this spring.
inline constexpr float kSwitchOmega = 5.0f;  // about a second

// Notes. Where a finger lands picks its note: rings kNoteRing wide from the
// center outward, low to high, up a major pentatonic scale from kRootHz.
inline constexpr float kNoteRing = 0.1f;
inline constexpr int kNotes = 15;  // three octaves
// How far across the stereo field a note sits, at the screen's edge.
inline constexpr float kPanWidth = 0.5f;

// Glass notes: the FM voice through the low pass gate, struck like a
// mallet. Upstream's decay and colour settings, from 0 to 1.
inline constexpr float kGlassDecay = 0.75f;
inline constexpr float kGlassColour = 0.5f;
// A held finger keeps the gate this far open after the strike.
inline constexpr float kHoldLevel = 0.6f;

// Bells and strings. Upstream's damping: how long the resonance rings,
// from 0 (short) to 1 (forever). A held finger rings longer; the thumb's
// push lengthens it toward kLongDamping.
inline constexpr float kRingDamping = 0.8f;
inline constexpr float kHeldDamping = 0.9f;
inline constexpr float kLongDamping = 0.97f;
// Upstream's accent for a strike (its default with nothing in LEVEL), and
// the brightness of the strike, from 0 to 1.
inline constexpr float kStrikeAccent = 0.8f;
inline constexpr float kBellBrightness = 0.45f;
inline constexpr float kStringBrightness = 0.5f;
// Bowing a held bell or string excites it with dust, as upstream does with
// nothing in TRIGGER: louder and denser with the bow. kBowExcite is the
// brightness, and so the density, the bow's full adds; the accents scale
// the dust, so a bowed note sits about as loud as a struck one.
inline constexpr float kBowExcite = 0.3f;
inline constexpr float kBellBowAccent = 0.03f;
inline constexpr float kStringBowAccent = 0.03f;
// The drone under bells and strings: dust sparse enough to hear each grain.
inline constexpr float kBedAccent = 0.5f;
inline constexpr float kBedBrightness = 0.2f;
// The fold picks the material: from k = 1 (harmonic) to k = 8 (most
// stretched), as upstream's structure. 0.27 and 0.25 are where the
// resonator and the string are harmonic.
inline constexpr float kBellStructureFlat = 0.27f;
inline constexpr float kStringStructureFlat = 0.25f;
inline constexpr float kStructureFolded = 0.85f;

// Levels, so a note sits a little above the drone.
inline constexpr float kGlassNoteLevel = 0.25f;
inline constexpr float kBellLevel = 0.55f;
inline constexpr float kStringLevel = 1.2f;
inline constexpr float kBellBedLevel = 0.6f;
inline constexpr float kStringBedLevel = 0.75f;

// Ripples (picture only): a struck note sends a ring of light out from the
// finger at kRippleSpeed, fading over about kRippleSeconds; the thumb's push
// makes it linger, the way it makes bells and strings ring.
inline constexpr float kRippleSpeed = 0.5f;
inline constexpr float kRippleSeconds = 1.2f;
inline constexpr float kRippleLinger = 2.5f;
// A held finger glows kGlowHeld bright, brighter as it bows, to 1 at the
// bow's full. Lifted, the glow fades over about kGlowSeconds.
inline constexpr float kGlowHeld = 0.5f;
inline constexpr float kGlowSeconds = 0.4f;

// Output gain envelope.
inline constexpr float kGainAttackSeconds = 0.8f;
inline constexpr float kGainReleaseSeconds = 0.03f;

// Output high-pass. At k near 1 the FM puts a sideband at (k - 1) times the
// root, which is DC at k = 1 (it thumped on mute) and sweeps down through the
// bass while gliding there. 20 Hz removes the DC and the part below hearing
// and keeps the audible sweep.
inline constexpr float kHighPassHz = 20.0f;

// Drone.
inline constexpr float kRootHz = 146.83f;   // D3
inline constexpr float kDetune = 0.0012f;   // about 2 cents each side
inline constexpr float kOutputLevel = 0.22f;
inline constexpr float kBreathHz = 0.07f;
// FM feedback at the thumb's full push on the glass; at rest there is none.
// Upstream's feedback runs from -1 (rough: the output bends the modulator's
// frequency) through 0 to 1 (brighter: it bends the modulator's phase).
// Rough feedback past about -0.3 pulls whole-number k off the harmonic grid,
// so the sound drifts out of tune the way it does between detents.
inline constexpr float kRoughFeedback = -0.5f;
// How far below its whole number the mirrors' k drops at the thumb's full
// push. Half way to the next one down opens the seam the widest.
inline constexpr float kSeamOpen = 0.5f;
// The voice an octave below the carrier, relative to it.
inline constexpr float kSubLevel = 0.5f;

}  // namespace dihedra::tuning
