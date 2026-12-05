// watch_listen: live listening to the watch microphone without a browser.
// Built-in macOS only (Foundation + AVFoundation): nothing to install.
//
//   MCPWATCH_PIN=<pin> watch_listen <watch-ip> [--gain 3] [--record file.wav]
//   watch_listen <watch-ip> <pin> [...]      (also works, but the PIN shows in `ps`)
//
// Connects to ws://<ip>/ws/audio (HTTP Basic auth watch:<pin>), plays the 16 kHz
// mono 16-bit PCM frames on the Mac's speaker, optionally also writes them to a WAV
// file. Ends by itself when the watch stops streaming (live_listen_stop / time limit),
// or with Ctrl-C / SIGTERM; the WAV header is completed on exit.
import AVFoundation
import Foundation

let args = CommandLine.arguments
// the PIN from MCPWATCH_PIN (not visible to other users in `ps`), else the second argument
let envPin = ProcessInfo.processInfo.environment["MCPWATCH_PIN"] ?? ""
let argPin = args.count >= 3 && !args[2].hasPrefix("-") ? args[2] : ""
guard args.count >= 2, !(envPin.isEmpty && argPin.isEmpty) else {
    FileHandle.standardError.write("usage: MCPWATCH_PIN=<pin> watch_listen <watch-ip> [--gain 3] [--record file.wav]\n".data(using: .utf8)!)
    exit(2)
}
let ip = args[1], pin = envPin.isEmpty ? argPin : envPin
var recordPath: String? = nil
if let i = args.firstIndex(of: "--record"), i + 1 < args.count { recordPath = args[i + 1] }
// the watch microphone is quiet: like the browser page (3x by default, with a limiter)
var gain: Float = 3
if let i = args.firstIndex(of: "--gain"), i + 1 < args.count, let g = Float(args[i + 1]) { gain = max(0.1, min(20, g)) }

let rate = 16000.0
setvbuf(stdout, nil, _IOLBF, 0)
func log(_ s: String) { print("[watch_listen] \(s)") }

// ---------- playback ----------
let engine = AVAudioEngine()
let player = AVAudioPlayerNode()
let format = AVAudioFormat(commonFormat: .pcmFormatFloat32, sampleRate: rate, channels: 1, interleaved: false)!
engine.attach(player)
engine.connect(player, to: engine.mainMixerNode, format: format)
do { try engine.start() } catch { log("audio output failed: \(error)"); exit(1) }
player.play()

// ---------- optional WAV recording ----------
var wav: FileHandle? = nil
var wavBytes: UInt32 = 0
func le32(_ v: UInt32) -> Data { withUnsafeBytes(of: v.littleEndian) { Data($0) } }
func le16(_ v: UInt16) -> Data { withUnsafeBytes(of: v.littleEndian) { Data($0) } }
func wavHeader(_ dataBytes: UInt32) -> Data {
    var h = Data("RIFF".utf8); h += le32(36 + dataBytes); h += Data("WAVEfmt ".utf8)
    h += le32(16); h += le16(1); h += le16(1); h += le32(UInt32(rate)); h += le32(UInt32(rate) * 2)
    h += le16(2); h += le16(16); h += Data("data".utf8); h += le32(dataBytes)
    return h
}
if let p = recordPath {
    FileManager.default.createFile(atPath: p, contents: wavHeader(0))
    wav = FileHandle(forWritingAtPath: p)
    wav?.seekToEndOfFile()
    log("recording to \(p)")
}
func finish(_ why: String) {
    if let w = wav {  // complete the sizes in the header
        w.seek(toFileOffset: 0); w.write(wavHeader(wavBytes)); w.closeFile()
        log(String(format: "recording saved, %.1f s", Double(wavBytes) / 2 / rate))
    }
    log("stopped: \(why)")
    exit(0)
}
var signalSources: [DispatchSourceSignal] = []
for sig in [SIGINT, SIGTERM] {
    signal(sig, SIG_IGN)
    let src = DispatchSource.makeSignalSource(signal: sig, queue: .main)
    src.setEventHandler { finish("signal") }
    src.resume()
    signalSources.append(src)
}

// ---------- WebSocket ----------
var req = URLRequest(url: URL(string: "ws://\(ip)/ws/audio")!)
let auth = Data("watch:\(pin)".utf8).base64EncodedString()
req.setValue("Basic \(auth)", forHTTPHeaderField: "Authorization")
let task = URLSession(configuration: .default).webSocketTask(with: req)
var frames = 0
var lastLevel = Date()

func play(_ d: Data) {
    let n = d.count / 2
    guard n > 0, let buf = AVAudioPCMBuffer(pcmFormat: format, frameCapacity: AVAudioFrameCount(n)) else { return }
    buf.frameLength = AVAudioFrameCount(n)
    var peak: Int16 = 0
    d.withUnsafeBytes { raw in
        let s = raw.bindMemory(to: Int16.self)
        let out = buf.floatChannelData![0]
        for i in 0..<n {
            let v = Int16(littleEndian: s[i])
            peak = max(peak, v == Int16.min ? Int16.max : abs(v))
            out[i] = tanhf(Float(v) / 32768 * gain)  // louder, soft-limited (no harsh clipping)
        }
    }
    player.scheduleBuffer(buf, completionHandler: nil)
    if let w = wav { w.write(d); wavBytes += UInt32(d.count) }
    frames += 1
    if frames == 1 { log("sound is coming in") }
    if Date().timeIntervalSince(lastLevel) > 10 {  // a level line now and then
        lastLevel = Date()
        log(String(format: "level %.0f %%", Double(peak) / 327.67))
    }
}

func receive() {
    task.receive { result in
        switch result {
        case .success(.data(let d)): play(d); receive()
        case .success(_): receive()
        case .failure(let e):
            DispatchQueue.main.async { finish(frames == 0 ? "could not connect (\(e.localizedDescription)) - wrong PIN, or live listening is off" : "the watch stopped streaming") }
        }
    }
}
log("connecting to \(ip) ...")
task.resume()
receive()
RunLoop.main.run()
