// Run on the Mac runner for each editor tab on a fresh simulator.
import CoreGraphics
import Foundation
import ImageIO
import Vision

func fail(_ message: String) -> Never {
    print(message)
    exit(1)
}

let pages = ["Synth", "MIDI", "Library"]
guard CommandLine.arguments.count >= 3,
      let source = CGImageSourceCreateWithURL(URL(fileURLWithPath: CommandLine.arguments[1]) as CFURL, nil),
      let image = CGImageSourceCreateImageAtIndex(source, 0, nil) else {
    fail("Expected a readable simulator screenshot")
}

// The remote document picker may have no accessible elements in the host.
// Vision uses a bottom-left origin. The runner taps in UIKit coordinates.
if CommandLine.arguments[2] == "Files" {
    let request = VNRecognizeTextRequest()
    try VNImageRequestHandler(cgImage: image, options: [:]).perform([request])
    let labels = (request.results ?? []).compactMap { item -> [Any]? in
        guard let text = item.topCandidates(1).first?.string else { return nil }
        return [text, item.boundingBox.midX, 1 - item.boundingBox.midY]
    }
    FileHandle.standardOutput.write(try JSONSerialization.data(withJSONObject: labels))
    exit(0)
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

// Keyboard presses and selected Synth tabs both use the accent color.
let action = CommandLine.arguments[2]
if action == "key-down" || action == "key-up" || action == "synth-tab" {
    guard CommandLine.arguments.count == 5, let x = Double(CommandLine.arguments[3]),
          let y = Double(CommandLine.arguments[4]), (0..<1).contains(x), (0..<1).contains(y)
    else { fail("Expected a point inside the editor") }
    let i = 4 * (Int(y * Double(size)) * size + Int(x * Double(size)))
    let r = Int(pixels[i]), g = Int(pixels[i + 1]), b = Int(pixels[i + 2])
    print("Synth1X \(action) RGB = \(r),\(g),\(b)")
    let pressed = r > 195 && r - g > 55 && r - b > 55
    let released = min(r, g, b) > 185 && abs(r - g) < 35
    guard action == "key-up" ? released : pressed else { fail("Unexpected \(action) state") }
    exit(0)
}
guard let page = pages.firstIndex(of: action) else { fail("Unknown tab") }

// Check coverage independently of the dark safe area. Look for rows of burgundy
// header (#762c39) and dark panels (#232226) with light labels and dials.
var occupiedColumns = [Int](repeating: 0, count: size)
var occupiedRows = [Int]()
var headerRows = 0
var controlRows = 0
var tabLeft = size, tabRight = 0, headerRight = 0
var tabRows = 0
for row in 0..<size {
    var header = 0, panel = 0, light = 0
    var accent = [Int](), right = 0
    for column in 0..<size {
        let i = 4 * (row * size + column)
        let r = Int(pixels[i]), g = Int(pixels[i + 1]), b = Int(pixels[i + 2])
        if abs(r - 118) < 18 && abs(g - 44) < 15 && abs(b - 57) < 15 {
            header += 1
            right = column
        }
        if column > size / 2 && abs(r - 237) < 10 && abs(g - 139) < 10 && abs(b - 136) < 10 {
            accent.append(column)
        }
        if abs(r - 35) < 8 && abs(g - 34) < 8 && abs(b - 38) < 8 {
            panel += 1
            occupiedColumns[column] += 1
        }
        if r > 125 && g > 118 && b > 105 { light += 1 }
    }
    if header + panel >= size / 4 { occupiedRows.append(row) }
    // A reversed landscape capture puts the header at the bottom.
    if row < size / 3 {
        if header >= size / 4 { headerRows += 1 }
        // On narrow screens the selected main tab covers much of the header.
        // Its fill counts toward that row, but a Synth subtab alone cannot pass.
        if accent.count >= 10 && header + accent.count >= size / 4 {
            tabLeft = min(tabLeft, accent.first!)
            tabRight = max(tabRight, accent.last!)
            headerRight = max(headerRight, right)
            tabRows += 1
        }
    }
    if panel >= size / 4 && light >= 4 { controlRows += 1 }
}
print("Synth1X screenshot has \(headerRows) header rows and \(controlRows) control rows")
// A fresh library only has a short empty-state message.
guard headerRows >= 4 && controlRows >= (page == 0 ? 8 : 2) else { fail("Synth1X panel not detected") }

// The active tab is pink. Count equal-width tabs from the right header margin.
let tabWidth = tabRight - tabLeft + 1
guard tabRows >= 2, tabWidth >= 10,
      (headerRight - tabLeft) / tabWidth == pages.count - page else {
    fail("Expected the \(pages[page]) tab to be selected")
}

// Allow for the camera cutout, home indicator, header and panel gutters.
// A phone-sized window on iPad or an editor stuck in one corner must fail.
// Measure the span of the panels including the gaps between them.
let columns = occupiedColumns.indices.filter { occupiedColumns[$0] >= size / 8 }
func span(_ indices: [Int]) -> Int {
    guard let first = indices.first, let last = indices.last else { return 0 }
    return last - first + 1
}
print("Synth1X panel spans \(span(columns)) columns and \(span(occupiedRows)) rows out of \(size)")
guard span(columns) >= size * 3 / 4 && span(occupiedRows) >= size * 3 / 4 else {
    fail("Synth1X editor does not fill the simulator screen")
}
