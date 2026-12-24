// Draws the app icon. Usage: make_icon <output.iconset>
import AppKit

let folder = URL(fileURLWithPath: CommandLine.arguments[1])
try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)

func draw(_ pixels: Int) -> Data {
    let rep = NSBitmapImageRep(bitmapDataPlanes: nil, pixelsWide: pixels, pixelsHigh: pixels, bitsPerSample: 8, samplesPerPixel: 4,
                               hasAlpha: true, isPlanar: false, colorSpaceName: .deviceRGB, bytesPerRow: 0, bitsPerPixel: 0)!
    NSGraphicsContext.current = NSGraphicsContext(bitmapImageRep: rep)
    let scale = AffineTransform(scale: CGFloat(pixels) / 1024)
    let plate = NSBezierPath(roundedRect: NSRect(x: 100, y: 100, width: 824, height: 824), xRadius: 185, yRadius: 185)
    plate.transform(using: scale)
    NSColor(srgbRed: 0.965, green: 0.957, blue: 0.937, alpha: 1).setFill()
    plate.fill()
    // One brush stroke that starts thin and gathers width.
    let stroke = NSBezierPath()
    stroke.move(to: NSPoint(x: 262, y: 356))
    stroke.curve(to: NSPoint(x: 742, y: 700), controlPoint1: NSPoint(x: 360, y: 640), controlPoint2: NSPoint(x: 560, y: 760))
    stroke.curve(to: NSPoint(x: 706, y: 520), controlPoint1: NSPoint(x: 838, y: 668), controlPoint2: NSPoint(x: 812, y: 540))
    stroke.curve(to: NSPoint(x: 262, y: 356), controlPoint1: NSPoint(x: 540, y: 490), controlPoint2: NSPoint(x: 390, y: 520))
    stroke.close()
    stroke.transform(using: scale)
    NSColor(srgbRed: 0.31, green: 0.498, blue: 0.518, alpha: 1).setFill()
    stroke.fill()
    return rep.representation(using: .png, properties: [:])!
}

for size in [16, 32, 128, 256, 512] {
    try draw(size).write(to: folder.appendingPathComponent("icon_\(size)x\(size).png"))
    try draw(size * 2).write(to: folder.appendingPathComponent("icon_\(size)x\(size)@2x.png"))
}
