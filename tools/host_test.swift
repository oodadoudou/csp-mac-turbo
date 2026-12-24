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
        exit(failed ? 1 : 0)
    }
}
