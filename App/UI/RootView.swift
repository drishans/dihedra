import SwiftUI

/// The kaleidoscope plus its controls. Lives inside a NavigationStack so the
/// toolbar can join the system's vertical bar on iPhone Duo, under the status
/// bar, and fall back to a horizontal bar elsewhere.
struct RootView: View {
  @Environment(AppModel.self) private var model
  @Environment(\.scenePhase) private var scenePhase
  /// Set when toolbar items can sit in a vertical bar, nil when bars are horizontal.
  @Environment(\.toolbarVerticalEdge) private var verticalBarEdge
  @Environment(\.accessibilityVoiceOverEnabled) private var voiceOverEnabled
  @Environment(\.layoutDirection) private var layoutDirection
  @State private var showSettings = false
  @State private var chromeVisible = true
  @State private var chromeTask: Task<Void, Never>?
  @State private var size: CGSize = .zero
  @State private var fingers = Fingers()
  /// Set while any finger is down; resets on its own if the system cancels
  /// the gesture, so no note is left held.
  @GestureState private var playing = false
  /// The instrument's name, shown for a moment after a swipe.
  @State private var instrumentShown: Instrument?
  @State private var instrumentTask: Task<Void, Never>?

  var body: some View {
    @Bindable var model = model

    ZStack {
      KaleidoView(core: model.core, camera: model.camera, paused: scenePhase != .active) {
        model.symmetry = $0
      }
        .ignoresSafeArea()

      // Every finger plays, so the surface takes touches straight through
      // VoiceOver too.
      Color.clear
        .contentShape(Rectangle())
        .ignoresSafeArea()
        .gesture(playGesture)
        .onGeometryChange(for: CGSize.self) { $0.size } action: { size = $0 }
        .accessibilityElement()
        .accessibilityLabel("Kaleidoscope")
        .accessibilityValue(model.instrument.title)
        .accessibilityHint(
          "Touch to play a note, low in the middle and higher toward the edge. Hold to sustain, and move to bow. Swipe two fingers sideways to change the instrument. Fold the phone to change the symmetry and the harmony."
        )
        .accessibilityDirectTouch(options: .silentOnTouch)
        .accessibilityAction(named: "Next instrument") { switchInstrument(step: 1) }
        .accessibilityAction(named: "Previous instrument") { switchInstrument(step: -1) }

      if let instrumentShown {
        Text(instrumentShown.title)
          .font(.title2.weight(.semibold))
          .padding(.horizontal, 20)
          .padding(.vertical, 10)
          .background(.ultraThinMaterial, in: Capsule())
          .transition(.opacity)
          .allowsHitTesting(false)
          .accessibilityHidden(true)
      }

      if model.usesVirtualHinge {
        FoldFallbackControl(angle: $model.virtualAngle)
          .frame(maxHeight: .infinity, alignment: .bottom)
          .transition(.opacity)
      }
    }
    .toolbar {
      ToolbarItemGroup(placement: .topBarTrailing) {
        Toggle(isOn: $model.isHeld) {
          Label("Hold", systemImage: "\(model.symmetry).square")
        }
        .accessibilityValue("Symmetry \(model.symmetry)")
        .accessibilityHint("Keeps the picture and the sound as they are while you fold.")

        Toggle(isOn: $model.isMuted) {
          Label("Mute", systemImage: model.isMuted ? "speaker.slash" : "speaker.wave.2")
        }
      }
      // Settings sits at the bottom of a vertical bar, below a system gap.
      // In a horizontal bar it joins the others rather than opening a
      // bottom bar of its own.
      ToolbarItem(placement: verticalBarEdge == nil ? .topBarTrailing : .bottomBar) {
        Button {
          showSettings = true
        } label: {
          Label("Settings", systemImage: "gearshape")
        }
      }
    }
    .toggleStyle(.button)
    .toolbarVisibility(
      chromeVisible ? .visible : .hidden, for: .navigationBar, .bottomBar, .statusBar)
    .animation(.easeInOut(duration: 0.4), value: chromeVisible)
    .animation(.easeInOut(duration: 0.4), value: model.usesVirtualHinge)
    // Hinge data drives the effect; layout is left to the system.
    .onHingeChange { _, context in
      model.hingeChanged(context)
    }
    .onChange(of: scenePhase, initial: true) { _, phase in
      model.scenePhaseChanged(phase)
    }
    .onChange(of: playing) { _, playing in
      if !playing { fingers.endAll(model: model) }
    }
    .animation(.easeInOut(duration: 0.3), value: instrumentShown)
    .onChange(of: model.isHeld) { revealChrome() }
    .onChange(of: model.isMuted) { revealChrome() }
    .onChange(of: voiceOverEnabled) { revealChrome() }
    .sheet(isPresented: $showSettings, onDismiss: revealChrome) {
      SettingsView()
        .environment(model)
    }
    .persistentSystemOverlays(.hidden)
    .task {
      model.start()
      revealChrome()
    }
  }

  /// Follows every finger from the moment it comes down. Fingers sorts out
  /// notes, the thumb's strip, the controls' edge and the swipe between
  /// instruments.
  private var playGesture: some Gesture {
    SpatialEventGesture()
      .updating($playing) { _, playing, _ in playing = true }
      .onChanged { events in play(events) }
      .onEnded { events in
        play(events)
        fingers.endAll(model: model)
      }
  }

  private func play(_ events: SpatialEventCollection) {
    for action in fingers.update(events, layout: fingerLayout, model: model) {
      switch action {
      case .revealControls: revealChrome()
      case .switchInstrument(let step): switchInstrument(step: step)
      }
    }
  }

  /// The controls sit in the vertical bar on one side, or along the top
  /// when the bar is horizontal. The thumb's strip takes the other side.
  private var fingerLayout: Fingers.Layout {
    let barOnLeft: Bool? = verticalBarEdge.map { edge in
      (edge == .leading) == (layoutDirection == .leftToRight)
    }
    let controls: Fingers.Side =
      switch barOnLeft {
      case true?: .left
      case false?: .right
      case nil: .top
      }
    return Fingers.Layout(size: size, thumbOnLeft: barOnLeft != true, controlsSide: controls)
  }

  private func switchInstrument(step: Int) {
    model.instrument = model.instrument.moved(by: step)
    instrumentShown = model.instrument
    AccessibilityNotification.Announcement(model.instrument.title).post()
    instrumentTask?.cancel()
    instrumentTask = Task {
      try? await Task.sleep(for: .seconds(1.2))
      guard !Task.isCancelled else { return }
      instrumentShown = nil
    }
  }

  /// Show the controls for a few seconds, then let the kaleidoscope have the
  /// screen. With VoiceOver on they stay, since there's nothing to see to tap.
  private func revealChrome() {
    chromeVisible = true
    chromeTask?.cancel()
    guard !voiceOverEnabled else { return }
    chromeTask = Task {
      try? await Task.sleep(for: .seconds(3))
      guard !Task.isCancelled, !showSettings else { return }
      chromeVisible = false
    }
  }
}
