import AppKit
import UniformTypeIdentifiers

/// Every state says where things stand; `next` is the one thing to press.
enum Status: Equatable {
    case active, paused, restartNeeded, restarting, cspClosed, notInstalled, cspMissing
    case unsupported(needed: String)

    enum Step { case pick, install, open, restart }

    var text: String {
        switch self {
        case .active: say("加速中", "On")
        case .paused: say("已暂停", "Paused")
        case .restartNeeded: say("重启 CSP 后生效", "Restart CSP to apply")
        case .restarting: say("正在重启 CSP", "Restarting CSP")
        case .cspClosed: say("打开 CSP 即可加速", "Open CSP to start")
        case .notInstalled: say("未安装", "Not installed")
        case .unsupported(let needed): say("只支持 CSP \(needed)", "Needs CSP \(needed)")
        case .cspMissing: say("没找到 CSP", "CSP not found")
        }
    }

    var next: Step? {
        switch self {
        case .cspMissing: .pick
        case .notInstalled: .install
        case .cspClosed: .open
        case .restartNeeded: .restart
        case .active, .paused, .restarting, .unsupported: nil
        }
    }
}

extension Status.Step {
    var name: String {
        switch self {
        case .pick: say("选择 CSP", "Choose CSP")
        case .install: say("安装", "Install")
        case .open: say("打开", "Open")
        case .restart: say("重启 CSP", "Restart")
        }
    }

    var purpose: String {
        switch self {
        case .pick: say("手动选择 CSP 的位置", "Show where CSP is")
        case .install: say("把加速装进 CSP", "Add the acceleration to CSP")
        case .open: say("打开 CSP", "Open CSP")
        case .restart: say("没保存的画，CSP 会先问你", "CSP asks about unsaved pictures first")
        }
    }
}

/// Shown only while there is something to say about a newer release.
enum Update: Equatable {
    case installing(Updater.Release)
    case manual(Updater.Release)  // could not be put in place by itself
}

@MainActor
final class Model: ObservableObject {
    @Published private(set) var hosts: [Host] = []
    @Published private(set) var isEnabled = true
    @Published private(set) var features: Set<Feature> = []
    @Published private(set) var shortcut: Shortcut?
    @Published private(set) var greyShortcut: Shortcut?
    @Published private(set) var isCSPOpen = false
    @Published private(set) var spacingStep = 3
    @Published private(set) var status = Status.cspClosed
    @Published private(set) var failure: String?
    @Published private(set) var update: Update?
    @Published private(set) var language = Language.current

    private static let quitPatience = 120  // seconds, time to save pictures
    private var isRestarting = false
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
        updateInstalledPlugins()
        Task { await updateApp() }
    }

    func refresh() {
        hosts = Host.all(supportedBuild: plugin?.cspBuild, picked: settings.pickedCSP)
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

    /// The same keys cannot do both.
    func set(shortcut: Shortcut?) {
        if let shortcut, shortcut.sharesKeys(with: greyShortcut) { settings.set(greyShortcut: nil) }
        settings.set(shortcut: shortcut)
        readSettings()
    }

    func set(greyShortcut: Shortcut?) {
        if let greyShortcut, greyShortcut.sharesKeys(with: shortcut) { settings.set(shortcut: nil) }
        settings.set(greyShortcut: greyShortcut)
        readSettings()
    }

    func set(spacingStep: Int) {
        guard spacingStep != self.spacingStep else { return }
        settings.set(spacingStep: spacingStep)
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

    /// After the app was updated, the copies inside CSP follow. An older app never replaces a newer plug-in.
    private func updateInstalledPlugins() {
        guard let plugin else { return }
        for host in hosts where host.isSupported && (host.installedBuild.map { $0 < plugin.build } ?? false) { install(host) }
    }

    /// Without a connection or a release there is nothing to tell; the next start looks again.
    private func updateApp() async {
        guard let updater = Updater.main, let release = try? await updater.newer() else { return }
        update = .installing(release)
        do {
            try await updater.install(release)
            restart(updater.app)
        } catch {
            NSLog("update to %@ failed: %@", release.version, "\(error)")
            update = .manual(release)
        }
    }

    private func restart(_ app: URL) {
        let configuration = NSWorkspace.OpenConfiguration()
        configuration.createsNewApplicationInstance = true
        NSWorkspace.shared.openApplication(at: app, configuration: configuration) { _, _ in
            Task { @MainActor in NSApp.terminate(nil) }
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
            let isLocked = [CocoaError.fileWriteNoPermission.rawValue, CocoaError.fileReadNoPermission.rawValue].contains((error as? CocoaError)?.code.rawValue)
            let reason = isLocked ? say("请换成管理员账户再试", "please use an administrator account") : error.localizedDescription
            failure = title + say("：", ": ") + reason
        }
        refresh()
    }

    private func readSettings() {
        isEnabled = settings.isEnabled
        features = Set(Feature.allCases.filter(settings.isOn))
        shortcut = settings.shortcut
        greyShortcut = settings.greyShortcut
        isCSPOpen = running != nil
        spacingStep = settings.spacingStep
        language = Language.current
        status = currentStatus()
    }

    private var running: NSRunningApplication? { NSRunningApplication.runningApplications(withBundleIdentifier: Host.bundleID).first }

    /// The copy of CSP that is open, else the one with the plug-in.
    private var current: Host? {
        hosts.first { $0.url.standardizedFileURL == running?.bundleURL?.resolvingSymlinksInPath().standardizedFileURL } ?? hosts.first { $0.isInstalled } ?? hosts.first { $0.isSupported } ?? hosts.first
    }

    private func currentStatus() -> Status {
        guard let host = current else { return .cspMissing }
        guard host.isSupported else { return .unsupported(needed: plugin?.cspVersion ?? "") }
        guard host.isInstalled else { return .notInstalled }
        guard !isRestarting else { return .restarting }
        guard isEnabled else { return .paused }
        guard let running else { return .cspClosed }
        guard let active = settings.active, active.pid == running.processIdentifier, active.build == host.installedBuild else { return .restartNeeded }
        return .active
    }

    func take(_ step: Status.Step) {
        switch step {
        case .pick: pick()
        case .install: current.map(install)
        case .open: current.map(open)
        case .restart: restartCSP()
        }
    }

    private func pick() {
        let panel = NSOpenPanel()
        panel.canChooseDirectories = true
        panel.allowedContentTypes = [.application]
        panel.directoryURL = FileManager.default.urls(for: .applicationDirectory, in: .localDomainMask).first
        panel.prompt = say("选择", "Choose")
        guard panel.runModal() == .OK, let choice = panel.url else { return }
        guard let csp = Host.near(choice) else {
            failure = say("这里没有 CSP，请重新选", "CSP is not there. Please choose again.")
            return
        }
        failure = nil
        settings.set(pickedCSP: csp)
        refresh()
    }

    /// The same as Quit in the Dock, so CSP asks about unsaved pictures. If the quit is called off, nothing else happens.
    private func restartCSP() {
        guard let running, let host = current, !isRestarting else { return }
        isRestarting = true
        readSettings()
        running.activate(options: .activateIgnoringOtherApps)
        running.terminate()
        Task {
            for _ in 0..<Model.quitPatience where !running.isTerminated { try? await Task.sleep(nanoseconds: 1_000_000_000) }
            isRestarting = false
            if running.isTerminated { open(host) }
            readSettings()
        }
    }
}
