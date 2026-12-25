// Finding CSP: what people may pick, and where it is looked for.
import Foundation

@main struct HostTest {
    static func main() throws {
        let files = FileManager.default
        let root = files.temporaryDirectory.appendingPathComponent(UUID().uuidString).resolvingSymlinksInPath()
        defer { try? files.removeItem(at: root) }
        func app(_ path: String, _ id: String) throws -> URL {
            let url = root.appendingPathComponent(path)
            try files.createDirectory(at: url.appendingPathComponent("Contents"), withIntermediateDirectories: true)
            try PropertyListSerialization.data(fromPropertyList: ["CFBundleIdentifier": id], format: .xml, options: 0).write(to: url.appendingPathComponent("Contents/Info.plist"))
            return url
        }
        let csp = try app("Apps/My CSP/App/Renamed.app", Host.bundleID)
        let launcher = try app("Apps/My CSP/CLIP STUDIO.app", "jp.co.celsys.CLIPSTUDIO")
        let other = try app("Elsewhere/Other.app", "local.other")
        _ = try app("Deep/1/2/3/4/CSP.app", Host.bundleID)

        var failed = false
        func check(_ what: String, _ choice: URL, _ wanted: URL?) {
            let ok = Host.near(choice)?.resolvingSymlinksInPath().path == wanted?.path
            print(ok ? "PASS " : "FAIL ", what)
            failed = failed || !ok
        }
        check("CSP itself, even renamed", csp, csp)
        check("the launcher next to it", launcher, csp)
        check("the folder that holds both", csp.deletingLastPathComponent().deletingLastPathComponent(), csp)
        check("the folder above", root.appendingPathComponent("Apps"), csp)
        check("another app", other, nil)
        check("a folder without CSP", root.appendingPathComponent("Elsewhere"), nil)
        check("something that is gone", other.appendingPathComponent("gone.app"), nil)
        check("too deep to search", root.appendingPathComponent("Deep"), nil)

        // Each version of CSP gets the plug-in made for it.
        func plugin(_ path: String, _ build: String, _ version: String, _ csp: UUID) throws {
            let url = root.appendingPathComponent(path).appendingPathComponent(Plugin.bundleName).appendingPathComponent("Contents")
            try files.createDirectory(at: url, withIntermediateDirectories: true)
            let info = ["CFBundleVersion": build, "CSPVersion": version, "CSPBuild": csp.uuidString]
            try PropertyListSerialization.data(fromPropertyList: info, format: .xml, options: 0).write(to: url.appendingPathComponent("Info.plist"))
        }
        func release(_ name: String, _ build: UUID) throws -> URL {
            let url = try app("Versions/\(name)/App/CSP.app", Host.bundleID), code = url.appendingPathComponent("Contents/MacOS")
            try files.createDirectory(at: code, withIntermediateDirectories: true)
            let info: [String: String] = ["CFBundleIdentifier": Host.bundleID, "CFBundleExecutable": "CSP", "CFBundleShortVersionString": name]
            try PropertyListSerialization.data(fromPropertyList: info, format: .xml, options: 0).write(to: url.appendingPathComponent("Contents/Info.plist"))
            try (Data(repeating: 7, count: 99) + withUnsafeBytes(of: build.uuid) { Data($0) }).write(to: code.appendingPathComponent("CSP"))
            return url
        }
        func check(_ what: String, _ ok: Bool) {
            print(ok ? "PASS " : "FAIL ", what)
            failed = failed || !ok
        }
        let old = UUID(), new = UUID()
        try plugin("Plugins/5.0.10", "2", "5.0.10", new)
        try plugin("Plugins/5.0.9", "2", "5.0.9", old)
        let plugins = Plugin.all(in: root.appendingPathComponent("Plugins"))
        check("versions are listed in order", plugins.compactMap(\.cspVersion) == ["5.0.9", "5.0.10"])
        let first = try release("5.0.9", old), second = try release("5.0.10", new), unknown = try release("6.0.0", UUID())
        check("each CSP gets its own plug-in", Host(url: first, plugins: plugins)?.plugin?.cspBuild == old && Host(url: second, plugins: plugins)?.plugin?.cspBuild == new)
        check("an unknown CSP gets none", Host(url: unknown, plugins: plugins)?.isSupported == false)
        try plugin("Versions/5.0.9/App/PlugIn/PAINT", "2", "5.0.9", old)
        try plugin("Versions/5.0.10/App/PlugIn/PAINT", "2", "5.0.9", old)
        check("the right plug-in is left alone", Host(url: first, plugins: plugins).map { !$0.isOutdated && !$0.needsUpdate } == true)
        check("after CSP was updated the plug-in follows", Host(url: second, plugins: plugins).map { $0.isOutdated && $0.needsUpdate } == true)
        try plugin("Versions/5.0.9/App/PlugIn/PAINT", "3", "5.0.9", old)
        check("a newer plug-in is not replaced by itself", Host(url: first, plugins: plugins).map { !$0.isOutdated && $0.needsUpdate } == true)
        exit(failed ? 1 : 0)
    }
}
