import SwiftUI

/// Click, then press the keys. Esc leaves it as it was, Delete clears it.
struct ShortcutField: View {
    let shortcut: Shortcut?
    let change: (Shortcut?) -> Void
    @State private var monitor: Any?

    private enum Key { static let escape: UInt16 = 53, delete: UInt16 = 51 }
    private var isRecording: Bool { monitor != nil }

    var body: some View {
        Button(action: { isRecording ? stop() : record() }) {
            Text(isRecording ? "按键…" : shortcut?.text ?? "无")
                .font(.system(size: 13, weight: .medium))
                .foregroundStyle(isRecording || shortcut == nil ? Theme.dim : Theme.text)
                .frame(minWidth: 84)
                .padding(.horizontal, 10)
                .frame(height: 30)
                .background(Theme.field, in: RoundedRectangle(cornerRadius: Theme.fieldRadius))
                .overlay(RoundedRectangle(cornerRadius: Theme.fieldRadius).strokeBorder(isRecording ? Theme.accent : Theme.line))
                .contentShape(Rectangle())
        }
        .buttonStyle(.plain)
        .accessibilityLabel("快捷键")
        .accessibilityValue(shortcut?.text ?? "无")
        .onDisappear(perform: stop)
        .onReceive(NotificationCenter.default.publisher(for: NSApplication.didResignActiveNotification)) { _ in stop() }
    }

    private func record() {
        monitor = NSEvent.addLocalMonitorForEvents(matching: .keyDown) { event in
            handle(event)
            return nil
        }
    }

    private func handle(_ event: NSEvent) {
        let isPlain = event.modifierFlags.isDisjoint(with: [.command, .option, .control])
        if isPlain, event.keyCode == Key.escape { return stop() }
        if isPlain, event.keyCode == Key.delete {
            change(nil)
            return stop()
        }
        guard let pressed = Shortcut(event: event) else { return NSSound.beep() }
        change(pressed)
        stop()
    }

    private func stop() {
        monitor.map(NSEvent.removeMonitor)
        monitor = nil
    }
}
