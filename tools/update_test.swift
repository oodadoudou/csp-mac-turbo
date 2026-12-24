// Runs the updater against a pretend release page: update_test <feed> <app> <version>. Prints what happened.
import Foundation

@main struct UpdateTest {
    static func main() async {
        let arguments = CommandLine.arguments
        let updater = Updater(feed: URL(string: arguments[1])!, app: URL(fileURLWithPath: arguments[2]), version: arguments[3])
        do {
            guard let release = try await updater.newer() else { return print("nothing newer") }
            try await updater.install(release)
            print("installed \(release.version)")
        } catch { print("refused: \(error)") }
    }
}
