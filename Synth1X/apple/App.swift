import AVFoundation
import Combine
import CoreAudioKit
import SwiftUI
#if os(iOS)
import UIKit
#endif

// Host the installed extension, including its IGraphics view. The container
// has no additional copy of the instrument or its controls.
#if os(macOS)
struct Editor: NSViewControllerRepresentable {
    let controller: NSViewController
    func makeNSViewController(context: Context) -> NSViewController { controller }
    func updateNSViewController(_ controller: NSViewController, context: Context) {}
}
#else
struct Editor: UIViewControllerRepresentable {
    let controller: UIViewController
    func makeUIViewController(context: Context) -> UIViewController { controller }
    func updateUIViewController(_ controller: UIViewController, context: Context) {}
}
#endif

@MainActor
final class Player: ObservableObject {
    fileprivate let engine = AVAudioEngine()
    private var audioEvents: AnyCancellable?
    #if targetEnvironment(simulator)
    private(set) var testUnit: AUAudioUnit?
    #endif
    @Published private(set) var editor: Editor?
    @Published private(set) var failure: String?
    @Published private(set) var resumeMessage: String?

    private func observeAudio() {
        #if targetEnvironment(simulator)
        let center = engine.isInManualRenderingMode ? AUv3Simulator.audioEvents : NotificationCenter.default
        #else
        let center = NotificationCenter.default
        #endif
        let configuration = center.publisher(for: .AVAudioEngineConfigurationChange, object: engine)
        #if os(iOS)
        let session = AVAudioSession.sharedInstance()
        let events = [configuration,
                      center.publisher(for: AVAudioSession.interruptionNotification, object: session),
                      center.publisher(for: AVAudioSession.routeChangeNotification, object: session),
                      center.publisher(for: UIApplication.didBecomeActiveNotification)]
        #else
        let events = [configuration]
        #endif
        // Configuration changes can arrive on the engine's own queue. Let it
        // finish shutting down before attempting to start the same graph.
        audioEvents = Publishers.MergeMany(events)
            .receive(on: DispatchQueue.main)
            .sink { [weak self] event in self?.audioChanged(event) }
    }

    private func audioChanged(_ event: Notification) {
        #if os(iOS)
        if event.name == AVAudioSession.interruptionNotification {
            guard let value = event.userInfo?[AVAudioSessionInterruptionTypeKey] as? UInt,
                  let type = AVAudioSession.InterruptionType(rawValue: value) else { return }
            if type == .began {
                engine.pause()
                resumeMessage = "Audio was interrupted."
            } else {
                let options = event.userInfo?[AVAudioSessionInterruptionOptionKey] as? UInt ?? 0
                if AVAudioSession.InterruptionOptions(rawValue: options).contains(.shouldResume) {
                    resumeAudio()
                }
            }
            return
        }
        #endif
        // Don't let a route change bypass an interruption, or let a failed
        // start trigger another automatic attempt through its own notification.
        if resumeMessage == nil && !engine.isRunning { resumeAudio() }
    }

    func resumeAudio() {
        do {
            #if os(iOS)
            if !engine.isInManualRenderingMode { try AVAudioSession.sharedInstance().setActive(true) }
            #endif
            // The mixer follows the new hardware format. Keep the attached AU,
            // including its current patch, instead of instantiating a new one.
            if !engine.isRunning { try engine.start() }
            resumeMessage = nil
        } catch {
            resumeMessage = error.localizedDescription
        }
    }

    func start() async {
        guard editor == nil else { return }
        do {
            #if os(iOS)
            let session = AVAudioSession.sharedInstance()
            try session.setCategory(.playback)
            try session.setActive(true)
            #endif
            let description = AudioComponentDescription(
                componentType: kAudioUnitType_MusicDevice, componentSubType: 0x53315833, // S1X3
                componentManufacturer: 0x42414241, componentFlags: 0, componentFlagsMask: 0)
            let node = try await AVAudioUnit.instantiate(with: description, options: [.loadOutOfProcess])
            #if targetEnvironment(simulator)
            if CommandLine.arguments.contains("--check-midi") {
                try await AUv3Simulator.render(node)
                return
            }
            testUnit = node.auAudioUnit
            #endif
            guard let controller = await node.auAudioUnit.requestViewController() else {
                throw CocoaError(.coderInvalidValue)
            }
            engine.attach(node)
            engine.connect(node, to: engine.mainMixerNode, format: nil)
            #if targetEnvironment(simulator)
            // A headless runner can have no live audio output. Allocate the AU
            // resources for the UI check using the MIDI test's offline format.
            if CommandLine.arguments.contains("--check-rotation") {
                try AUv3Simulator.enableOfflineMode(engine)
            }
            #endif
            try engine.start()
            observeAudio()
            editor = Editor(controller: controller)
        } catch {
            failure = error.localizedDescription
            #if targetEnvironment(simulator)
            AUv3Simulator.reportFailure(error)
            #endif
        }
    }
}

@main
struct Synth1XApp: App {
    @StateObject private var player = Player()

    @ViewBuilder private var content: some View {
        if let editor = player.editor {
            editor
                #if targetEnvironment(simulator)
                .task {
                    guard CommandLine.arguments.contains("--check-rotation"), let unit = player.testUnit else { return }
                    do { try await AUv3Simulator.checkEditor(editor.controller, unit: unit, engine: player.engine) }
                    catch { AUv3Simulator.reportFailure(error) }
                }
                #endif
                .overlay {
                    if let message = player.resumeMessage {
                        VStack {
                            Text(message)
                            Button("Resume Audio") { player.resumeAudio() }
                        }
                        .padding()
                        .background(.regularMaterial, in: RoundedRectangle(cornerRadius: 12))
                    }
                }
        } else if let message = player.failure {
            Text("Could not open Synth1X AUv3. \(message)").padding()
        } else {
            ProgressView("Starting Synth1X").task { await player.start() }
        }
    }

    var body: some Scene {
        #if os(macOS)
        Window("Synth1X", id: "instrument") {
            content.frame(minWidth: 640, idealWidth: 960, minHeight: 420, idealHeight: 630)
        }
        #else
        WindowGroup {
            content
                .frame(maxWidth: .infinity, maxHeight: .infinity)
                .background(Color(red: 25/255, green: 25/255, blue: 28/255).ignoresSafeArea())
                .preferredColorScheme(.dark)
        }
        #endif
    }
}
