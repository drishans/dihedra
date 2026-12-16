import SwiftUI

/// Follows every finger on the kaleidoscope and decides what each one does.
///
/// - Anywhere else, a finger strikes a note: low at the center, higher
///   toward the edge. Held, it sustains; moved, it bows.
/// - A thumb that lands in the strip along one side plays no note. Sliding
///   it up pushes the morph, and letting go springs it back.
/// - A finger that lands along the controls' edge shows the controls.
/// - Two fingers that land together and sweep sideways change the
///   instrument: right for the next, left for the one before. Their notes
///   ring out.
///
/// A plain class, not observed, so following fingers never redraws the view.
@MainActor
final class Fingers {
  /// Where the thumb's strip and the controls' edge are, in the gesture's
  /// coordinates.
  struct Layout {
    var size: CGSize
    /// The strip's side: true for the left.
    var thumbOnLeft: Bool
    /// The controls' edge: the left or right side when the bar is
    /// vertical, the top when it is horizontal.
    var controlsSide: Side
  }

  enum Side {
    case left, right, top
  }

  enum Action {
    case revealControls
    case switchInstrument(step: Int)
  }

  /// The thumb's strip, and the controls' edge, in points.
  static let thumbWidth: CGFloat = 56
  static let controlsDepth: CGFloat = 44
  /// Thumb travel from no push to the full push.
  static let morphTravel: CGFloat = 140
  /// A swipe: both fingers land within swipeWindow of each other and each
  /// travels swipeDistance sideways, mostly level, within swipeWindow of the
  /// second landing.
  static let swipeDistance: CGFloat = 70
  static let swipeWindow: TimeInterval = 0.5

  private enum Role {
    case note(id: Int)
    case thumb
    case controls
    /// A finger whose swipe changed the instrument: it does nothing more.
    case spent
  }

  private struct Finger {
    var role: Role
    var start: CGPoint
    var location: CGPoint
    var time: TimeInterval
  }

  private var fingers: [SpatialEventCollection.Event.ID: Finger] = [:]
  private var nextID = 0

  /// Takes the fingers' latest events, plays them on the model, and returns
  /// what the view should do.
  func update(_ events: SpatialEventCollection, layout: Layout, model: AppModel) -> [Action] {
    var actions: [Action] = []
    for event in events {
      switch event.phase {
      case .active:
        if fingers[event.id] == nil {
          if let action = began(event, layout: layout, model: model) { actions.append(action) }
        } else {
          if let action = moved(event, layout: layout, model: model) { actions.append(action) }
        }
      case .ended, .cancelled:
        ended(event.id, model: model)
      @unknown default:
        ended(event.id, model: model)
      }
    }
    return actions
  }

  /// Lifts every finger, as when the gesture is cancelled.
  func endAll(model: AppModel) {
    model.endAllTouches()
    if fingers.values.contains(where: { if case .thumb = $0.role { true } else { false } }) {
      model.morph = 0
    }
    fingers.removeAll()
  }

  private func began(_ event: SpatialEventCollection.Event, layout: Layout, model: AppModel) -> Action? {
    let p = event.location
    var finger = Finger(role: .spent, start: p, location: p, time: event.timestamp)
    var action: Action?
    let hasThumb = fingers.values.contains { if case .thumb = $0.role { true } else { false } }
    if inControlsEdge(p, layout) {
      finger.role = .controls
      action = .revealControls
    } else if inThumbStrip(p, layout), !hasThumb {
      finger.role = .thumb
    } else {
      let id = nextID
      nextID += 1
      model.touchBegan(id: id, at: shaderPoint(p, layout))
      finger.role = .note(id: id)
    }
    fingers[event.id] = finger
    return action
  }

  private func moved(_ event: SpatialEventCollection.Event, layout: Layout, model: AppModel) -> Action? {
    guard var finger = fingers[event.id] else { return nil }
    finger.location = event.location
    fingers[event.id] = finger
    switch finger.role {
    case .thumb:
      model.morph = min(max((finger.start.y - event.location.y) / Self.morphTravel, 0), 1)
      return nil
    case .note(let id):
      model.touchMoved(id: id, to: shaderPoint(event.location, layout))
      return swipe(now: event.timestamp, model: model)
    case .controls, .spent:
      return nil
    }
  }

  private func ended(_ id: SpatialEventCollection.Event.ID, model: AppModel) {
    guard let finger = fingers.removeValue(forKey: id) else { return }
    switch finger.role {
    case .note(let id): model.touchEnded(id: id)
    case .thumb: model.morph = 0
    case .controls, .spent: break
    }
  }

  /// Two fingers that landed together and both swept sideways the same way
  /// change the instrument, and their notes ring out.
  private func swipe(now: TimeInterval, model: AppModel) -> Action? {
    let notes = fingers.filter { if case .note = $0.value.role { true } else { false } }
    guard notes.count == 2 else { return nil }
    let pair = Array(notes.values)
    let (a, b) = (pair[0], pair[1])
    guard abs(a.time - b.time) < Self.swipeWindow, now - max(a.time, b.time) < Self.swipeWindow
    else { return nil }
    func sideways(_ f: Finger) -> CGFloat? {
      let dx = f.location.x - f.start.x
      let dy = f.location.y - f.start.y
      return abs(dx) >= Self.swipeDistance && abs(dx) > 2 * abs(dy) ? dx : nil
    }
    guard let dxA = sideways(a), let dxB = sideways(b), (dxA > 0) == (dxB > 0) else { return nil }
    for (key, finger) in notes {
      if case .note(let id) = finger.role { model.touchEnded(id: id) }
      fingers[key]?.role = .spent
    }
    return .switchInstrument(step: dxA > 0 ? 1 : -1)
  }

  private func inThumbStrip(_ p: CGPoint, _ layout: Layout) -> Bool {
    layout.thumbOnLeft ? p.x < Self.thumbWidth : p.x > layout.size.width - Self.thumbWidth
  }

  private func inControlsEdge(_ p: CGPoint, _ layout: Layout) -> Bool {
    switch layout.controlsSide {
    case .left: p.x < Self.controlsDepth
    case .right: p.x > layout.size.width - Self.controlsDepth
    case .top: p.y < Self.controlsDepth
    }
  }

  /// A point in the gesture's coordinates in the shader's units: from the
  /// center, y up, in half the shorter side.
  private func shaderPoint(_ location: CGPoint, _ layout: Layout) -> SIMD2<Float> {
    let size = layout.size
    let half = max(min(size.width, size.height) / 2, 1)
    return SIMD2(
      Float((location.x - size.width / 2) / half),
      Float((size.height / 2 - location.y) / half))
  }
}
