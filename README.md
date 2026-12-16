# Dihedra

A pay-once kaleidoscope and instrument for iPhone Duo. Fold the phone and the mirror angle changes, so the symmetry of the picture and the harmony of the sound change together. Touch the picture to play notes over the drone: glass, bells or strings.

Named for the dihedral group, the symmetry of two hinged mirrors.

## Build

Requires Xcode 27.1 (iOS 27.1 SDK) and XcodeGen.

```sh
brew install xcodegen
cp Config/Local.xcconfig.example Config/Local.xcconfig   # add your team ID
xcodegen
open Dihedra.xcodeproj
```

On iPhones and simulators without a hinge the app shows a fold slider instead. Xcode 27.1's Device Hub has no hinge control, so if the iPhone Duo simulator doesn't show the slider, turn on Settings › Debug › Simulate Hinge (Debug builds). Simulators have no cameras, so the Camera picture needs a real phone.

Core tests run anywhere with a C++20 compiler, no Xcode needed:

```sh
make -C core test
```

## How it works

Two mirrors at angle 180/k degrees make a pattern with 2k images. That pattern only closes without a seam when k is a whole number, and two-operator FM with ratio k:1 is only harmonic when k is a whole number. So the picture and the sound lock at the same moments, and both drift out of tune together in between.

The glass's voice is the two-operator FM engine from Emilie Gillet's [eurorack](https://github.com/pichenettes/eurorack) code, run at four times the sample rate, with its voice an octave below mixed in. Upstream snaps the ratio to a table of musical ratios; Dihedra feeds k in directly, so the sound can sit between whole numbers. Two copies, detuned by about 2 cents, make the stereo pair. The bells are the same code's modal resonator (24 modes) and the strings its Karplus-Strong string, each a note at a time; under them the drone is two more of the same, excited by sparse dust so they ring on their own. On the bells and strings the fold picks the material rather than the ratio: harmonic when flat, stiffer and more stretched with each detent.

From about 85° iOS counts the phone as closed and moves the app to the cover screen, so k runs from 1 to 8 between flat and 95°, all on the inner screen. Bands are equal width, about 11 degrees each, a little over twice Apple's stated 5 degree accuracy.

| k | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 |
|---|---|---|---|---|---|---|---|---|
| Hinge (band center) | 180° | 169° | 157° | 146° | 135° | 123° | 112° | 101° |

Detents: a new k commits only after the hinge passes the band edge by about 2 degrees and holds for 0.2 s, then the symmetry and the FM ratio glide there together over about 0.7 s. Quick sweeps commit nothing along the way. Small nudges inside a band turn the glass and brighten the tone without changing the harmony.

### Playing

- Touch the picture to strike a note. Where you touch picks it: rings out from the center, low to high, up a major pentatonic scale from D3 over three octaves, panned by where you touch. Six notes can ring at once; a seventh takes over the oldest held one, which fades out in 2 ms rather than cutting off.
- Hold to sustain. Move a held finger to bow its note: the faster your hand, the brighter and louder it sings, and lifting lifts the bow so the note rings out. On the glass the bow deepens the FM (only the sidebands' levels, so a whole-number k stays in tune); on the bells and strings it excites them with dust, like a bow or a finger round a singing bowl's rim.
- Swipe two fingers sideways together to change the instrument: right for the next (Glass, Bells, Strings), left for the one before. The drone underneath and the picture's look cross over in about a second, and the instrument's name shows for a moment.
- Slide a thumb up the strip along the edge away from the controls (the left edge unless the controls are there) for the morph. On the glass it pushes the voice into rough feedback, the kind that bends the modulator's frequency: every whole-number k above 1 drifts flat, by an amount that grows evenly with the push, so the partials beat, and the fold's k drops with it, so the seam at 6 o'clock opens as far as the sound drifts. On the bells and strings it makes notes ring longer, and the rings of light linger with them. Let go and it springs back. The strip plays no notes.

The picture holds still under your fingers. Each strike sends a ring of light out from where it landed, in the note's color (red at the center through to violet at the edge), bending the picture as it passes like a struck surface; a held finger glows, brighter as it bows; and the fastest stroke drags the picture around your finger in a wake that eases out as the stroke coasts to a stop. All of it happens in the mirrors' first wedge, so every mirror repeats it. Each instrument has its own look: stained glass, hammered bronze turned in rings (2k lobes, so the fold shows), and threads on a loom woven into a web.

Postures:

- Partially open: live control.
- Closed: keeps the last state the phone rested on and keeps playing, with the visuals on the cover screen.
- Fully open: k = 1 (a single mirror) on the inner screen, audio continues.

Controls sit in the iPhone Duo's vertical bar, under the status bar: Hold and Mute at the top, Settings at the bottom. Where the system uses horizontal bars, all three go top trailing. Touch the edge they sit on to show them (the top when the bar is horizontal); they fade after 3 s, or stay while VoiceOver is on. With VoiceOver the picture is a direct touch area, so notes play as you touch, and its actions change the instrument.

- Hold freezes the symmetry and the harmony so the phone can be put down or regripped. The button shows the current k. On release the hinge takes over again and both glide to its angle.
- Mute fades the drone out and releases the audio session, the same as leaving the app.

### Picture

Settings › Picture chooses what sits behind the mirrors: the instrument's look (the default) or the camera. The picture fades between the two whenever the camera starts, stops or is interrupted. At k = 1 the right half of the screen shows the right half of the camera's view and the left half mirrors it; at higher k a narrower wedge from the middle of the view is folded round.

The camera is chosen by the way it faces, Faces Away or Faces You, not by whether it's a front or back camera. On iPhone Duo opening or closing the phone moves the app to the other display, so a camera that faced the scene now faces you. An `AVCaptureDeviceDirectionCoordinator` reports which cameras face which way and Dihedra switches when that changes. A rotation coordinator reports how far to turn the image to keep it level, and the shader does the turn, so the capture system doesn't have to rotate every frame. The mirrors multiply every shake of the hand, so the camera's stabilization is always on: the low latency kind where the camera has it, otherwise preview stabilization. Neither adds a noticeable delay, though both crop the view a little. Camera images never leave the phone and nothing is recorded.

### Threads

```
main thread        onHingeChange -> DHCore -> HingeMapper (One Euro filter, detents)
                   touches -> Fingers -> DHCore -> Touches (a note a finger, strike words, strokes)
                                                   -> Ripples (rings, glows, the wake, for the shader)
                                                  | relaxed atomics
audio thread       AVAudioSourceNode block -> dihedra::Engine (12-sample blocks, 48 kHz)
render (main)      MTKView draw -> DHCore.frame(at:) -> Shaders.metal
camera queues      AVCaptureSession -> CVMetalTextureCache -> latest frame (mutex) -> render
```

Audio and visuals each run the same critically damped spring toward the same targets, so they glide in step. The render block captures a raw C++ pointer and runs only C++: no Swift, Objective-C, ARC, locks or allocation. The core tests check the no-allocation part.

### Layout

```
App/
  DihedraApp.swift, AppModel.swift
  UI/        RootView (hinge, scene phase, toolbar), Fingers (notes, thumb strip, swipe), SettingsView, FoldFallbackControl
  Render/    KaleidoView (MTKView), Renderer, Shaders.metal, DHShaderTypes.h
  Audio/     AudioController (session, engine, interruptions), SoundMode, Instrument
  Camera/    CameraFeed (camera by direction, capture into Metal textures), PictureSource
  Bridge/    DHCore.h/.mm (Objective-C++ face of the core), bridging header
core/
  include/dihedra/  Tuning, Spring, OneEuroFilter, HingeMapper, HighPass, Fold,
                    Controls (main to audio), Touches, Stroke, Ripples, Voices, Engine
    eurorack/       FMEngine, ModalVoice, StringVoice, LowPassGate, Stmlib, Tables
                    (ported from pichenettes/eurorack, MIT)
  tests/            core_tests.cpp
tools/shader_preview.py   numpy port of the shader for quick look checks
```

## Sound settings

iOS can't respect the Silent switch and keep playing when locked at the same time: the ambient category obeys the switch but stops on lock, and background playback needs the playback category, which ignores the switch. So the setting has three choices: Respect Silent Mode (default), Always Play While Open, and Keep Playing When Locked.

## Phase 1 checklist on device

- Does settling into a detent feel good? Tune `kDwellSeconds`, `kHysteresis` and `kSymmetryOmega` in `core/include/dihedra/Tuning.h`.
- Does `onHingeChange` fire on launch, or only once the hinge moves? The app waits 1.5 s before assuming there's no hinge.
- How often do hinge updates arrive while moving and while still?
- Closing: does the app stay active on the cover screen, and does the latched state hold?
- Audio: no clicks at detent glides, launch or backgrounding, in each sound mode.
- Controls: in the vertical bar on the cover screen and on the inner screen in landscape, and in a horizontal bar on the inner screen in portrait. No clicks when muting or unmuting.

## Phase 2 checklist on device

- Camera: the permission prompt appears the first time Camera is chosen, and the picture fades from the glass to the camera and back.
- At k = 1 the camera's view is level in portrait and landscape, on the inner and the cover screen.
- Faces Away and Faces You pick the right camera when partly open, flat and closed, and switch when the phone opens or closes.
- No audio clicks, dropped frames or heat from running the camera alongside the drone.

## Phase 3 checklist on device

- No clicks at detent glides, launch, muting or backgrounding with the new voice.
- The voice an octave down on headphones and on the speaker, and the level against phase 2's drone.
- No extra heat or battery drain from the 4x oversampling.

## Playing checklist on device

- Is it clear what to do? Taps should feel like striking, not scrolling: the picture holds still and the rings answer each finger.
- Notes: the low ones at the center, the high ones at the edge, in tune on every instrument, with no clicks on strike, lift or a seventh finger taking over.
- Hold and bow: a held note sustains, bowing swells it, lifting lets it ring out with no pluck or click.
- Two-finger swipe: reliable when meant, never by accident while bowing two notes. The crossover has no clicks and the name shows.
- Thumb strip: easy to find, about an inch of travel for the full push (`Fingers.morphTravel`). The seam opens on the glass; bells and strings ring longer and the rings linger.
- Touching the controls' edge shows them, and plays no note.
- Levels: notes a little above the drone on each instrument, on the speaker and headphones. Bowed strings and bells not too loud.
- Heat and frame rate with six notes and their rings.
- Camera as the picture: the rings and the wake play over it.

## Roadmap

1. Hinge to drone and a basic shader
2. Full kaleidoscope shader, camera source
3. Two-operator FM engine from pichenettes/eurorack, k as the ratio
4. Notes: touch to strike, bells and strings, rings of light (this)
5. FFT bands into the shader
6. Granular layers

## Contributing

How to propose and write a PR is in [CONTRIBUTING.md](CONTRIBUTING.md). Rules for the code itself, for coding agents and people, are in [AGENTS.md](AGENTS.md).

## License

The code is MIT licensed (see [LICENSE](LICENSE)). The name Dihedra and the app icon are not part of that license, so a published fork needs its own name and icon.

The voices in `core/include/dihedra/eurorack/` are ported from [pichenettes/eurorack](https://github.com/pichenettes/eurorack), which is MIT licensed for its STM32 projects (the AVR projects are GPL, and none of their code is used). Emilie Gillet's copyright and the MIT license sit at the top of each ported file and in Settings › Acknowledgements. The product never uses the "Mutable Instruments" name or module names.
