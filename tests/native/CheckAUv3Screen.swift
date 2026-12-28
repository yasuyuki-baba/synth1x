// Run on the Mac runner against a fresh simulator's default Synth view.
import CoreGraphics
import Foundation
import ImageIO

func fail(_ message: String) -> Never {
    print(message)
    exit(1)
}

guard CommandLine.arguments.count == 3,
      let source = CGImageSourceCreateWithURL(URL(fileURLWithPath: CommandLine.arguments[1]) as CFURL, nil),
      let image = CGImageSourceCreateImageAtIndex(source, 0, nil) else {
    fail("Expected a readable simulator screenshot")
}

let landscape = CommandLine.arguments[2] == "landscape"
guard (image.width > image.height) == landscape else {
    fail("Unexpected screenshot orientation (\(image.width) x \(image.height))")
}

// Sample at fixed cost across device sizes. Use sRGB to match EditorAppearance.h.
let size = 400
var pixels = [UInt8](repeating: 0, count: size * size * 4)
pixels.withUnsafeMutableBytes { bytes in
    let format = CGBitmapInfo.byteOrder32Big.rawValue | CGImageAlphaInfo.premultipliedLast.rawValue
    guard let context = CGContext(data: bytes.baseAddress, width: size, height: size,
        bitsPerComponent: 8, bytesPerRow: 4 * size, space: CGColorSpace(name: CGColorSpace.sRGB)!,
        bitmapInfo: format) else { fail("Could not create screenshot buffer") }
    context.interpolationQuality = .none
    context.draw(image, in: CGRect(x: 0, y: 0, width: size, height: size))
}

// Allow unused space around the panel. Look for wide rows of burgundy
// header (#762c39) and dark panels (#232226) with light labels and dials.
var headerRows = 0
var controlRows = 0
for row in 0..<size {
    var header = 0, panel = 0, light = 0
    for column in 0..<size {
        let i = 4 * (row * size + column)
        let r = Int(pixels[i]), g = Int(pixels[i + 1]), b = Int(pixels[i + 2])
        if abs(r - 118) < 18 && abs(g - 44) < 15 && abs(b - 57) < 15 { header += 1 }
        if abs(r - 35) < 8 && abs(g - 34) < 8 && abs(b - 38) < 8 { panel += 1 }
        if r > 125 && g > 118 && b > 105 { light += 1 }
    }
    if header >= size / 4 { headerRows += 1 }
    if panel >= size / 4 && light >= 4 { controlRows += 1 }
}
print("Synth1X screenshot has \(headerRows) header rows and \(controlRows) control rows")
guard headerRows >= 4 && controlRows >= 8 else { fail("Synth1X panel not detected") }
