import SwiftUI

/// A short track with whole steps, drawn like the sliders in CSP. Arrow keys work as well.
struct StepSlider: View {
    let name: String
    let value: Int
    let range: ClosedRange<Int>
    let change: (Int) -> Void

    private let thumb: CGFloat = 6
    @FocusState private var isFocused: Bool
    @State private var isHovered = false
    @GestureState private var isDragging = false

    var body: some View {
        HStack(spacing: 8) {
            track
            Text("\(value)").monospacedDigit().frame(width: 18, alignment: .trailing)
        }
        .accessibilityElement(children: .ignore)
        .accessibilityLabel(name)
        .accessibilityValue("\(value)")
        .accessibilityAdjustableAction { move($0 == .increment ? 1 : -1) }
    }

    private var track: some View {
        GeometryReader { space in
            let reach = space.size.width - thumb
            let position = CGFloat(value - range.lowerBound) / span * reach
            ZStack(alignment: .leading) {
                RoundedRectangle(cornerRadius: 2).fill(Theme.pressed).frame(height: 4)
                RoundedRectangle(cornerRadius: 2).fill(Theme.selectedEdge).frame(width: position + thumb / 2, height: 4)
                RoundedRectangle(cornerRadius: 2).fill(Theme.text)
                    .overlay(RoundedRectangle(cornerRadius: 2).strokeBorder(isFocused || isHovered || isDragging ? Theme.selectedEdge : .clear))
                    .frame(width: thumb, height: isDragging ? 20 : isHovered ? 18 : 16).offset(x: position)
            }
            .frame(height: space.size.height)
            .contentShape(Rectangle())
            .onHover { isHovered = $0 }
            .gesture(DragGesture(minimumDistance: 0).updating($isDragging) { _, state, _ in state = true }.onChanged { set(range.lowerBound + Int((($0.location.x - thumb / 2) / reach * span).rounded())) })
        }
        .frame(height: Theme.rowHeight)
        .focusable()
        .focused($isFocused)
        .withoutFocusRing()
        .onMoveCommand { direction in
            if direction == .right || direction == .up { move(1) }
            if direction == .left || direction == .down { move(-1) }
        }
    }

    private var span: CGFloat { CGFloat(range.upperBound - range.lowerBound) }

    private func move(_ steps: Int) { set(value + steps) }
    private func set(_ wanted: Int) { change(min(max(wanted, range.lowerBound), range.upperBound)) }
}

private extension View {
    /// The system draws a frame in the Mac's accent colour around the whole track.
    @ViewBuilder func withoutFocusRing() -> some View {
        if #available(macOS 14, *) { focusEffectDisabled() } else { self }
    }
}
