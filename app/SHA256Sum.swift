import CryptoKit
import Foundation

enum SHA256Sum {
    static func of(_ file: URL) throws -> String {
        SHA256.hash(data: try Data(contentsOf: file, options: .alwaysMapped)).map { String(format: "%02x", $0) }.joined()
    }
}
