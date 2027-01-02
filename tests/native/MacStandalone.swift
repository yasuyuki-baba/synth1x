// Exercise the standalone adapter with synthetic CoreMIDI packets and a
// private session directory. No MIDI device, app launch or microphone.
import AVFoundation
import CoreMIDI

@main
struct MacStandaloneChecks {
    static func main() throws {
        var sent = [[UInt8]]()
        let receiver = MidiReceiver { sample, cable, count, bytes in
            precondition(sample == AUEventSampleTimeImmediate && cable == 0)
            sent.append(Array(UnsafeBufferPointer(start: bytes, count: count)))
        }
        var list = MIDIEventList()
        list.numPackets = 1
        list.packet.wordCount = 2
        list.packet.words.0 = 0x20913c64
        list.packet.words.1 = 0x20c30700
        receiver.read(&list, nil)
        // The second word of a SysEx must not be interpreted as a Note On.
        let events: [UInt32] = [0x30000000, 0x20903c64, 0x20d41000, 0x20813c00]
        events.withUnsafeBufferPointer { receiver.receive($0) }
        precondition(sent == [[0x91, 60, 100], [0xc3, 7], [0xd4, 16], [0x81, 60, 0]])
        receiver.stop()
        receiver.read(&list, nil)
        precondition(sent.count == 8 && sent.suffix(4) == [[0xb0, 64, 0], [0xb0, 66, 0],
                                                          [0xb0, 123, 0], [0xb0, 121, 0]])

        let temp = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        defer { try? FileManager.default.removeItem(at: temp) }
        let session = MacSession(directory: temp)
        precondition(session.load() == nil)
        let bytes = Data(repeating: 42, count: 2 * 1024 * 1024)
        try session.save(["data": bytes, "name": "A/B"])
        try session.save(nil)
        let restored = MacSession(directory: temp).load()
        precondition(restored?["data"] as? Data == bytes && restored?["name"] as? String == "A/B")
        try Data("incomplete".utf8).write(to: session.file)
        precondition(session.load() == nil)
        print("Verified standalone MIDI, input retirement and session files")
    }
}
