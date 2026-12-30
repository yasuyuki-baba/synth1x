import AVFoundation
import CoreAudioKit
import SwiftUI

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
    #if targetEnvironment(simulator)
    private(set) var testUnit: AUAudioUnit?
    #endif
    @Published private(set) var editor: Editor?
    @Published private(set) var failure: String?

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
