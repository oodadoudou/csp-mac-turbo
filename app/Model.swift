import AppKit

enum Status: Equatable {
    case active, paused, restartNeeded, cspClosed, notInstalled, unsupported, cspMissing

    var text: String {
        switch self {
        case .active: say("加速中", "On")
        case .paused: say("已暂停", "Paused")
        case .restartNeeded: say("重启 CSP 后生效", "Restart CSP to apply")
        case .cspClosed: say("CSP 未打开", "CSP is not open")
        case .notInstalled: say("未安装", "Not installed")
        case .unsupported: say("不支持这个版本的 CSP", "This CSP version is not supported")
        case .cspMissing: say("没有找到 CSP", "CSP not found")
        }
    }
}

@MainActor
final class Model: ObservableObject {
    @Published private(set) var hosts: [Host] = []
    @Published private(set) var isEnabled = true
    @Published private(set) var features: Set<Feature> = []
    @Published private(set) var shortcut: Shortcut?
    @Published private(set) var status = Status.cspClosed
    @Published private(set) var failure: String?
    @Published private(set) var language = Language.current

    private let settings = Settings()
    private let plugin = Plugin.embedded

    init() {
        settings.observe { [weak self] in MainActor.assumeIsolated { self?.readSettings() } }
        for name in [NSWorkspace.didLaunchApplicationNotification, NSWorkspace.didTerminateApplicationNotification] {
            NSWorkspace.shared.notificationCenter.addObserver(forName: name, object: nil, queue: .main) { [weak self] _ in
                MainActor.assumeIsolated { self?.readSettings() }
            }
        }
        NotificationCenter.default.addObserver(forName: NSApplication.didBecomeActiveNotification, object: nil, queue: .main) { [weak self] _ in
            MainActor.assumeIsolated { self?.refresh() }
        }
        refresh()
    }

    func refresh() {
        hosts = Host.all(supportedBuild: plugin?.cspBuild)
        readSettings()
    }

    func set(enabled: Bool) {
        settings.set(enabled: enabled)
        readSettings()
    }

    func set(_ feature: Feature, on: Bool) {
        settings.set(feature, on: on)
        readSettings()
    }

    func set(shortcut: Shortcut?) {
        settings.set(shortcut: shortcut)
        readSettings()
    }

    func set(language: Language) {
        settings.set(language: language)
        readSettings()
    }

    func needsUpdate(_ host: Host) -> Bool { host.isInstalled && host.installedBuild != plugin?.build }

    func install(_ host: Host) {
        attempt(say("安装失败", "Could not install")) {
            guard let plugin else { throw CocoaError(.fileNoSuchFile) }
            try host.install(plugin)
        }
    }

    func uninstall(_ host: Host) { attempt(say("卸载失败", "Could not uninstall")) { try host.uninstall() } }

    /// Starts CSP, or brings it to the front when it is already running.
    func open(_ host: Host) {
        NSWorkspace.shared.openApplication(at: host.url, configuration: .init()) { [weak self] _, error in
            guard let error else { return }
            Task { @MainActor in self?.failure = say("打不开 CSP：", "Could not open CSP: ") + error.localizedDescription }
        }
    }

    func exportLog() {
        let panel = NSSavePanel()
        panel.nameFieldStringValue = "CSP Mac Turbo.log"
        guard panel.runModal() == .OK, let url = panel.url else { return }
        attempt(say("导出失败", "Could not export")) { try Report.text(hosts: hosts, plugin: plugin, status: status).write(to: url, atomically: true, encoding: .utf8) }
    }

    private func attempt(_ title: String, _ action: () throws -> Void) {
        do {
            try action()
            failure = nil
        } catch {
            failure = "\(title)：\(error.localizedDescription)"
        }
        refresh()
    }

    private func readSettings() {
        isEnabled = settings.isEnabled
        features = Set(Feature.allCases.filter(settings.isOn))
        shortcut = settings.shortcut
        language = Language.current
        status = currentStatus()
    }

    private func currentStatus() -> Status {
        guard !hosts.isEmpty else { return .cspMissing }
        let running = NSRunningApplication.runningApplications(withBundleIdentifier: Host.bundleID).first
        let host = hosts.first { $0.url.standardizedFileURL == running?.bundleURL?.standardizedFileURL } ?? hosts.first { $0.isInstalled } ?? hosts[0]
        guard host.isSupported else { return .unsupported }
        guard host.isInstalled else { return .notInstalled }
        guard isEnabled else { return .paused }
        guard let running else { return .cspClosed }
        guard let active = settings.active, active.pid == running.processIdentifier, active.build == host.installedBuild else { return .restartNeeded }
        return .active
    }
}
