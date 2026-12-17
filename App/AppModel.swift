import QuartzCore
import SwiftUI

enum HingeAvailability {
  case unknown, present, absent
}

/// App-wide state. Main actor (the target's default isolation).
@Observable
final class AppModel {
  let core: DHCore
  let audio: AudioController
  let camera: CameraFeed

  private(set) var hingeAvailability: HingeAvailability = .unknown

  /// Stand-in hinge for iPhones without one (and for debugging on a Duo).
  /// Same scale as the real hinge, from DHCore.steepDegrees (the most
  /// folded) to DHCore.flatDegrees. Starts at k = 4.
  var virtualAngle: Double = 146 {
    didSet { if usesVirtualHinge { pushVirtualAngle() } }
  }

  var soundMode: SoundMode {
    didSet {
      soundMode.store()
      audio.mode = soundMode
    }
  }

  var pictureSource: PictureSource {
    didSet {
      pictureSource.store()
      camera.isWanted = pictureSource == .camera
    }
  }

  var cameraFacing: CameraFacing {
    didSet {
      cameraFacing.store()
      camera.facing = cameraFacing
    }
  }

  /// The committed symmetry, rounded. The renderer reports it when it changes.
  var symmetry = 1

  /// Freeze the picture and the sound so the phone can be put down or
  /// regripped without the pattern changing.
  var isHeld = false {
    didSet { core.isHeld = isHeld }
  }

  var isMuted = false {
    didSet { audio.isMuted = isMuted }
  }

  /// What a new note plays.
  var instrument: Instrument {
    didSet {
      instrument.store()
      core.instrument = instrument.core
    }
  }

  /// How far the thumb pushes, from 0 to 1: rough feedback on the glass,
  /// longer rings on the bells and strings.
  var morph: Double = 0 {
    didSet { core.morph = Float(morph) }
  }

  /// Fingers playing notes, at points in the shader's units (from the
  /// screen's center, y up, in half the screen's shorter side). id names a
  /// finger until it ends.
  func touchBegan(id: Int, at p: SIMD2<Float>) { core.touchBegan(id: id, x: p.x, y: p.y) }
  func touchMoved(id: Int, to p: SIMD2<Float>) { core.touchMoved(id: id, x: p.x, y: p.y) }
  func touchEnded(id: Int) { core.touchEnded(id: id) }
  func endAllTouches() { core.endAllTouches() }

  /// Debug: drive the app from the on-screen fold control even on a Duo.
  var simulateHinge = false {
    didSet { if simulateHinge { pushVirtualAngle() } }
  }

  /// Debug: compare detents with a fully continuous fold.
  var detents = true {
    didSet { core.detentsEnabled = detents }
  }

  var usesVirtualHinge: Bool { hingeAvailability == .absent || simulateHinge }

  @ObservationIgnored private var started = false

  init() {
    let core = DHCore()
    let mode = SoundMode.stored
    let instrument = Instrument.stored
    core.instrument = instrument.core
    self.core = core
    self.soundMode = mode
    self.instrument = instrument
    self.audio = AudioController(core: core, mode: mode)

    let source = PictureSource.stored
    let facing = CameraFacing.stored
    let camera = CameraFeed()
    camera.facing = facing
    camera.isWanted = source == .camera
    self.camera = camera
    self.pictureSource = source
    self.cameraFacing = facing
  }

  func start() {
    guard !started else { return }
    started = true
    // onHingeChange may not fire until the hinge moves, and never fires on
    // phones without one. If nothing arrives, fall back to the fold control.
    Task {
      try? await Task.sleep(for: .seconds(1.5))
      if hingeAvailability == .unknown {
        hingeAvailability = .absent
        pushVirtualAngle()
      }
    }
  }

  func hingeChanged(_ context: DeviceHingeContext) {
    guard let hinge = context.hinge else {
      hingeAvailability = .absent
      pushVirtualAngle()
      return
    }
    hingeAvailability = .present
    guard !simulateHinge else { return }
    core.hingeChanged(
      degrees: hinge.angle.degrees,
      status: DHHingeStatus(hinge.status),
      time: CACurrentMediaTime())
  }

  func scenePhaseChanged(_ phase: ScenePhase) {
    audio.scenePhaseChanged(phase)
    camera.isSceneActive = phase == .active
    // Folding the phone plays it as much as touching does, but only touches
    // reset the auto-lock timer, so keep the screen on while the app is in
    // front.
    UIApplication.shared.isIdleTimerDisabled = phase == .active
  }

  private func pushVirtualAngle() {
    core.hingeChanged(degrees: virtualAngle, status: .partiallyOpen, time: CACurrentMediaTime())
  }
}

extension DHHingeStatus {
  init(_ status: DeviceHinge.Status) {
    if status == .closed {
      self = .closed
    } else if status == .fullyOpen {
      self = .fullyOpen
    } else {
      self = .partiallyOpen
    }
  }
}
