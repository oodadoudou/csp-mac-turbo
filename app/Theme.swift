import SwiftUI

/// Greys, edges and the steel blue of CLIP STUDIO PAINT's own palettes, dark and light.
enum Theme {
    static let frame = shade(light: 0xD4D4D4, dark: 0x383838)  // title bar, behind the tabs
    static let strip = shade(light: 0xEDEDED, dark: 0x4D4D4D)  // tab in front and command bar
    static let panel = shade(light: 0xE2E2E2, dark: 0x404040)
    static let control = shade(light: 0xF7F7F7, dark: 0x585858)
    static let pressed = shade(light: 0xCFCFCF, dark: 0x343434)
    static let hover = shade(light: 0xEAEAEA, dark: 0x494949)
    static let edge = shade(light: 0xA6A6A6, dark: 0x707070)
    static let line = shade(light: 0xBEBEBE, dark: 0x2A2A2A)
    static let text = shade(light: 0x2E2E2E, dark: 0xE4E4E4)
    static let dim = shade(light: 0x636363, dark: 0xADADAD)
    static let selected = shade(light: 0xA9B7D6, dark: 0x606B83)
    static let selectedHover = shade(light: 0xB7C3DE, dark: 0x6C7893)
    static let selectedPressed = shade(light: 0x95A5C9, dark: 0x515B72)
    static let controlHover = shade(light: 0xFFFFFF, dark: 0x656565)
    static let selectedEdge = shade(light: 0x7387B5, dark: 0x8D9BBB)
    static let warning = shade(light: 0x9B3A2C, dark: 0xF0A193)

    static let radius: CGFloat = 3
    static let rowHeight: CGFloat = 32
    static let margin: CGFloat = 10

    private static func shade(light: UInt32, dark: UInt32) -> Color {
        Color(nsColor: NSColor(name: nil) { $0.bestMatch(from: [.aqua, .darkAqua]) == .darkAqua ? color(dark) : color(light) })
    }

    private static func color(_ hex: UInt32) -> NSColor {
        NSColor(srgbRed: CGFloat(hex >> 16 & 255) / 255, green: CGFloat(hex >> 8 & 255) / 255, blue: CGFloat(hex & 255) / 255, alpha: 1)
    }
}

extension View {
    func box(_ fill: Color, edge: Color = Theme.edge) -> some View {
        background(fill, in: RoundedRectangle(cornerRadius: Theme.radius))
            .overlay(RoundedRectangle(cornerRadius: Theme.radius).strokeBorder(edge))
    }
}
