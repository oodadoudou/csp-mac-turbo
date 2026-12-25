import SwiftUI

struct ContentView: View {
    @ObservedObject var model: Model
    @Environment(\.accessibilityReduceMotion) private var reduceMotion

    var body: some View {
        VStack(spacing: 0) {
            Palette(title: say("加速", "Acceleration"), symbol: "bolt") { switches }
            if !model.hosts.isEmpty {
                Theme.frame.frame(height: 8)
                Palette(title: "CLIP STUDIO PAINT", symbol: "paintbrush.pointed") { installations }
            }
            if let failure = model.failure {
                Divider()
                Text(failure)
                    .foregroundStyle(Theme.warning)
                    .fixedSize(horizontal: false, vertical: true)
                    .frame(maxWidth: .infinity, alignment: .leading)
                    .padding(Theme.margin)
                    .background(Theme.panel)
            }
            if let update = model.update {
                Divider()
                UpdateRow(update: update)
            }
        }
        .font(.system(size: 13))
        .foregroundStyle(Theme.text)
        .frame(width: 320)
        .overlay(alignment: .top) {
            Text("CSP Mac Turbo").foregroundStyle(Theme.dim).frame(height: titleBar).offset(y: -titleBar).accessibilityHidden(true)
        }
        .background(Theme.frame.ignoresSafeArea())
        .id(model.language)
    }

    private let titleBar: CGFloat = 32
    private var isInstalled: Bool { model.hosts.contains { $0.isInstalled } }

    @ViewBuilder private var switches: some View {
        HStack(spacing: 12) {
            Toggle(say("加速", "Acceleration"), isOn: Binding(get: { model.isEnabled }, set: model.set(enabled:)))
                .toggleStyle(LatchStyle(symbol: "power"))
                .help(model.isEnabled ? say("暂停加速", "Pause") : say("继续加速", "Resume"))
                .accessibilityLabel(say("加速", "Acceleration"))
                .disabled(!isInstalled)
            Text(model.status.text).font(.system(size: 14, weight: .medium)).fixedSize()
            Spacer(minLength: 0)
            if let step = model.status.next {
                Button(step.name) { model.take(step) }.buttonStyle(TextButton(isActive: true)).fixedSize().help(step.purpose)
            }
        }
        .padding(Theme.margin)
        HStack(spacing: 6) { ForEach(Feature.allCases.filter { $0 != .grey || model.hasGrey }, content: tile) }
            .padding(.horizontal, Theme.margin)
            .padding(.bottom, Theme.margin)
        spacingRow
        Divider()
        HStack(alignment: .bottom, spacing: 10) {
            VStack(alignment: .leading, spacing: 10) {
                if model.hasGrey {
                    shortcutRow(say("灰度快捷键", "Grey key"), model.greyShortcut, model.set(greyShortcut:))
                        .help(say("在 CSP 里按一下，画布变灰或变回彩色", "Press it in CSP for grey, again for colour"))
                }
                shortcutRow(say("暂停快捷键", "Pause key"), model.shortcut, model.set(shortcut:))
                    .help(say("在 CSP 里按一下，暂停或继续", "Press it in CSP to pause or resume"))
            }
            Spacer(minLength: 0)
            Button(action: { model.set(language: model.language.other) }) {
                HStack(spacing: 6) {
                    Image(systemName: "globe").font(.system(size: 12))
                    Text(model.language.name)
                }
                .fixedSize()
            }
            .buttonStyle(TextButton())
            .help(say("切换到英文", "Switch to Chinese"))
            .accessibilityLabel(say("语言", "Language"))
            .accessibilityValue(model.language.name)
        }
        .padding(.horizontal, Theme.margin)
        .padding(.vertical, 10)
    }

    private func shortcutRow(_ name: String, _ shortcut: Shortcut?, _ change: @escaping (Shortcut?) -> Void) -> some View {
        HStack(spacing: 10) {
            Text(name).frame(width: 66, alignment: .leading)
            ShortcutField(name: name, shortcut: shortcut, change: change)
        }
    }

    /// Folds out of the tiles, so the rest of the panel slides instead of jumping.
    private var spacingRow: some View {
        let isShown = model.features.contains(.spacing)
        return VStack(spacing: 0) {
            Divider()
            HStack(spacing: 12) {
                Text(Feature.spacing.name)
                StepSlider(name: Feature.spacing.name, value: model.spacingStep, range: Settings.spacingSteps, change: model.set(spacingStep:))
            }
            .padding(.horizontal, Theme.margin)
            .frame(height: 40)
            .contentShape(Rectangle())
            .help(Feature.spacing.purpose)
        }
        .opacity(isAvailable(.spacing) ? 1 : 0.4)
        .disabled(!isShown || !isAvailable(.spacing))
        .frame(height: isShown ? 41 : 0, alignment: .top)
        .clipped()
        .allowsHitTesting(isShown)
        .accessibilityHidden(!isShown)
        .animation(reduceMotion ? nil : .spring(response: 0.28, dampingFraction: 1), value: isShown)
    }

    private func isAvailable(_ feature: Feature) -> Bool {
        switch feature {
        case .liquify, .preview, .spacing: isInstalled && model.isEnabled
        case .picker: isInstalled
        case .grey: isInstalled && model.isCSPOpen  // CSP always starts in colour
        }
    }

    private func tile(_ feature: Feature) -> some View {
        Toggle(feature.name, isOn: Binding(get: { model.features.contains(feature) }, set: { model.set(feature, on: $0) }))
            .toggleStyle(TileStyle(symbol: feature.symbol))
            .help(feature.purpose)
            .disabled(!isAvailable(feature))
    }

    @ViewBuilder private var installations: some View {
        ForEach(model.hosts) { host in
            HostRow(host: host, model: model)
            if host != model.hosts.last { Divider() }
        }
    }
}

private struct UpdateRow: View {
    let update: Update

    var body: some View {
        HStack(spacing: 8) {
            switch update {
            case .installing(let release):
                Text(say("正在更新到 \(release.version)", "Updating to \(release.version)"))
                Spacer(minLength: 8)
                ProgressView().controlSize(.small)
            case .manual(let release):
                Text(say("新版 \(release.version) 没装上", "\(release.version) was not installed")).lineLimit(1)
                Spacer(minLength: 8)
                Button(say("下载", "Download")) { NSWorkspace.shared.open(release.installer) }.buttonStyle(TextButton())
            }
        }
        .padding(.horizontal, Theme.margin)
        .frame(height: 44)
        .background(Theme.panel)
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
            if model.hosts.count > 1 { Button(say("安装", "Install")) { model.install(host) }.buttonStyle(TextButton()).disabled(!host.isSupported) }
        } else {
            if host.needsUpdate {
                Button(say("更新", "Update")) { model.install(host) }.buttonStyle(TextButton())
            }
            HStack(spacing: 2) {
                IconButton(symbol: "arrow.up.forward.app", name: say("打开 CSP", "Open CSP")) { model.open(host) }
                if !host.needsUpdate { IconButton(symbol: "arrow.clockwise", name: say("重新安装", "Reinstall")) { model.install(host) } }
                IconButton(symbol: "square.and.arrow.up", name: say("导出日志", "Export log"), action: model.exportLog)
                IconButton(symbol: "trash", name: say("卸载", "Uninstall")) { model.uninstall(host) }
            }
        }
    }
}
