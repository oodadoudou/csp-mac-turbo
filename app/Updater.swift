import Foundation
import Security

/// Finds the newest release on GitHub and puts it in the place of this app.
struct Updater: Sendable {
    struct Release: Equatable, Sendable {
        let version: String
        let archive: URL    // for the updater
        let sha256: String?
        let installer: URL  // for people
    }

    enum Failure: Error { case unreachable, folderLocked, damaged, wrongApp }

    let feed: URL
    let app: URL
    let version: String

    static let main: Updater? = {
        guard let info = Bundle.main.infoDictionary, let feed = (info["UpdateFeed"] as? String).flatMap(URL.init(string:)),
              let version = info["CFBundleShortVersionString"] as? String else { return nil }
        return Updater(feed: feed, app: Bundle.main.bundleURL, version: version)
    }()

    /// The latest release if it is newer than this app.
    func newer() async throws -> Release? {
        var request = URLRequest(url: feed, cachePolicy: .reloadIgnoringLocalCacheData, timeoutInterval: 15)
        request.setValue("application/vnd.github+json", forHTTPHeaderField: "Accept")
        let (data, response) = try await URLSession.shared.data(for: request)
        guard (response as? HTTPURLResponse)?.statusCode == 200 else { throw Failure.unreachable }
        let latest = try JSONDecoder().decode(Listing.self, from: data)
        let number = latest.tag_name.hasPrefix("v") ? String(latest.tag_name.dropFirst()) : latest.tag_name
        guard number.compare(version, options: .numeric) == .orderedDescending,
              let archive = latest.assets.first(where: { $0.name.hasSuffix(".zip") }),
              let installer = latest.assets.first(where: { $0.name.hasSuffix(".dmg") }) else { return nil }
        let digest = archive.digest.flatMap { $0.hasPrefix("sha256:") ? String($0.dropFirst(7)) : nil }
        return Release(version: number, archive: archive.browser_download_url, sha256: digest, installer: installer.browser_download_url)
    }

    /// The new app is complete and checked before it takes the place of the old one.
    func install(_ release: Release) async throws {
        let files = FileManager.default
        guard files.isWritableFile(atPath: app.deletingLastPathComponent().path), files.isWritableFile(atPath: app.path) else { throw Failure.folderLocked }
        let work = try files.url(for: .itemReplacementDirectory, in: .userDomainMask, appropriateFor: app, create: true)
        defer { try? files.removeItem(at: work) }
        let archive = work.appendingPathComponent("update.zip")

        let (download, response) = try await URLSession.shared.download(from: release.archive)
        defer { try? files.removeItem(at: download) }
        guard (response as? HTTPURLResponse)?.statusCode == 200 else { throw Failure.unreachable }
        try files.moveItem(at: download, to: archive)
        guard let expected = release.sha256, try SHA256Sum.of(archive) == expected else { throw Failure.damaged }

        let staged = try unpack(archive, to: work.appendingPathComponent("new"))
        try check(staged, is: release.version)
        _ = try files.replaceItemAt(app, withItemAt: staged, options: .usingNewMetadataOnly)
    }

    /// Not a disk image: macOS asks for permission before an app may read one.
    private func unpack(_ archive: URL, to folder: URL) throws -> URL {
        let ditto = Process()
        ditto.executableURL = URL(fileURLWithPath: "/usr/bin/ditto")
        ditto.arguments = ["-x", "-k", archive.path, folder.path]
        ditto.standardError = FileHandle.nullDevice
        try ditto.run()
        ditto.waitUntilExit()
        let found = try? FileManager.default.contentsOfDirectory(at: folder, includingPropertiesForKeys: nil).first { $0.pathExtension == "app" }
        guard ditto.terminationStatus == 0, let found else { throw Failure.damaged }
        return found
    }

    private func check(_ staged: URL, is wanted: String) throws {
        func info(_ url: URL) -> NSDictionary? { NSDictionary(contentsOf: url.appendingPathComponent("Contents/Info.plist")) }
        guard let new = info(staged), new["CFBundleShortVersionString"] as? String == wanted,
              let id = new["CFBundleIdentifier"] as? String, id == info(app)?["CFBundleIdentifier"] as? String else { throw Failure.wrongApp }
        var code: SecStaticCode?
        let rules = SecCSFlags(rawValue: kSecCSCheckAllArchitectures | kSecCSCheckNestedCode | kSecCSStrictValidate)
        guard SecStaticCodeCreateWithPath(staged as CFURL, [], &code) == errSecSuccess, let code,
              SecStaticCodeCheckValidity(code, rules, nil) == errSecSuccess else { throw Failure.damaged }
    }

    /// The fields used from GitHub's answer, under its own names.
    private struct Listing: Decodable {
        struct File: Decodable { let name: String, browser_download_url: URL, digest: String? }
        let tag_name: String, assets: [File]
    }
}
