import Foundation

// Store the complete AU state in the standalone sandbox. An A/B session can
// contain two source patches and a library view, too large for preferences.
struct MacSession {
    let file: URL

    init(directory: URL = .applicationSupportDirectory) {
        file = directory.appendingPathComponent("Synth1X/Session.plist")
    }

    func save(_ state: [String: Any]?) throws {
        guard let state, let data = state["data"] as? Data, !data.isEmpty else { return }
        let bytes = try PropertyListSerialization.data(fromPropertyList: state, format: .binary, options: 0)
        try FileManager.default.createDirectory(at: file.deletingLastPathComponent(), withIntermediateDirectories: true)
        try bytes.write(to: file, options: .atomic)
    }

    func load() -> [String: Any]? {
        guard let bytes = try? Data(contentsOf: file, options: .mappedIfSafe),
              let state = try? PropertyListSerialization.propertyList(from: bytes, format: nil) as? [String: Any],
              let data = state["data"] as? Data, !data.isEmpty, data.count <= Int(Int32.max) else { return nil }
        return state
    }
}
