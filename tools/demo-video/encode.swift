// encode video <out.mp4>               raw 1920x1080 BGRA frames (30 fps) on stdin -> H.264 MP4
// encode mux <video.mp4> <audio.m4a> <out.mp4>   passthrough mux of the two

import AVFoundation
import CoreVideo
import Foundation

let args = CommandLine.arguments
let width = 1920, height = 1080
let fps: Int32 = 30

func fail(_ message: String) -> Never {
    FileHandle.standardError.write((message + "\n").data(using: .utf8)!)
    exit(1)
}

func encodeVideo(to path: String) {
    let url = URL(fileURLWithPath: path)
    try? FileManager.default.removeItem(at: url)
    guard let writer = try? AVAssetWriter(outputURL: url, fileType: .mp4) else { fail("cannot create writer") }

    let settings: [String: Any] = [
        AVVideoCodecKey: AVVideoCodecType.h264,
        AVVideoWidthKey: width,
        AVVideoHeightKey: height,
        AVVideoCompressionPropertiesKey: [
            AVVideoAverageBitRateKey: Int(ProcessInfo.processInfo.environment["SH_BITRATE"] ?? "") ?? 14_000_000,
            AVVideoProfileLevelKey: AVVideoProfileLevelH264HighAutoLevel,
            AVVideoMaxKeyFrameIntervalKey: 60,
        ],
    ]
    let input = AVAssetWriterInput(mediaType: .video, outputSettings: settings)
    input.expectsMediaDataInRealTime = false
    let adaptor = AVAssetWriterInputPixelBufferAdaptor(
        assetWriterInput: input,
        sourcePixelBufferAttributes: [
            kCVPixelBufferPixelFormatTypeKey as String: kCVPixelFormatType_32BGRA,
            kCVPixelBufferWidthKey as String: width,
            kCVPixelBufferHeightKey as String: height,
        ])
    writer.add(input)
    guard writer.startWriting() else { fail("startWriting: \(String(describing: writer.error))") }
    writer.startSession(atSourceTime: .zero)

    let rowBytes = width * 4
    let frameBytes = rowBytes * height
    let buffer = UnsafeMutablePointer<UInt8>.allocate(capacity: frameBytes)
    var frame: Int64 = 0

    while true {
        var got = 0
        while got < frameBytes {
            let n = fread(buffer + got, 1, frameBytes - got, stdin)
            if n == 0 { break }
            got += n
        }
        if got < frameBytes { break }

        while !input.isReadyForMoreMediaData { usleep(2000) }
        var pixelBuffer: CVPixelBuffer?
        CVPixelBufferPoolCreatePixelBuffer(nil, adaptor.pixelBufferPool!, &pixelBuffer)
        guard let pb = pixelBuffer else { fail("no pixel buffer") }
        CVPixelBufferLockBaseAddress(pb, [])
        let dest = CVPixelBufferGetBaseAddress(pb)!.assumingMemoryBound(to: UInt8.self)
        let destStride = CVPixelBufferGetBytesPerRow(pb)
        for y in 0..<height {
            memcpy(dest + y * destStride, buffer + y * rowBytes, rowBytes)
        }
        CVPixelBufferUnlockBaseAddress(pb, [])
        if !adaptor.append(pb, withPresentationTime: CMTime(value: frame, timescale: fps)) {
            fail("append failed: \(String(describing: writer.error))")
        }
        frame += 1
    }

    input.markAsFinished()
    let done = DispatchSemaphore(value: 0)
    writer.finishWriting { done.signal() }
    done.wait()
    if writer.status != .completed { fail("finish: \(String(describing: writer.error))") }
    print("wrote \(frame) frames to \(path)")
}

func mux(video: String, audio: String, out: String) {
    let videoAsset = AVURLAsset(url: URL(fileURLWithPath: video))
    let audioAsset = AVURLAsset(url: URL(fileURLWithPath: audio))
    guard let vt = videoAsset.tracks(withMediaType: .video).first,
          let at = audioAsset.tracks(withMediaType: .audio).first else { fail("missing track") }

    let composition = AVMutableComposition()
    let duration = videoAsset.duration
    let cv = composition.addMutableTrack(withMediaType: .video, preferredTrackID: kCMPersistentTrackID_Invalid)!
    let ca = composition.addMutableTrack(withMediaType: .audio, preferredTrackID: kCMPersistentTrackID_Invalid)!
    do {
        try cv.insertTimeRange(CMTimeRange(start: .zero, duration: duration), of: vt, at: .zero)
        try ca.insertTimeRange(CMTimeRange(start: .zero, duration: CMTimeMinimum(duration, audioAsset.duration)), of: at, at: .zero)
    } catch { fail("insert: \(error)") }

    let outURL = URL(fileURLWithPath: out)
    try? FileManager.default.removeItem(at: outURL)
    guard let export = AVAssetExportSession(asset: composition, presetName: AVAssetExportPresetPassthrough) else { fail("no export session") }
    export.outputURL = outURL
    export.outputFileType = .mp4
    let done = DispatchSemaphore(value: 0)
    export.exportAsynchronously { done.signal() }
    done.wait()
    if export.status != .completed { fail("export: \(String(describing: export.error))") }
    print("wrote \(out)")
}

switch args.count > 1 ? args[1] : "" {
case "video" where args.count == 3: encodeVideo(to: args[2])
case "mux" where args.count == 5: mux(video: args[2], audio: args[3], out: args[4])
default: fail("usage: encode video <out.mp4> | encode mux <video.mp4> <audio.m4a> <out.mp4>")
}
