import Foundation

/// Converts the game's WMV movies once so AVFoundation can play them.
///
/// macOS has no WMV3/VC-1 or WMA decoder, so an installed `ffmpeg` re-encodes each movie into H.264 video
/// (`name.mp4`) and AAC audio (`name.m4a`). The originals stay untouched inside `dx.npk`; the copies live in
/// the user's Application Support folder and are reused on later launches.
public enum MovieCache {
    public static var defaultRoot: URL {
        #if os(iOS)
        // iPadOS cannot run ffmpeg: the movies converted on a Mac are copied into the app's Documents/Movies.
        FileManager.default.urls(for: .documentDirectory, in: .userDomainMask)[0].appendingPathComponent("Movies", isDirectory: true)
        #else
        FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask)[0].appendingPathComponent("Totono/Movies", isDirectory: true)
        #endif
    }
    /// Homebrew and MacPorts locations; an app opened from Finder does not inherit the shell's PATH.
    public static var converter: URL? {
        #if os(iOS)
        return nil
        #else
        return ["/opt/homebrew/bin/ffmpeg", "/usr/local/bin/ffmpeg", "/opt/local/bin/ffmpeg"]
            .first { FileManager.default.isExecutableFile(atPath: $0) }.map { URL(fileURLWithPath: $0) }
        #endif
    }
    /// Movie resources in the game, smallest first so the boot logos are ready before the long ones.
    public static func movies(in files: GameFiles) -> [String] {
        files.files.filter { $0.key.hasPrefix("media/dx/") && $0.key.hasSuffix(".wmv") }
            .sorted { ($0.value.1.size, $0.key) < ($1.value.1.size, $1.key) }.map { $0.key }
    }
    public static func name(of resource: String) -> String {
        URL(fileURLWithPath: resource).deletingPathExtension().lastPathComponent.lowercased()
    }
    public static func isReady(_ resource: String, root: URL = defaultRoot) -> Bool {
        FileManager.default.fileExists(atPath: root.appendingPathComponent(name(of: resource) + ".mp4").path)
    }
    /// Converts one movie unless its copy already exists. Returns false when there is nothing to convert with.
    @discardableResult
    public static func prepare(_ resource: String, files: GameFiles, root: URL = defaultRoot) throws -> Bool {
        if isReady(resource, root: root) { return true }
        guard let ffmpeg = converter else { return false }
        let manager = FileManager.default
        try manager.createDirectory(at: root, withIntermediateDirectories: true)
        let work = manager.temporaryDirectory.appendingPathComponent("totono-movie-" + UUID().uuidString, isDirectory: true)
        try manager.createDirectory(at: work, withIntermediateDirectories: true)
        defer { try? manager.removeItem(at: work) }
        let source = work.appendingPathComponent("source.wmv"), video = work.appendingPathComponent("video.mp4"), audio = work.appendingPathComponent("audio.m4a")
        try files.read(resource).write(to: source)
        func run(_ arguments: [String]) -> Bool {
            #if os(iOS)
            return false
            #else
            let process = Process()
            process.executableURL = ffmpeg
            process.arguments = ["-nostdin", "-v", "error", "-y", "-i", source.path] + arguments
            process.standardOutput = FileHandle.nullDevice; process.standardError = FileHandle.nullDevice
            do { try process.run() } catch { return false }
            process.waitUntilExit()
            return process.terminationStatus == 0
            #endif
        }
        // Quality-based x264 keeps flat title cards small and busy footage sharp; the hardware encoder
        // covers ffmpeg builds without libx264.
        let picture = ["-an", "-pix_fmt", "yuv420p", "-movflags", "+faststart", video.path]
        guard run(["-c:v", "libx264", "-crf", "20", "-preset", "veryfast"] + picture) || run(["-c:v", "h264_videotoolbox", "-q:v", "60"] + picture) else {
            throw PortError("ffmpeg could not convert \(resource)")
        }
        // Some movies are silent; a missing soundtrack is not an error.
        let name = name(of: resource)
        if run(["-vn", "-c:a", "aac", "-b:a", "192k", audio.path]), manager.fileExists(atPath: audio.path) {
            let target = root.appendingPathComponent(name + ".m4a")
            try? manager.removeItem(at: target); try manager.moveItem(at: audio, to: target)
        }
        // The video lands last: its presence marks the movie as ready.
        let target = root.appendingPathComponent(name + ".mp4")
        try? manager.removeItem(at: target); try manager.moveItem(at: video, to: target)
        return true
    }
}
