import SwiftUI

/// A palette: its tab, a strip below it, then rows.
struct Palette<Content: View>: View {
    let title: String
    let symbol: String
    @ViewBuilder let content: Content

    var body: some View {
        VStack(spacing: 0) {
            HStack(spacing: 6) {
                Image(systemName: symbol).font(.system(size: 13)).accessibilityHidden(true)
                Text(title).font(.system(size: 12, weight: .semibold))
            }
            .padding(.horizontal, 12)
            .frame(height: 26)
            .background(Theme.strip, ignoresSafeAreaEdges: [])
            .padding(.leading, Theme.margin)
            .frame(maxWidth: .infinity, alignment: .leading)
            .accessibilityAddTraits(.isHeader)
            Theme.strip.frame(height: 5)
            VStack(spacing: 0) { content }.background(Theme.panel)
        }
    }
}

struct Divider: View {
    var body: some View { Theme.line.frame(height: 1) }
}

/// The whole row switches, like the lists in CSP.
struct CheckRow: ToggleStyle {
    func makeBody(configuration: Configuration) -> some View {
        Button { configuration.isOn.toggle() } label: {
            HStack(spacing: 10) {
                Image(systemName: "checkmark")
                    .font(.system(size: 10, weight: .bold))
                    .opacity(configuration.isOn ? 1 : 0)
                    .frame(width: 16, height: 16)
                    .box(Theme.control)
                configuration.label
                Spacer(minLength: 0)
            }
        }
        .buttonStyle(RowStyle())
    }
}

private struct RowStyle: ButtonStyle {
    func makeBody(configuration: Configuration) -> some View { Cell(configuration: configuration) }

    struct Cell: View {
        let configuration: Configuration
        @Environment(\.isEnabled) private var isEnabled
        @State private var isHovered = false

        var body: some View {
            configuration.label
                .opacity(isEnabled ? 1 : 0.4)
                .padding(.horizontal, Theme.margin)
                .frame(height: Theme.rowHeight)
                .background(configuration.isPressed ? Theme.pressed : isHovered && isEnabled ? Theme.hover : .clear)
                .contentShape(Rectangle())
                .onHover { isHovered = $0 }
        }
    }
}

/// Stays pressed in steel blue while on, like the tool in use.
struct LatchStyle: ToggleStyle {
    let symbol: String

    func makeBody(configuration: Configuration) -> some View {
        Button { configuration.isOn.toggle() } label: {
            Image(systemName: symbol).font(.system(size: 18, weight: .medium)).frame(width: 40, height: 40).contentShape(Rectangle())
        }
        .buttonStyle(CellStyle(isSelected: configuration.isOn, edge: Theme.edge))
    }
}

struct IconButton: View {
    let symbol: String
    let name: String
    let action: () -> Void

    var body: some View {
        Button(action: action) {
            Image(systemName: symbol).font(.system(size: 14)).frame(width: 30, height: 28).contentShape(Rectangle())
        }
        .buttonStyle(CellStyle(isSelected: false, edge: .clear))
        .help(name)
        .accessibilityLabel(name)
    }
}

private struct CellStyle: ButtonStyle {
    let isSelected: Bool
    let edge: Color
    func makeBody(configuration: Configuration) -> some View { Cell(configuration: configuration, isSelected: isSelected, edge: edge) }

    struct Cell: View {
        let configuration: Configuration
        let isSelected: Bool
        let edge: Color
        @Environment(\.isEnabled) private var isEnabled
        @State private var isHovered = false

        var body: some View {
            configuration.label.box(fill, edge: isSelected && isEnabled ? Theme.selectedEdge : edge).opacity(isEnabled ? 1 : 0.4).onHover { isHovered = $0 }
        }

        private var fill: Color {
            if configuration.isPressed { return Theme.pressed }
            if isSelected && isEnabled { return Theme.selected }
            return isHovered && isEnabled ? Theme.hover : .clear
        }
    }
}

struct TextButton: ButtonStyle {
    @Environment(\.isEnabled) private var isEnabled

    func makeBody(configuration: Configuration) -> some View {
        configuration.label
            .padding(.horizontal, 14)
            .frame(height: 24)
            .box(configuration.isPressed ? Theme.pressed : Theme.control)
            .opacity(isEnabled ? 1 : 0.4)
    }
}
