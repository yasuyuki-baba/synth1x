import AVFoundation
import CoreMIDI
import SwiftUI

// One CoreMIDI port or virtual destination owns one receiver. Retiring it
// silences held notes and prevents callbacks in flight from retriggering them.
final class MidiReceiver {
    private let gate = NSLock()
    private var schedule: AUScheduleMIDIEventBlock?

    init(_ schedule: @escaping AUScheduleMIDIEventBlock) { self.schedule = schedule }

    private func send(_ status: UInt8, _ first: UInt8, _ second: UInt8) {
        let size = status & 0xE0 == 0xC0 ? 2 : 3
        withUnsafeBytes(of: (status, first, second)) { bytes in
            schedule?(AUEventSampleTimeImmediate, 0, size, bytes.bindMemory(to: UInt8.self).baseAddress!)
        }
    }

    func stop() {
        gate.lock()
        defer { gate.unlock() }
        // The instrument shares one keyboard across all 16 channels.
        for controller: UInt8 in [64, 66, 123, 121] { send(0xB0, controller, 0) }
        schedule = nil
    }

    // Request MIDI 1.0 UMP so CoreMIDI converts MIDI 2.0 devices for us.
    // Skip whole non-channel messages, including both words of SysEx7.
    func receive(_ words: UnsafeBufferPointer<UInt32>) {
        // CoreMIDI delivers on its own threads. Serialize concurrent packets
        // with disconnect so that a Note Off can never lose a lock race.
        gate.lock()
        defer { gate.unlock() }
        guard schedule != nil else { return }
        var index = 0
        while index < words.count {
            let word = words[index]
            switch word >> 28 {
            case 0, 1: index += 1
            case 2:
                let status = UInt8(truncatingIfNeeded: word >> 16)
                if (0x80...0xEF).contains(status) {
                    send(status, UInt8((word >> 8) & 0x7F), UInt8(word & 0x7F))
                }
                index += 1
            case 3: index += 2
            default: return
            }
        }
    }

    // Both CoreMIDI structures end in variable-length arrays. Traverse the
    // original list, since copying the first packet can truncate later words.
    func read(_ list: UnsafePointer<MIDIEventList>, _: UnsafeMutableRawPointer?) {
        var packet = UnsafeRawPointer(list).advanced(by: MemoryLayout<MIDIEventList>.offset(of: \.packet)!)
            .assumingMemoryBound(to: MIDIEventPacket.self)
        for _ in 0..<list.pointee.numPackets {
            let words = UnsafeRawPointer(packet).advanced(by: MemoryLayout<MIDIEventPacket>.offset(of: \.words)!)
                .assumingMemoryBound(to: UInt32.self)
            receive(UnsafeBufferPointer(start: words, count: Int(packet.pointee.wordCount)))
            packet = UnsafePointer(MIDIEventPacketNext(UnsafeMutablePointer(mutating: packet)))
        }
    }
}

@MainActor
final class MacMidi: ObservableObject {
    enum Input: Hashable { case off, virtual, source(MIDIEndpointRef) }
    struct Source: Identifiable {
        let id: MIDIEndpointRef
        let name: String
    }

    @Published private(set) var sources: [Source] = []
    @Published private(set) var selection = Input.off
    @Published private(set) var error: OSStatus?
    private var client = MIDIClientRef()
    private var port = MIDIPortRef()
    private var destination = MIDIEndpointRef()
    private var receiver: MidiReceiver?
    private var schedule: AUScheduleMIDIEventBlock?

    func open(_ unit: AUAudioUnit) {
        guard client == 0, let send = unit.scheduleMIDIEventBlock else { return }
        let status = MIDIClientCreateWithBlock("Synth1X" as CFString, &client) { [weak self] _ in
            DispatchQueue.main.async { self?.refresh() }
        }
        guard status == noErr else { error = status; return }
        schedule = send
        refresh()
    }

    private func refresh() {
        guard client != 0 else { return }
        sources = (0..<MIDIGetNumberOfSources()).compactMap { index in
            let id = MIDIGetSource(index)
            guard id != 0 else { return nil }
            var name: Unmanaged<CFString>?
            var offline: Int32 = 0
            MIDIObjectGetIntegerProperty(id, kMIDIPropertyOffline, &offline)
            guard offline == 0,
                  MIDIObjectGetStringProperty(id, kMIDIPropertyDisplayName, &name) == noErr, let name else { return nil }
            return Source(id: id, name: name.takeRetainedValue() as String)
        }
        if case .source(let id) = selection, !sources.contains(where: { $0.id == id }) { select(.off) }
    }

    func select(_ input: Input) {
        guard input != selection, let schedule else { return }
        receiver?.stop()
        receiver = nil
        if port != 0 { MIDIPortDispose(port); port = 0 }
        if destination != 0 { MIDIEndpointDispose(destination); destination = 0 }
        selection = input
        error = nil
        let route = MidiReceiver(schedule)
        var status: OSStatus
        switch input {
        case .off: return
        case .virtual:
            status = MIDIDestinationCreateWithProtocol(client, "To Synth1X" as CFString, ._1_0,
                                                        &destination, route.read)
        case .source(let id):
            status = MIDIInputPortCreateWithProtocol(client, "Input" as CFString, ._1_0, &port, route.read)
            if status == noErr { status = MIDIPortConnectSource(port, id, nil) }
        }
        if status == noErr {
            receiver = route
        } else {
            select(.off)
            error = status
        }
    }

    func close() {
        select(.off)
        if client != 0 { MIDIClientDispose(client); client = 0 }
        schedule = nil
        sources = []
    }
}

struct MidiCommands: Commands {
    @ObservedObject var midi: MacMidi

    var body: some Commands {
        CommandMenu("MIDI Input") {
            Picker("Source", selection: Binding(get: { midi.selection }, set: midi.select)) {
                Text("Off").tag(MacMidi.Input.off)
                Text("To Synth1X").tag(MacMidi.Input.virtual)
                ForEach(midi.sources) { source in
                    Text(source.name).tag(MacMidi.Input.source(source.id))
                }
            }
            .pickerStyle(.inline)
            if let error = midi.error { Text("MIDI unavailable (\(error))") }
        }
    }
}
