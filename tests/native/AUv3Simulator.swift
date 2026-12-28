// Only linked into the simulator container. Exercise the same out-of-process
// AVAudioUnit that the app discovers and opens during an ordinary launch.
import AVFoundation
import UIKit

@MainActor
enum AUv3Simulator {
    private static let directory = URL.documentsDirectory

    static func reportFailure(_ error: Error) {
        try? String(describing: error as NSError).write(to: directory.appendingPathComponent("failure.txt"),
                                            atomically: true, encoding: .utf8)
    }

    static func checkRotation(_ controller: UIViewController) async throws {
        // On iPadOS a landscape window can live on a portrait display.
        // Check the actual hosted AU view in both orientations.
        func waitForView(landscape: Bool) async throws {
            let label = landscape ? "landscape" : "portrait"
            for _ in 0..<100 {
                try await Task.sleep(nanoseconds: 250_000_000)
                let size = controller.view.bounds.size
                guard let scene = controller.view.window?.windowScene,
                      min(size.width, size.height) > 0,
                      landscape ? scene.interfaceOrientation.isLandscape : scene.interfaceOrientation.isPortrait,
                      landscape ? size.width > size.height : size.height > size.width else { continue }
                try "\(size.width) x \(size.height)".write(
                    to: directory.appendingPathComponent("\(label).txt"), atomically: true, encoding: .utf8)
                return
            }
            throw NSError(domain: "Simulator", code: 1, userInfo: [
                NSLocalizedDescriptionKey: "Expected \(label) view, got \(controller.view.bounds)"
            ])
        }

        try await waitForView(landscape: false)
        // Wait for the runner to capture the initial portrait frame.
        for _ in 0..<720 {
            if FileManager.default.fileExists(atPath: directory.appendingPathComponent("rotate").path) {
                controller.view.window?.windowScene?.requestGeometryUpdate(
                    .iOS(interfaceOrientations: .landscapeRight)) { error in reportFailure(error) }
                try await waitForView(landscape: true)
                return
            }
            try await Task.sleep(nanoseconds: 250_000_000)
        }
        throw CocoaError(.fileReadNoSuchFile)
    }

    static func render(_ node: AVAudioUnit) throws {
        let engine = AVAudioEngine()
        let format = AVAudioFormat(standardFormatWithSampleRate: 48000, channels: 2)!
        let frames: AVAudioFrameCount = 256
        let buffer = AVAudioPCMBuffer(pcmFormat: format, frameCapacity: frames)!
        engine.attach(node)
        engine.connect(node, to: engine.mainMixerNode, format: format)
        try engine.enableManualRenderingMode(.offline, format: format, maximumFrameCount: frames)
        try engine.start()
        defer { engine.stop() }
        guard let send = node.auAudioUnit.scheduleMIDIEventBlock else { throw CocoaError(.featureUnsupported) }

        // Keep both channels in Float32 for the runner to measure before WAV conversion.
        var samples = Data()
        for block in 0..<320 {
            if block == 32 || block == 128 {
                let event: [UInt8] = block == 32 ? [0x90, 60, 100] : [0x80, 60, 0]
                event.withUnsafeBufferPointer {
                    send(engine.manualRenderingSampleTime, 0, $0.count, $0.baseAddress!)
                }
            }
            var status = try engine.renderOffline(frames, to: buffer)
            for _ in 0..<10 where status == .cannotDoInCurrentContext {
                status = try engine.renderOffline(frames, to: buffer)
            }
            guard status == .success, buffer.frameLength == frames,
                  let channels = buffer.floatChannelData else { throw CocoaError(.coderInvalidValue) }
            for channel in 0..<2 {
                samples.append(UnsafeRawPointer(channels[channel]).assumingMemoryBound(to: UInt8.self),
                               count: Int(frames) * MemoryLayout<Float>.size)
            }
        }
        try samples.write(to: directory.appendingPathComponent("midi.f32"), options: .atomic)
    }
}
