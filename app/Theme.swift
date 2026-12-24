import SwiftUI

enum Theme {
    static let window = shade(light: 0xF4F3F0, dark: 0x1F1E1D)
    static let card = shade(light: 0xFCFBFA, dark: 0x2A2927)
    static let field = shade(light: 0xF1F0ED, dark: 0x343331)
    static let line = shade(light: 0xDEDCD7, dark: 0x42403D)
    static let text = shade(light: 0x33312E, dark: 0xE8E6E2)
    static let dim = shade(light: 0x7C7872, dark: 0x9E9A93)
    static let accent = shade(light: 0x4F7F84, dark: 0x7FAFB3)
    static let warning = shade(light: 0xA8503F, dark: 0xDB8B7A)

    static let cardRadius: CGFloat = 10
    static let fieldRadius: CGFloat = 6

    private static func shade(light: UInt32, dark: UInt32) -> Color {
        Color(nsColor: NSColor(name: nil) { $0.bestMatch(from: [.aqua, .darkAqua]) == .darkAqua ? color(dark) : color(light) })
    }

    private static func color(_ hex: UInt32) -> NSColor {
        NSColor(srgbRed: CGFloat(hex >> 16 & 255) / 255, green: CGFloat(hex >> 8 & 255) / 255, blue: CGFloat(hex & 255) / 255, alpha: 1)
    }
}

struct Card<Content: View>: View {
    @ViewBuilder let content: Content
    var body: some View {
        VStack(spacing: 14) { content }
            .padding(16)
            .frame(maxWidth: .infinity)
            .background(Theme.card, in: RoundedRectangle(cornerRadius: Theme.cardRadius))
    }
}

struct IconButton: View {
    let symbol: String
    let name: String
    let action: () -> Void
    @State private var isHovered = false

    var body: some View {
        Button(action: action) {
            Image(systemName: symbol)
                .font(.system(size: 14, weight: .medium))
                .frame(width: 32, height: 32)
                .contentShape(Rectangle())
        }
        .buttonStyle(Pressable(isHovered: isHovered))
        .onHover { isHovered = $0 }
        .help(name)
        .accessibilityLabel(name)
    }
}

private struct Pressable: ButtonStyle {
    let isHovered: Bool
    func makeBody(configuration: Configuration) -> some View {
        configuration.label
            .foregroundStyle(isHovered ? Theme.text : Theme.dim)
            .background(configuration.isPressed ? Theme.line : isHovered ? Theme.field : .clear, in: RoundedRectangle(cornerRadius: Theme.fieldRadius))
    }
}

struct TextButton: ButtonStyle {
    func makeBody(configuration: Configuration) -> some View {
        configuration.label
            .font(.system(size: 13, weight: .medium))
            .foregroundStyle(Theme.accent)
            .padding(.horizontal, 14)
            .frame(height: 30)
            .background(configuration.isPressed ? Theme.line : Theme.field, in: RoundedRectangle(cornerRadius: Theme.fieldRadius))
            .overlay(RoundedRectangle(cornerRadius: Theme.fieldRadius).strokeBorder(Theme.line))
    }
}
