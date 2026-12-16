import Foundation

/// What a new note plays. A two-finger swipe moves between them, and the
/// drone underneath and the picture's look cross over.
enum Instrument: Int, CaseIterable, Identifiable {
  case glass = 0
  case bells = 1
  case strings = 2

  var id: Int { rawValue }

  var title: String {
    switch self {
    case .glass: "Glass"
    case .bells: "Bells"
    case .strings: "Strings"
    }
  }

  var core: DHInstrument { DHInstrument(rawValue: rawValue) ?? .glass }

  /// The next instrument along, wrapping round: step 1 is the next, -1 the
  /// one before.
  func moved(by step: Int) -> Instrument {
    let count = Self.allCases.count
    return Self(rawValue: ((rawValue + step) % count + count) % count) ?? .glass
  }

  private static let defaultsKey = "instrument"

  static var stored: Instrument {
    Instrument(rawValue: UserDefaults.standard.integer(forKey: defaultsKey)) ?? .glass
  }

  func store() {
    UserDefaults.standard.set(rawValue, forKey: Self.defaultsKey)
  }
}
