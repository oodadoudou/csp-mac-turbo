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

    /// ⌥⌘B, which CSP leaves free, shows the grey view until another one is chosen. The plug-in has the same.
    static let grey = Shortcut(stored: ["code": 11, "flags": NSEvent.ModifierFlags([.option, .command]).rawValue, "key": "B"])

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

    func sharesKeys(with other: Shortcut?) -> Bool { code == other?.code && flags == other?.flags }

    var stored: [String: Any] { ["code": code, "flags": flags, "key": key] }

    private static let functionKeys: [Int: String] = [
        122: "F1", 120: "F2", 99: "F3", 118: "F4", 96: "F5", 97: "F6", 98: "F7", 100: "F8", 101: "F9", 109: "F10", 103: "F11", 111: "F12",
    ]
}

/// Parts that can be switched on their own; the raw value is the key the plug-in reads.
enum Feature: String, CaseIterable, Identifiable {
    case liquify, preview, spacing, picker, grey

    var id: String { rawValue }
    var isOnByDefault: Bool { self == .liquify || self == .preview }
    /// CSP always starts in colour and without the picker.
    var endsWithCSP: Bool { self == .picker || self == .grey }
    var name: String {
        switch self {
        case .liquify: say("液化", "Liquify")
        case .preview: say("调色预览", "Live colour")
        case .spacing: say("慢笔加速", "Slow brush")
        case .picker: say("取色器", "Picker")
        case .grey: say("灰度", "Grey")
        }
    }
}

extension Feature {
    var symbol: String {
        switch self {
        case .liquify: "hurricane"
        case .preview: "slider.horizontal.3"
        case .spacing: "circle.dotted"
        case .picker: "eyedropper.halffull"
        case .grey: "circle.lefthalf.filled"
        }
    }

    var purpose: String {
        switch self {
        case .liquify: say("液化工具更快，效果不变", "Faster Liquify, same result")
        case .preview: say("调色相、曲线时，画面实时变化", "See hue and curve changes as you drag")
        case .spacing: say("让特别慢的笔刷更快，比如粗糙墨笔\n数字越大越快，笔触会略有变化", "Speeds up very slow brushes, such as rough ink\nHigher is faster, but strokes change a little")
        case .picker: say("换颜色，不改明暗", "Change the colour, keep the light")
        case .grey: say("画布变黑白灰，看素描关系\n只改显示，不动画", "See the canvas in grey to check values\nThe picture itself stays the same")
        }
    }
}

/// Shared with the plug-in; both sides post `changed` after writing.
struct Settings {
    private static let changed = "local.csp-mac-turbo.changed"
    private let store = UserDefaults(suiteName: "local.csp-mac-turbo")!

    var isEnabled: Bool { store.object(forKey: "enabled") as? Bool ?? true }
    var shortcut: Shortcut? { Shortcut(stored: store.dictionary(forKey: "shortcut")) }
    /// An empty entry means the person wants none.
    var greyShortcut: Shortcut? { store.object(forKey: "greyShortcut") == nil ? .grey : Shortcut(stored: store.dictionary(forKey: "greyShortcut")) }
    static let spacingSteps = 1...10  // in the plug-in, percent of the brush size
    var spacingStep: Int { min(max(store.object(forKey: "spacingStep") as? Int ?? 3, Settings.spacingSteps.lowerBound), Settings.spacingSteps.upperBound) }
    var pickedCSP: URL? { store.string(forKey: "csp").map { URL(fileURLWithPath: $0) } }
    var language: Language? { store.string(forKey: "language").flatMap(Language.init) }
    /// Process and build that reported in last.
    var active: (pid: Int32, build: String)? {
        guard let info = store.dictionary(forKey: "active"), let pid = info["pid"] as? Int, let build = info["build"] as? String else { return nil }
        return (Int32(pid), build)
    }

    func isOn(_ feature: Feature) -> Bool { store.object(forKey: feature.rawValue) as? Bool ?? feature.isOnByDefault }

    func set(enabled: Bool) { write(enabled, "enabled") }
    func set(_ feature: Feature, on: Bool) { write(on, feature.rawValue) }
    func set(spacingStep: Int) { write(spacingStep, "spacingStep") }
    func set(pickedCSP: URL) { write(pickedCSP.path, "csp") }
    func set(language: Language) { write(language.rawValue, "language") }
    func set(shortcut: Shortcut?) { write(shortcut?.stored, "shortcut") }
    func set(greyShortcut: Shortcut?) { write(greyShortcut?.stored ?? [String: Any](), "greyShortcut") }

    func observe(_ change: @escaping () -> Void) {
        var token: Int32 = 0
        notify_register_dispatch(Settings.changed, &token, .main) { _ in change() }
    }

    private func write(_ value: Any?, _ key: String) {
        if let value { store.set(value, forKey: key) } else { store.removeObject(forKey: key) }
        notify_post(Settings.changed)
    }
}
