import AppKit

/// The plug-in inside this app and the copies of it inside CSP.
struct Plugin {
    static let bundleName = "CSPMacTurbo.bundle"

    let url: URL
    let build: String
    let cspBuild: UUID?  // absent before 0.2
    let cspVersion: String?

    static let embedded: Plugin? = Bundle.main.url(forResource: "CSPMacTurbo", withExtension: "bundle").flatMap(Plugin.init)

    init?(url: URL) {
        guard let info = NSDictionary(contentsOf: url.appendingPathComponent("Contents/Info.plist")),
              let build = info["CFBundleVersion"] as? String else { return nil }
        self.url = url
        self.build = build
        cspBuild = (info["CSPBuild"] as? String).flatMap(UUID.init(uuidString:))
        cspVersion = info["CSPVersion"] as? String
    }
}

/// One installation of CLIP STUDIO PAINT.
struct Host: Identifiable, Equatable {
    static let bundleID = "jp.co.celsys.CLIPSTUDIOPAINT"

    let url: URL
    let version: String
    let isSupported: Bool
    let installedBuild: String?

    var id: String { url.path }
    var isInstalled: Bool { installedBuild != nil }
    private var folder: URL { url.deletingLastPathComponent().appendingPathComponent("PlugIn/PAINT") }
    private var pluginURL: URL { folder.appendingPathComponent(Plugin.bundleName) }

    init?(url: URL, supportedBuild: UUID?) {
        guard let bundle = Bundle(url: url), let executable = bundle.executableURL else { return nil }
        self.url = url
        version = bundle.infoDictionary?["CFBundleShortVersionString"] as? String ?? ""
        isSupported = supportedBuild.map { Host.contains($0, in: executable) } ?? false
        let plugin = url.deletingLastPathComponent().appendingPathComponent("PlugIn/PAINT").appendingPathComponent(Plugin.bundleName)
        installedBuild = Plugin(url: plugin)?.build
    }

    /// CSP as macOS knows it, else as found in the Applications folders, and the one picked by hand.
    static func all(supportedBuild: UUID?, picked: URL?) -> [Host] {
        let known = NSWorkspace.shared.urlsForApplications(withBundleIdentifier: bundleID) + [picked].compactMap { $0 }.filter(isCSP)
        let folders = FileManager.default.urls(for: .applicationDirectory, in: [.localDomainMask, .userDomainMask])
        let found = known.isEmpty ? folders.flatMap { search($0) } : known
        return Set(found.map { $0.resolvingSymlinksInPath().standardizedFileURL })
            .filter { !$0.path.contains("/.Trash/") }
            .compactMap { Host(url: $0, supportedBuild: supportedBuild) }
            .sorted { $0.id < $1.id }
    }

    /// People may pick CSP itself, the CLIP STUDIO launcher next to it, or the folder that holds both.
    static func near(_ choice: URL) -> URL? {
        if isCSP(choice) { return choice }
        return search(choice.pathExtension == "app" ? choice.deletingLastPathComponent() : choice).first
    }

    private static func isCSP(_ url: URL) -> Bool { Bundle(url: url)?.bundleIdentifier == bundleID }

    private static func search(_ folder: URL, depth: Int = 3) -> [URL] {
        let entries = (try? FileManager.default.contentsOfDirectory(at: folder, includingPropertiesForKeys: [.isDirectoryKey], options: .skipsHiddenFiles)) ?? []
        return entries.flatMap { entry -> [URL] in
            if entry.pathExtension == "app" { return isCSP(entry) ? [entry] : [] }
            let isFolder = (try? entry.resourceValues(forKeys: [.isDirectoryKey]))?.isDirectory == true
            return isFolder && depth > 1 ? search(entry, depth: depth - 1) : []
        }
    }

    /// The new copy is complete before it takes the place of the old one.
    func install(_ plugin: Plugin) throws {
        let files = FileManager.default
        let staged = folder.appendingPathComponent(".\(Plugin.bundleName).\(UUID().uuidString)")
        defer { try? files.removeItem(at: staged) }
        guard let executable = Bundle(url: url)?.executableURL else { throw LocalCode.Failure.cspUnreadable }
        try LocalCode.complete(plugin.url, from: executable, to: staged)
        if files.fileExists(atPath: pluginURL.path) { try files.removeItem(at: pluginURL) }
        try files.moveItem(at: staged, to: pluginURL)
    }

    func uninstall() throws { try FileManager.default.removeItem(at: pluginURL) }

    private static func contains(_ build: UUID, in executable: URL) -> Bool {
        guard let data = try? Data(contentsOf: executable, options: .alwaysMapped) else { return false }
        return data.range(of: withUnsafeBytes(of: build.uuid) { Data($0) }) != nil
    }
}
