import AppKit
import notify

struct Shortcut: Equatable {
    static let modifiers: NSEvent.ModifierFlags = [.command, .option, .control, .shift]

    let code: Int
    let flags: UInt
    let key: String

    var text: String {
        let used = NSEvent.ModifierFlags(rawValue: flags)
        let symbols: [(NSEvent.ModifierFlags, String)] = [(.control, "⌃"), (.option, "⌥"), (.shift, "⇧"), (.command, "⌘")]
        return symbols.filter { used.contains($0.0) }.map(\.1).joined() + key
    }

    init?(stored: [String: Any]?) {
        guard let code = stored?["code"] as? Int, let flags = stored?["flags"] as? UInt, let key = stored?["key"] as? String else { return nil }
        self.code = code
        self.flags = flags
        self.key = key
    }

    /// Plain letters belong to CSP's own tools, so a shortcut needs ⌘, ⌥ or ⌃, or has to be a function key.
    init?(event: NSEvent) {
        let used = event.modifierFlags.intersection(Shortcut.modifiers)
        let function = Shortcut.functionKeys[Int(event.keyCode)]
        guard function != nil || !used.isDisjoint(with: [.command, .option, .control]) else { return nil }
        guard let key = function ?? event.charactersIgnoringModifiers?.uppercased(), !key.isEmpty,
              key.unicodeScalars.allSatisfy({ $0.value > 32 && !(0xF700...0xF8FF).contains($0.value) }) else { return nil }
        code = Int(event.keyCode)
        flags = used.rawValue
        self.key = key
    }

    var stored: [String: Any] { ["code": code, "flags": flags, "key": key] }

    private static let functionKeys: [Int: String] = [
        122: "F1", 120: "F2", 99: "F3", 118: "F4", 96: "F5", 97: "F6", 98: "F7", 100: "F8", 101: "F9", 109: "F10", 103: "F11", 111: "F12",
    ]
}

/// Parts that can be switched on their own; the raw value is the key the plug-in reads.
enum Feature: String, CaseIterable, Identifiable {
    case liquify, preview, spacing, picker

    static let speed: [Feature] = [.liquify, .preview, .spacing]

    var id: String { rawValue }
    var isOnByDefault: Bool { self == .liquify || self == .preview }
    var name: String {
        switch self {
        case .liquify: say("液化", "Liquify")
        case .preview: say("调色实时预览", "Live colour adjustment")
        case .spacing: say("细腻档（3%）", "3% dab spacing")
        case .picker: say("取色器", "Colour picker")
        }
    }
}

/// Shared with the plug-in; both sides post `changed` after writing.
struct Settings {
    private static let changed = "local.csp-mac-turbo.changed"
    private let store = UserDefaults(suiteName: "local.csp-mac-turbo")!

    var isEnabled: Bool { store.object(forKey: "enabled") as? Bool ?? true }
    var shortcut: Shortcut? { Shortcut(stored: store.dictionary(forKey: "shortcut")) }
    var language: Language? { store.string(forKey: "language").flatMap(Language.init) }
    /// Process and build that reported in last.
    var active: (pid: Int32, build: String)? {
        guard let info = store.dictionary(forKey: "active"), let pid = info["pid"] as? Int, let build = info["build"] as? String else { return nil }
        return (Int32(pid), build)
    }

    func isOn(_ feature: Feature) -> Bool { store.object(forKey: feature.rawValue) as? Bool ?? feature.isOnByDefault }

    func set(enabled: Bool) { write(enabled, "enabled") }
    func set(_ feature: Feature, on: Bool) { write(on, feature.rawValue) }
    func set(language: Language) { write(language.rawValue, "language") }
    func set(shortcut: Shortcut?) { write(shortcut?.stored, "shortcut") }

    func observe(_ change: @escaping () -> Void) {
        var token: Int32 = 0
        notify_register_dispatch(Settings.changed, &token, .main) { _ in change() }
    }

    private func write(_ value: Any?, _ key: String) {
        if let value { store.set(value, forKey: key) } else { store.removeObject(forKey: key) }
        notify_post(Settings.changed)
    }
}
