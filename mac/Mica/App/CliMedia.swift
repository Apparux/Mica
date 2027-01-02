import AppKit
import MicaCore

@MainActor struct CliTarget {
    let area: CGRect
    let geometry: DisplayGeometry
    let screens: [DisplaySnapshot]

    init(_ cmd: CliCommand) async throws {
        let displays = NSScreen.screens
        guard let primary = displays.first else { throw CliReply.error(.failure,"no_monitors","No displays") }
        let layout = DisplayGeometry(screens: displays)
        let desktop = displays.reduce(CGRect.null) { $0.union(layout.toQuartz($1.frame)) }
        geometry = layout
        switch (cmd["window"],cmd.has("rect"),cmd.has("monitor")) {
        case (let query?,_,_):
            let id = query.lowercased().hasPrefix("0x") ? UInt32(query.dropFirst(2),radix:16) : UInt32(query)
            let match = CliEntry.windows().first { window in
                if query == "active" { return window.active }
                if let id { return window.id == id }
                return window.matches(query)
            }
            guard let match else { throw CliReply.error(.failure,"window_not_found","Window unavailable") }
            area = match.frame.intersection(desktop)
        case (_,true,_):
            let box = try cmd.coordinates("rect", count:4)
            guard box[2] > 0, box[3] > 0 else { throw CliReply.usage }
            area = CGRect(x:box[0],y:box[1],width:box[2],height:box[3])
        case (_,_,true):
            let index = try cmd.number("monitor",1...displays.count,default:1)
            area = layout.toQuartz(displays[index-1].frame)
        default: area = desktop
        }
        guard desktop.contains(area), !area.isEmpty else { throw CliReply.usage }
        let region = area
        let selected = displays.filter { layout.toQuartz($0.frame).intersects(region) }
        guard let first = selected.first else { throw CliReply.usage }
        var snapshots = [DisplaySnapshot]()
        let interval = ScreenCapturer.poster.beginInterval("HotkeyToFreeze")
        try await ScreenCapturer().capture(interval: interval, geometry: layout, screens: selected,
                                           cursor: selected.contains(primary) ? primary : first,
                                           hdrOutput: cmd.name == "capture" && (cmd.has("hdr") || AppConfig.shared.hdrOutput),
                                           present: { snapshots.append($0) }, candidates: { _ in })
        screens = snapshots
    }

    func scroll(_ cmd: CliCommand) async throws -> CliReply {
        let steps = try cmd.number("steps",1...500,default:50)
        let wheel = try cmd.number("wheel",-50...50,default:-3)
        let delay = try cmd.number("delay",50...5000,default:400)
        let across = cmd.has("horizontal")
        let maxHeight = try cmd.number("max-height",64...32000,default:32000)
        let maxWidth = try cmd.number("max-width",16...16384,default:16384)
        let longest = across ? maxWidth : maxHeight
        let thickest = across ? maxHeight : maxWidth
        let deadline = ContinuousClock.now + .seconds(try cmd.number("timeout",1...300,default:60))
        let at = cmd.has("scroll-at") ? try cmd.coordinates("scroll-at") : [Int(area.midX),Int(area.midY)]
        let point = CGPoint(x:at[0],y:at[1])
        let windows = ScreenCapturer.windowCandidates()
        guard area.contains(point), wheel != 0,
              let request = ScrollCaptureRequest(selection:area,screens:screens,windows:windows,geometry:geometry,hand:point),
              request.selection.contains(point) else { throw CliReply.usage }
        let changed = CliReply.error(.failure,"scroll_target_changed","Scroll target changed")
        guard let window = windows.first(where: { $0.quartzBounds.contains(point) }),
              let screen = NSScreen.screens.first(where: { $0.displayID == request.displayID }) else { throw changed }
        guard let cursor = CGEvent(source:nil)?.location,
              let cursorWindow = windows.first(where: { $0.quartzBounds.contains(cursor) }),
              cursorWindow.windowID == window.windowID else {
            throw CliReply.error(.failure,"scroll_input_failed","Move the pointer into the visible target window")
        }
        let engine = ScrollStitchEngine(request:request,work:request.display,bar:.zero,windows:{ ScreenCapturer.windowCandidates() })
        try ScrollQueue.shared.sync { try engine.open(sideways:across) }
        defer { ScrollQueue.shared.sync { engine.release() } }
        let source = request.quartz(engine.source)
        var previous: Int32 = 0
        var stalled = 0
        var done = 0
        var reason = "max_steps"
        let capturer = ScreenCapturer()
        for index in 0...steps {
            let current = ScreenCapturer.windowCandidates().first { $0.quartzBounds.contains(point) }
            guard current?.windowID == window.windowID, current?.quartzBounds == window.quartzBounds else { throw changed }
            if index > 0 {
                guard PermissionState.accessibilityGranted,
                      let event = CGEvent(scrollWheelEvent2Source:nil,units:.line,wheelCount:2,
                                          wheel1:across ? 0 : Int32(wheel),wheel2:across ? Int32(wheel) : 0, wheel3:0)
                else { throw CliReply.error(.failure,"scroll_input_failed","Cannot send scroll event") }
                event.location = point
                event.post(tap: .cghidEventTap)
                try await Task.sleep(for:.milliseconds(delay))
            }
            var picture: CGImage?
            let interval = ScreenCapturer.poster.beginInterval("HotkeyToFreeze")
            try await capturer.capture(interval:interval,geometry:geometry,screens:[screen],cursor:screen,present:{
                picture = $0.cgImage.cropping(to:$0.pixels(source).rect)
            },candidates:{ _ in })
            guard let picture, let frame = MicaSurface.copyToOwnedImg(picture) else { throw changed }
            let (pos,rows) = try ScrollQueue.shared.sync { () throws -> (Int32,Int32) in
                _ = engine.ingest(frame.img.raw.px,width:picture.width,height:picture.height,pitch:picture.width*4)
                guard !scroll_state.lost else { throw CliReply.error(.failure,"scroll_lost","Lost scroll alignment") }
                return (scroll_state.pos,scroll_state.rows)
            }
            done = index
            stalled = index > 0 && pos == previous ? stalled + 1 : 0
            previous = pos
            if stalled >= 3 { reason = across ? "right_reached" : "bottom_reached"; break }
            if rows >= longest { reason = across ? "max_width" : "max_height"; break }
            if ContinuousClock.now >= deadline { reason = "timeout"; break }
        }
        let picture = ScrollQueue.shared.sync { scroll_state.rows > scroll_state.h ? engine.picture(detach:true) : nil }
        guard let full = picture?.image(space:request.colorSpace) else {
            throw CliReply.error(.failure,"scroll_no_progress","No scroll progress")
        }
        let bounds = CGRect(x:0,y:0,width:across ? min(longest,full.width) : full.width,
                            height:!across ? min(longest,full.height) : full.height)
        guard let crop = full.cropping(to:bounds) else { throw CocoaError(.fileReadTooLarge) }
        let image = try cmd.scaled(crop,maximumHeight:across ? thickest : nil)
        let url = cmd.destination()
        try CliCommand.save(image, at:url)
        return CliReply(["path":url.path,"width":image.width,"height":image.height,"steps":done,"stop_reason":reason,"lost":false],text:url.path)
    }
}

@MainActor final class CliRecording {
    let engine: RecordCaptureEngine
    let request: RecordRequest
    let config: RecordConfig
    let synchronous: Bool
    var monitor: Any?
    var stopping = false

    init(_ cmd: CliCommand, request: RecordRequest, config: RecordConfig) async throws {
        self.request = request
        self.config = config
        synchronous = cmd.has("duration")
        engine = try await RecordCaptureEngine.launch(request: request, config: config,
                                                        url: cmd.destination(request.format.rawValue)) {
            try await $0.start()
        }
    }

    func reply(_ result: RecordResult? = nil) -> CliReply {
        let milliseconds = Int((result?.duration ?? engine.duration)*1000)
        let data: [String:Any] = ["mode":synchronous ? "sync" : "async","state":result == nil ? "recording" : "stopped",
            "file":engine.url.path,"format":request.format.rawValue,"hdr":engine.isHDR,"fps":config.fps,"audio":config.audio != .off,
            "width":request.width,"height":request.height,"pid":getpid(),"elapsed_ms":milliseconds,
            "duration_ms":milliseconds,"size_bytes":result?.bytes ?? 0]
        return CliReply(data,text:engine.url.path)
    }
}

extension AppDelegate {
    func beginCliRecording(_ cmd: CliCommand, target: CliTarget) async throws -> CliReply {
        let duration = try cmd.number("duration",1...300,default:0)
        guard cmd.count("duration","start") == 1, cmd.count("cursor","no-cursor") <= 1,
              let format = RecordFormat(rawValue:cmd["format"] ?? "mp4"),
              let audio = RecordAudioMode(rawValue:cmd["audio"] == "sys" ? "system" : cmd["audio"] ?? "off"),
              format != .gif || (audio == .off && !cmd.has("hdr")),
              let request = RecordRequest(format:format,selection:target.area,screens:target.screens,geometry:target.geometry) else { throw CliReply.usage }
        let rate = try cmd.number("fps",5...60,default:format == .gif ? 15 : 30)
        let config = RecordConfig(fps:rate,gifFPS:rate,countdown:0,cursor:!cmd.has("no-cursor"),clickFX:cmd.has("click-fx"),audio:audio,
                                  hdr: cmd.has("hdr") || RecordConfig.current.hdr)
        if audio.microphone && PermissionState.microphoneStatus != .authorized {
            throw CliReply.error(.failure,"microphone","Microphone access required")
        }
        let recording = try await CliRecording(cmd,request:request,config:config)
        recording.engine.onInterrupt = { [weak self, weak recording] in
            guard let self, self.cliRecording === recording else { return }
            Task { _ = try? await self.endCliRecording() }
        }
        cliRecording = recording
        if !recording.engine.isHDR && config.clickFX && config.cursor {
            recording.monitor = NSEvent.addGlobalMonitorForEvents(matching:[.leftMouseDown,.rightMouseDown]) { [weak recording] event in
                if let position = event.cgEvent?.location { recording?.engine.click(position,right:event.type == .rightMouseDown) }
            }
        }
        if !recording.synchronous { return recording.reply() }
        try await Task.sleep(for:.seconds(duration))
        return try await endCliRecording()
    }

    func endCliRecording() async throws -> CliReply {
        guard let recording = cliRecording, !recording.stopping else { throw CliReply.error(.nothing,"no_recording","No recording") }
        recording.stopping = true
        defer { cliRecording = nil }
        if let monitor = recording.monitor { NSEvent.removeMonitor(monitor) }
        guard let result = try await recording.engine.finish(save:true,at:RecordCaptureEngine.now) else { throw CliReply.cancelled }
        return recording.reply(result)
    }
}
