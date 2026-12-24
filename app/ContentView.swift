import SwiftUI

struct ContentView: View {
    @ObservedObject var model: Model

    var body: some View {
        VStack(spacing: 12) {
            header
            Card {
                ForEach(Feature.allCases) { feature in
                    HStack {
                        Text(feature.name)
                        Spacer()
                        Toggle(feature.name, isOn: Binding(get: { model.features.contains(feature) }, set: { model.set(feature, on: $0) }))
                            .toggleStyle(.switch)
                            .labelsHidden()
                    }
                }
                .disabled(!model.isEnabled)
                .opacity(model.isEnabled ? 1 : 0.4)
            }
            Card {
                HStack {
                    Text("快捷键")
                    Spacer()
                    ShortcutField(shortcut: model.shortcut, change: model.set(shortcut:))
                }
            }
            if !model.hosts.isEmpty {
                Card { ForEach(model.hosts) { HostRow(host: $0, model: model) } }
            }
            if let failure = model.failure {
                Text(failure).font(.system(size: 12)).foregroundStyle(Theme.warning).frame(maxWidth: .infinity, alignment: .leading)
            }
        }
        .font(.system(size: 14))
        .foregroundStyle(Theme.text)
        .padding(.horizontal, 20)
        .padding(.bottom, 20)
        .frame(width: 440)
        .background(Theme.window)
        .tint(Theme.accent)
    }

    private var header: some View {
        HStack(spacing: 14) {
            Image(nsImage: NSApp.applicationIconImage).resizable().frame(width: 48, height: 48).accessibilityHidden(true)
            VStack(alignment: .leading, spacing: 4) {
                Text("CSP Mac Turbo").font(.system(size: 17, weight: .semibold))
                HStack(spacing: 6) {
                    Circle().fill(model.status == .active ? Theme.accent : Theme.dim.opacity(0.5)).frame(width: 7, height: 7)
                    Text(model.status.text).font(.system(size: 13)).foregroundStyle(Theme.dim)
                }
            }
            Spacer()
            Toggle("加速", isOn: Binding(get: { model.isEnabled }, set: model.set(enabled:)))
                .toggleStyle(.switch)
                .controlSize(.large)
                .labelsHidden()
                .help("加速")
                .disabled(!model.hosts.contains { $0.isInstalled })
        }
        .padding(.vertical, 8)
    }
}

private struct HostRow: View {
    let host: Host
    @ObservedObject var model: Model

    var body: some View {
        HStack(spacing: 10) {
            Image(nsImage: NSWorkspace.shared.icon(forFile: host.url.path)).resizable().frame(width: 28, height: 28).accessibilityHidden(true)
            Text("CLIP STUDIO PAINT \(host.version)").lineLimit(1).truncationMode(.middle).help(host.url.path)
            Spacer(minLength: 8)
            actions
        }
        .frame(minHeight: 32)
    }

    @ViewBuilder private var actions: some View {
        if !host.isInstalled {
            Button("安装") { model.install(host) }.buttonStyle(TextButton()).disabled(!host.isSupported).opacity(host.isSupported ? 1 : 0.4)
        } else {
            if model.needsUpdate(host) {
                Button("更新") { model.install(host) }.buttonStyle(TextButton())
            }
            HStack(spacing: 4) {
                if !model.needsUpdate(host) { IconButton(symbol: "arrow.clockwise", name: "重新安装") { model.install(host) } }
                IconButton(symbol: "square.and.arrow.up", name: "导出日志", action: model.exportLog)
                IconButton(symbol: "trash", name: "卸载") { model.uninstall(host) }
            }
        }
    }
}
