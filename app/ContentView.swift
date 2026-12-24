import SwiftUI

struct ContentView: View {
    @ObservedObject var model: Model

    var body: some View {
        VStack(spacing: 0) {
            Palette(title: "加速", symbol: "bolt") { switches }
            if !model.hosts.isEmpty {
                Theme.frame.frame(height: 8)
                Palette(title: "CLIP STUDIO PAINT", symbol: "paintbrush.pointed") { installations }
            }
        }
        .font(.system(size: 13))
        .foregroundStyle(Theme.text)
        .frame(width: 320)
        .overlay(alignment: .top) {
            Text("CSP Mac Turbo").foregroundStyle(Theme.dim).frame(height: titleBar).offset(y: -titleBar).accessibilityHidden(true)
        }
        .background(Theme.frame.ignoresSafeArea())
    }

    private let titleBar: CGFloat = 32
    private var isInstalled: Bool { model.hosts.contains { $0.isInstalled } }

    @ViewBuilder private var switches: some View {
        HStack(spacing: 12) {
            Toggle("加速", isOn: Binding(get: { model.isEnabled }, set: model.set(enabled:)))
                .toggleStyle(LatchStyle(symbol: "power"))
                .help(model.isEnabled ? "暂停" : "继续")
                .accessibilityLabel("加速")
                .disabled(!isInstalled)
            Text(model.status.text).font(.system(size: 14, weight: .medium))
            Spacer(minLength: 0)
        }
        .padding(Theme.margin)
        ForEach(Feature.speed, content: row).disabled(!model.isEnabled || !isInstalled)
        row(.picker).disabled(!isInstalled)
        Divider()
        HStack {
            Text("快捷键")
            Spacer()
            ShortcutField(shortcut: model.shortcut, change: model.set(shortcut:))
        }
        .padding(.horizontal, Theme.margin)
        .frame(height: 40)
    }

    @ViewBuilder private func row(_ feature: Feature) -> some View {
        Divider()
        Toggle(feature.name, isOn: Binding(get: { model.features.contains(feature) }, set: { model.set(feature, on: $0) }))
            .toggleStyle(CheckRow())
    }

    @ViewBuilder private var installations: some View {
        ForEach(model.hosts) { host in
            HostRow(host: host, model: model)
            if host != model.hosts.last { Divider() }
        }
        if let failure = model.failure {
            Divider()
            Text(failure)
                .foregroundStyle(Theme.warning)
                .fixedSize(horizontal: false, vertical: true)
                .frame(maxWidth: .infinity, alignment: .leading)
                .padding(Theme.margin)
        }
    }
}

private struct HostRow: View {
    let host: Host
    @ObservedObject var model: Model

    var body: some View {
        HStack(spacing: 8) {
            Image(nsImage: NSWorkspace.shared.icon(forFile: host.url.path)).resizable().frame(width: 24, height: 24).accessibilityHidden(true)
            Text(host.version).monospacedDigit().lineLimit(1).truncationMode(.middle).help(host.url.path)
            Spacer(minLength: 8)
            actions
        }
        .padding(.horizontal, Theme.margin)
        .frame(height: 44)
    }

    @ViewBuilder private var actions: some View {
        if !host.isInstalled {
            Button("安装") { model.install(host) }.buttonStyle(TextButton()).disabled(!host.isSupported)
        } else {
            if model.needsUpdate(host) {
                Button("更新") { model.install(host) }.buttonStyle(TextButton())
            }
            HStack(spacing: 2) {
                IconButton(symbol: "arrow.up.forward.app", name: "打开 CSP") { model.open(host) }
                if !model.needsUpdate(host) { IconButton(symbol: "arrow.clockwise", name: "重新安装") { model.install(host) } }
                IconButton(symbol: "square.and.arrow.up", name: "导出日志", action: model.exportLog)
                IconButton(symbol: "trash", name: "卸载") { model.uninstall(host) }
            }
        }
    }
}
