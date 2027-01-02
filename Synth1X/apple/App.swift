import AVFoundation
import Combine
import CoreAudioKit
import SwiftUI
#if os(iOS)
import UIKit
#else
import AppKit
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
    private var starting = false
    private var preparedEditor: Editor?
    #if os(macOS)
    let midi = MacMidi()
    private var instrument: AUAudioUnit?
    private let session = MacSession()

    func showWindow() {
        guard let instrument else { return }
        if !engine.isRunning && resumeMessage == nil { resumeAudio() }
        if audioEvents == nil { observeAudio() }
        midi.open(instrument)
    }

    func closeWindow() {
        guard audioEvents != nil else { return }
        audioEvents = nil
        midi.close()
        engine.pause()
        do { try session.save(instrument?.fullState) }
        catch { NSLog("Could not save the standalone session: %@", error.localizedDescription) }
    }
    #endif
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

    func retryStartup() {
        // Returning to the progress view starts its task again.
        failure = nil
    }

    func start() async {
        guard editor == nil, !starting else { return }
        starting = true
        defer { starting = false }
        do {
            #if os(iOS)
            let session = AVAudioSession.sharedInstance()
            try session.setCategory(.playback)
            try session.setActive(true)
            #endif
            // A failed engine start leaves the AU and its editor attached.
            // Retry activation and start on the same graph.
            if preparedEditor == nil {
                #if os(macOS)
                // The earlier AUv2 uses the same codes. Only load an AUv3.
                let subtype: OSType = 0x53793158 // Sy1X
                let flags = AudioComponentFlags.isV3AudioUnit.rawValue
                #else
                let subtype: OSType = 0x53315833 // S1X3
                let flags: UInt32 = 0
                #endif
                let description = AudioComponentDescription(
                    componentType: kAudioUnitType_MusicDevice, componentSubType: subtype,
                    componentManufacturer: 0x42414241, componentFlags: flags, componentFlagsMask: flags)
                let node = try await AVAudioUnit.instantiate(with: description, options: [.loadOutOfProcess])
                #if targetEnvironment(simulator)
                if CommandLine.arguments.contains("--check-midi") {
                    try await AUv3Simulator.render(node)
                    return
                }
                testUnit = node.auAudioUnit
                #endif
                #if os(macOS)
                if let saved = session.load() { node.auAudioUnit.fullState = saved }
                #endif
                guard let controller = await node.auAudioUnit.requestViewController() else {
                    throw CocoaError(.coderInvalidValue)
                }
                engine.attach(node)
                engine.connect(node, to: engine.mainMixerNode, format: nil)
                #if os(macOS)
                instrument = node.auAudioUnit
                #endif
                preparedEditor = Editor(controller: controller)
            }
            #if targetEnvironment(simulator)
            // A headless runner can have no live audio output.
            if CommandLine.arguments.contains("--check-rotation"), !engine.isInManualRenderingMode {
                try AUv3Simulator.enableOfflineMode(engine)
            }
            try AUv3Simulator.checkStartupRetry(engine)
            #endif
            try engine.start()
            observeAudio()
            editor = preparedEditor
            preparedEditor = nil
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
                #if os(macOS)
                .onAppear { player.showWindow() }
                .onDisappear { player.closeWindow() }
                .onReceive(NotificationCenter.default.publisher(for: NSApplication.willTerminateNotification)) { _ in
                    player.closeWindow()
                }
                #endif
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
            VStack {
                Text("Could not open Synth1X AUv3. \(message)")
                Button("Retry") { player.retryStartup() }
                    #if targetEnvironment(simulator)
                    .background(AUv3Simulator.RetryTarget().allowsHitTesting(false))
                    #endif
            }
            .padding()
        } else {
            ProgressView("Starting Synth1X").task { await player.start() }
        }
    }

    var body: some Scene {
        #if os(macOS)
        Window("Synth1X", id: "instrument") {
            content.frame(minWidth: 640, idealWidth: 960, minHeight: 420, idealHeight: 630)
        }
        .commands { MidiCommands(midi: player.midi) }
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
