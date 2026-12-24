import Foundation

/// Everything needed to look into a problem, without names of drawings or of the user.
enum Report {
    static func text(hosts: [Host], plugin: Plugin?, status: Status) -> String {
        let system = [
            "macOS \(ProcessInfo.processInfo.operatingSystemVersionString)",
            "\(chip()), \(ProcessInfo.processInfo.processorCount) cores, \(ProcessInfo.processInfo.physicalMemory >> 30) GB",
            "plug-in \(plugin?.build ?? "missing")",
            "status \(status)",
        ]
        let installations = hosts.map { "CSP \($0.version), supported \($0.isSupported), installed \($0.installedBuild ?? "no")" }
        return (system + installations + ["", log()]).joined(separator: "\n").replacingOccurrences(of: NSHomeDirectory(), with: "~")
    }

    private static func log() -> String {
        let file = URL.applicationSupportDirectory.appendingPathComponent("CSPMacTurbo/turbo.log")
        return (try? String(contentsOf: file, encoding: .utf8)) ?? "no log yet"
    }

    private static func chip() -> String {
        var size = 0
        sysctlbyname("machdep.cpu.brand_string", nil, &size, nil, 0)
        var name = [CChar](repeating: 0, count: max(size, 1))
        sysctlbyname("machdep.cpu.brand_string", &name, &size, nil, 0)
        return String(cString: name)
    }
}
