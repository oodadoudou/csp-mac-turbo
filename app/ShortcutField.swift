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
            Text(isRecording ? say("按键…", "Press keys…") : shortcut?.text ?? say("无", "None"))
                .foregroundStyle(shortcut == nil && !isRecording ? Theme.dim : Theme.text)
                .frame(minWidth: 76)
                .padding(.horizontal, 10)
                .frame(height: 24)
                .box(isRecording ? Theme.selected : Theme.control, edge: isRecording ? Theme.selectedEdge : Theme.edge)
                .contentShape(Rectangle())
        }
        .buttonStyle(.plain)
        .accessibilityLabel(say("快捷键", "Shortcut"))
        .accessibilityValue(shortcut?.text ?? say("无", "None"))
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
