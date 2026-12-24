import Foundation

/// The download holds none of CSP's code. The missing pieces are copied from the CSP on this Mac while installing.
enum LocalCode {
    enum Failure: LocalizedError {
        case downloadDamaged, cspUnreadable, notSigned(String)

        var errorDescription: String? {
            switch self {
            case .downloadDamaged: say("安装包不完整，请重新下载", "The download is incomplete. Please download it again.")
            case .cspUnreadable: say("读不到 CSP，请重新安装 CSP 后再试", "CSP cannot be read. Reinstall CSP and try again.")
            case .notSigned(let reason): say("请重启电脑后再试一次", "Restart the Mac and try again.") + "\n\(reason)"
            }
        }
    }

    private struct Piece: Decodable { let to, from, length: Int }

    private static let list = "Contents/Resources/LocalCode.plist"
    private static let binary = "Contents/MacOS/CSPMacTurbo"
    private static let info = "Contents/Info.plist"

    /// Writes new files instead of copying the bundle, so nothing keeps the "downloaded" mark that would stop CSP loading it.
    static func complete(_ bundle: URL, from csp: URL, to target: URL) throws {
        guard let blank = try? Data(contentsOf: bundle.appendingPathComponent(binary)),
              let details = try? Data(contentsOf: bundle.appendingPathComponent(info)),
              let listed = try? Data(contentsOf: bundle.appendingPathComponent(list)),
              let pieces = try? PropertyListDecoder().decode([Piece].self, from: listed), !pieces.isEmpty else { throw Failure.downloadDamaged }
        guard let code = (try? Data(contentsOf: csp, options: .alwaysMapped)).flatMap(appleSilicon) else { throw Failure.cspUnreadable }
        let whole = try pieces.reduce(into: blank) { result, piece in
            guard piece.to >= 0, piece.from >= 0, piece.length > 0, piece.to + piece.length <= result.count else { throw Failure.downloadDamaged }
            guard piece.from + piece.length <= code.count else { throw Failure.cspUnreadable }
            let start = code.startIndex + piece.from
            result.replaceSubrange(piece.to..<piece.to + piece.length, with: code[start..<start + piece.length])
        }
        let executable = target.appendingPathComponent(binary)
        try FileManager.default.createDirectory(at: executable.deletingLastPathComponent(), withIntermediateDirectories: true)
        try whole.write(to: executable)
        try FileManager.default.setAttributes([.posixPermissions: 0o755], ofItemAtPath: executable.path)
        try details.write(to: target.appendingPathComponent(info))
        try sign(target)
    }

    /// The part of a universal program that runs on Apple Silicon.
    private static func appleSilicon(_ file: Data) -> Data? {
        func number(_ at: Int) -> Int? {
            guard at + 4 <= file.count else { return nil }
            return file[(file.startIndex + at)..<(file.startIndex + at + 4)].reduce(0) { $0 << 8 | Int($1) }
        }
        guard number(0) == 0xCAFE_BABE else { return file }
        guard let count = number(4), count < 16 else { return nil }
        for entry in (0..<count).map({ 8 + 20 * $0 }) where number(entry) == 0x0100_000C {
            guard let offset = number(entry + 8), let size = number(entry + 12), offset + size <= file.count else { return nil }
            return file[(file.startIndex + offset)..<(file.startIndex + offset + size)]
        }
        return nil
    }

    /// `codesign` is part of macOS itself; no developer tools are needed.
    private static func sign(_ bundle: URL) throws {
        let tool = Process(), output = Pipe()
        tool.executableURL = URL(fileURLWithPath: "/usr/bin/codesign")
        tool.arguments = ["-s", "-", "--force", bundle.path]
        tool.standardError = output
        try tool.run()
        let message = output.fileHandleForReading.readDataToEndOfFile()
        tool.waitUntilExit()
        guard tool.terminationStatus == 0 else { throw Failure.notSigned(String(decoding: message, as: UTF8.self)) }
    }
}
