// Only linked into the simulator container. Exercise the same out-of-process
// AVAudioUnit that the app discovers and opens during an ordinary launch.
import AVFoundation
import SwiftUI
import UIKit

@MainActor
enum AUv3Simulator {
    // Keep simulator handshakes and MIDI data out of the visible Files folder.
    private static let directory = URL.cachesDirectory
    // Synthetic events must reach the container without notifying the OS or AU.
    static let audioEvents = NotificationCenter()

    // A headless Mac can send coordinate taps without an accessibility session.
    // Use the button's actual screen position, including the iPad window offset.
    struct RetryTarget: UIViewRepresentable {
        final class Marker: UIView {
            override func layoutSubviews() {
                super.layoutSubviews()
                guard AUv3Simulator.preparedUnit != nil, !bounds.isEmpty,
                      let screen = window?.windowScene?.screen else { return }
                let frame = convert(bounds, to: screen.coordinateSpace)
                do {
                    try JSONEncoder().encode([frame.midX, frame.midY]).write(
                        to: AUv3Simulator.directory.appendingPathComponent("retry-point.json"), options: .atomic)
                } catch {
                    AUv3Simulator.reportFailure(error)
                }
            }
        }

        func makeUIView(context: Context) -> Marker { Marker() }
        func updateUIView(_ view: Marker, context: Context) {}
    }

    private struct ExpectedStartFailure: Error {}
    private static var preparedUnit: AVAudioUnit?

    // Fail once with the instrument already attached. The runner presses Retry.
    static func checkStartupRetry(_ engine: AVAudioEngine) throws {
        guard CommandLine.arguments.contains("--check-startup-retry") else { return }
        let units = engine.attachedNodes.compactMap { $0 as? AVAudioUnit }
        guard units.count == 1, let unit = units.first, preparedUnit == nil || preparedUnit === unit else {
            throw NSError(domain: "Simulator", code: 5, userInfo: [
                NSLocalizedDescriptionKey: "Expected one unchanged instrument during startup retry"
            ])
        }
        if preparedUnit == nil {
            preparedUnit = unit
            throw ExpectedStartFailure()
        }
        preparedUnit = nil
    }

    private static func checkAudioRecovery(_ engine: AVAudioEngine, unit: AUAudioUnit) async throws {
        let session = AVAudioSession.sharedInstance()
        func post(_ name: Notification.Name, _ object: AnyObject, _ info: [String: UInt] = [:],
                  running: Bool) async throws {
            audioEvents.post(name: name, object: object, userInfo: info)
            // The player handles each event on the main queue.
            await withCheckedContinuation { (done: CheckedContinuation<Void, Never>) in
                DispatchQueue.main.async { done.resume() }
            }
            guard engine.isRunning == running,
                  engine.attachedNodes.contains(where: { ($0 as? AVAudioUnit)?.auAudioUnit === unit })
            else {
                throw NSError(domain: "Simulator", code: 4, userInfo: [
                    NSLocalizedDescriptionKey: "Unexpected audio graph after \(name.rawValue)"
                ])
            }
        }

        engine.stop()
        try await post(.AVAudioEngineConfigurationChange, engine, running: true)
        engine.stop()
        try await post(AVAudioSession.routeChangeNotification, session, running: true)
        try await post(AVAudioSession.interruptionNotification, session, [
            AVAudioSessionInterruptionTypeKey: AVAudioSession.InterruptionType.began.rawValue
        ], running: false)
        try await post(.AVAudioEngineConfigurationChange, engine, running: false)
        try await post(AVAudioSession.interruptionNotification, session, [
            AVAudioSessionInterruptionTypeKey: AVAudioSession.InterruptionType.ended.rawValue,
            AVAudioSessionInterruptionOptionKey: AVAudioSession.InterruptionOptions.shouldResume.rawValue
        ], running: true)
    }

    static func reportFailure(_ error: Error) {
        if error is ExpectedStartFailure { return }
        try? String(describing: error as NSError).write(to: directory.appendingPathComponent("failure.txt"),
                                            atomically: true, encoding: .utf8)
    }

    // The fresh simulator starts with no library. Only the extension scans
    // it, so reading its cache here checks both ends of the App Group.
    private static func checkSharedLibrary() async throws {
        guard let id = Bundle.main.bundleIdentifier,
              let container = FileManager.default.containerURL(forSecurityApplicationGroupIdentifier: "group.\(id)")
        else { throw CocoaError(.fileReadNoPermission) }
        let library = container.appendingPathComponent("Library/Application Support/Synth1X/Library")
        let cache = library.appendingPathComponent(".tags.cache")
        // The simulator app has already resolved its signed App Group.
        // simctl can resolve the host's data container but miss this group.
        try library.path.write(to: directory.appendingPathComponent("library-path.txt"),
                               atomically: true, encoding: .utf8)
        for _ in 0..<40 {
            if let data = try? Data(contentsOf: cache), !data.isEmpty { return }
            try await Task.sleep(nanoseconds: 250_000_000)
        }
        throw NSError(domain: "Simulator", code: 3, userInfo: [
            NSLocalizedDescriptionKey: "The AUv3 did not create a readable catalog in group.\(id)"
        ])
    }

    private static func waitForRequest(_ name: String) async throws {
        let request = directory.appendingPathComponent(name)
        let deadline = Date().addingTimeInterval(120)
        while !FileManager.default.fileExists(atPath: request.path) {
            guard Date() < deadline else { throw CocoaError(.fileReadNoSuchFile) }
            try await Task.sleep(nanoseconds: 200_000_000)
        }
    }

    static func checkEditor(_ controller: UIViewController, unit: AUAudioUnit, engine: AVAudioEngine) async throws {
        try await checkSharedLibrary()
        try await checkAudioRecovery(engine, unit: unit)
        // Confirm the hosted view follows the simulator's physical orientation.
        func waitForView(landscape: Bool) async throws {
            let label = landscape ? "landscape" : "portrait"
            for _ in 0..<(landscape ? 480 : 160) {
                try await Task.sleep(nanoseconds: 250_000_000)
                let size = controller.view.bounds.size
                guard let window = controller.view.window, let scene = window.windowScene,
                      min(size.width, size.height) > 0,
                      landscape ? scene.interfaceOrientation.isLandscape : scene.interfaceOrientation.isPortrait,
                      landscape ? size.width > size.height : size.height > size.width else { continue }
                // iPadOS owns the outer window. The AU must cover its usable
                // bounds even when the window occupies only part of the screen.
                let editor = controller.view.convert(controller.view.bounds, to: window)
                let safeArea = window.safeAreaLayoutGuide.layoutFrame
                guard !safeArea.isEmpty, editor.insetBy(dx: -1, dy: -1).contains(safeArea) else { continue }
                // AXe taps in screen points. Include the host's safe-area offset.
                let frame = controller.view.convert(controller.view.bounds, to: scene.screen.coordinateSpace)
                let screen = scene.screen.bounds
                let bounds = [frame.minX, frame.minY, frame.width, frame.height, screen.width, screen.height]
                try JSONEncoder().encode(bounds).write(
                    to: directory.appendingPathComponent("\(label)-frame.json"), options: .atomic)
                try "\(size.width) x \(size.height)".write(
                    to: directory.appendingPathComponent("\(label).txt"), atomically: true, encoding: .utf8)
                return
            }
            throw NSError(domain: "Simulator", code: 1, userInfo: [
                NSLocalizedDescriptionKey: "Expected \(label) view, got \(controller.view.bounds)"
            ])
        }

        try await waitForView(landscape: false)
        // The runner presses and releases the visible keyboard. Only the AU
        // editor sends MIDI here. Pause the offline clock at both boundaries.
        try await renderNote(engine, name: "keyboard") { down in
            try Data().write(to: directory.appendingPathComponent(down ? "key-ready" : "key-held"), options: .atomic)
            try await waitForRequest(down ? "key-down" : "key-up")
        }
        // Recall real AU sessions, changing only the single-digit page in the
        // active browser. This preserves the binary session's length fields.
        guard var state = unit.fullState, let session = state["data"] as? Data,
              let browser = session.range(of: Data("<browser ".utf8)),
              let page = session.range(of: Data(" page=\"0\"".utf8), in: browser.upperBound..<session.endIndex)
        else {
            throw NSError(domain: "Simulator", code: 2, userInfo: [
                NSLocalizedDescriptionKey: "Expected an AU session with the Synth tab selected"
            ])
        }

        for orientation in ["portrait", "landscape"] {
            if orientation == "landscape" {
                try await waitForView(landscape: true)
                state["data"] = session
                unit.fullState = state
            }
            for (index, name) in [(1, "midi"), (2, "library")] {
                // Wait until the runner has verified the previous screenshot.
                try await waitForRequest("\(orientation)-\(name)")
                var data = session
                data.replaceSubrange(page, with: " page=\"\(index)\"".utf8)
                state["data"] = data
                unit.fullState = state
            }
        }
    }

    private static let format = AVAudioFormat(standardFormatWithSampleRate: 48000, channels: 2)!
    private static let frames: AVAudioFrameCount = 256

    static func enableOfflineMode(_ engine: AVAudioEngine) throws {
        try engine.enableManualRenderingMode(.offline, format: format, maximumFrameCount: frames)
    }

    static func render(_ node: AVAudioUnit) async throws {
        // Mobile sessions keep S1X3 even though the desktop AU now uses Sy1X.
        guard let state = node.auAudioUnit.fullState,
              (state["type"] as? NSNumber)?.uint32Value == kAudioUnitType_MusicDevice,
              (state["subtype"] as? NSNumber)?.uint32Value == 0x53315833,
              (state["manufacturer"] as? NSNumber)?.uint32Value == 0x42414241 else {
            throw NSError(domain: "Simulator", code: 3, userInfo: [
                NSLocalizedDescriptionKey: "Expected the mobile AU session identity aumu S1X3 BABA"
            ])
        }
        let engine = AVAudioEngine()
        engine.attach(node)
        engine.connect(node, to: engine.mainMixerNode, format: format)
        try enableOfflineMode(engine)
        try engine.start()
        defer { engine.stop() }
        guard let send = node.auAudioUnit.scheduleMIDIEventBlock else { throw CocoaError(.featureUnsupported) }
        try await renderNote(engine, name: "midi") { down in
            let event: [UInt8] = down ? [0x90, 60, 100] : [0x80, 60, 0]
            event.withUnsafeBufferPointer {
                send(engine.manualRenderingSampleTime, 0, $0.count, $0.baseAddress!)
            }
        }
    }

    private static func renderNote(_ engine: AVAudioEngine, name: String,
                                   setKey: (Bool) async throws -> Void) async throws {
        let buffer = AVAudioPCMBuffer(pcmFormat: format, frameCapacity: frames)!
        // Keep both channels in Float32 for the runner to measure before WAV conversion.
        var samples = Data()
        for block in 0..<320 {
            if block == 32 || block == 128 { try await setKey(block == 32) }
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
        try samples.write(to: directory.appendingPathComponent("\(name).f32"), options: .atomic)
    }
}
