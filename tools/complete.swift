import Foundation

/// Usage: complete <built bundle> <CSP binary> <new bundle>   does what the panel's Install button does, for tests.
@main
enum Complete {
    static func main() throws {
        let paths = CommandLine.arguments.dropFirst().map { URL(fileURLWithPath: $0) }
        guard paths.count == 3 else { return print("usage: complete <built bundle> <CSP binary> <new bundle>") }
        try LocalCode.complete(paths[0], from: paths[1], to: paths[2])
    }
}
