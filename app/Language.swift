import Foundation

enum Language: String {
    case chinese = "zh", english = "en"

    /// Follows the system until one is chosen in the panel. The plug-in reads the same key.
    static var current: Language {
        Settings().language ?? (Locale.preferredLanguages.first?.hasPrefix("zh") == true ? .chinese : .english)
    }

    var name: String { self == .chinese ? "中文" : "English" }
    var other: Language { self == .chinese ? .english : .chinese }
}

func say(_ chinese: String, _ english: String) -> String { Language.current == .chinese ? chinese : english }
