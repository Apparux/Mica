#if MICA_SELF_TEST
import AppKit
import Carbon
import MicaCore

@MainActor func checkS9B1() throws {
    let defaults = AppConfig.shared.defaults
    defaults.removeObject(forKey: "anno_shape_recognize")
    try requireAnnotation(defaults.object(forKey: "anno_shape_recognize") == nil, "shape default absent")
    try requireAnnotation(!AnnotationConfig.shared.recognizePenShapes &&
                          defaults.object(forKey: "anno_shape_recognize") == nil, "shape setting lazy default")

    func recognized(_ points: [POINT], as tool: Int32, _ name: String) throws {
        var shape = AnnoShape()
        let matched = points.withUnsafeBufferPointer {
            anno_recognize_stroke($0.baseAddress, Int32(points.count), 1, &shape)
        }
        try requireAnnotation(matched && shape.tool == tool, name)
    }
    try recognized([POINT(x: 2, y: 4), POINT(x: 35, y: 5), POINT(x: 72, y: 6), POINT(x: 110, y: 6)],
                   as: T_LINE, "straight line")
    try recognized([POINT(x: 10, y: 10), POINT(x: 110, y: 10), POINT(x: 110, y: 70),
                    POINT(x: 10, y: 70), POINT(x: 10, y: 10)], as: T_RECT, "rectangle")
    try recognized([POINT(x: 120, y: 60), POINT(x: 113, y: 75), POINT(x: 95, y: 86), POINT(x: 70, y: 90),
                    POINT(x: 45, y: 86), POINT(x: 27, y: 75), POINT(x: 20, y: 60), POINT(x: 27, y: 45),
                    POINT(x: 45, y: 34), POINT(x: 70, y: 30), POINT(x: 95, y: 34), POINT(x: 113, y: 45),
                    POINT(x: 120, y: 60)], as: T_ELLIPSE, "ellipse")
    var circle = AnnoShape()
    let circlePoints = [POINT(x: 110, y: 60), POINT(x: 107, y: 80), POINT(x: 90, y: 95), POINT(x: 70, y: 100),
                        POINT(x: 50, y: 95), POINT(x: 33, y: 80), POINT(x: 30, y: 60), POINT(x: 33, y: 40),
                        POINT(x: 50, y: 25), POINT(x: 70, y: 20), POINT(x: 90, y: 25), POINT(x: 107, y: 40),
                        POINT(x: 110, y: 60)]
    let circleMatched = circlePoints.withUnsafeBufferPointer {
        anno_recognize_stroke($0.baseAddress, Int32(circlePoints.count), 1, &circle)
    }
    try requireAnnotation(circleMatched && circle.tool == T_ELLIPSE &&
                          circle.pt.1.x - circle.pt.0.x == circle.pt.1.y - circle.pt.0.y, "inscribed circle")
    try recognized([POINT(x: 20, y: 80), POINT(x: 68, y: 20), POINT(x: 116, y: 80),
                    POINT(x: 20, y: 80)], as: T_PEN, "triangle")
    try recognized([POINT(x: 0, y: 0), POINT(x: 1000000000, y: 2000000000),
                    POINT(x: 2000000000, y: 0), POINT(x: 0, y: 0)], as: T_PEN, "large-coordinate triangle")
    try recognized([POINT(x: 10, y: 60), POINT(x: 100, y: 60), POINT(x: 74, y: 80),
                    POINT(x: 100, y: 60), POINT(x: 74, y: 40)], as: T_ARROW, "forward arrow")
    try recognized([POINT(x: 74, y: 40), POINT(x: 100, y: 60), POINT(x: 74, y: 80),
                    POINT(x: 100, y: 60), POINT(x: 10, y: 60)], as: T_ARROW, "reverse arrow")

    let line = [POINT(x: 0, y: 0), POINT(x: 100, y: 0)]
    let head = [POINT(x: 100, y: 0), POINT(x: 72, y: 20), POINT(x: 100, y: 0), POINT(x: 72, y: -20)]
    let arrow = line.withUnsafeBufferPointer { lineBuffer in
        head.withUnsafeBufferPointer { headBuffer in
            anno_matches_arrow_head(lineBuffer.baseAddress, Int32(line.count),
                                    headBuffer.baseAddress, Int32(head.count), 1)
        }
    }
    try requireAnnotation(arrow, "two-stroke arrow")
    let closedHead = [POINT(x: 100, y: 0), POINT(x: 72, y: 20), POINT(x: 72, y: 0),
                      POINT(x: 72, y: -20), POINT(x: 100, y: 0)]
    let closedArrow = line.withUnsafeBufferPointer { lineBuffer in
        closedHead.withUnsafeBufferPointer { headBuffer in
            anno_matches_arrow_head(lineBuffer.baseAddress, Int32(line.count),
                                    headBuffer.baseAddress, Int32(closedHead.count), 1)
        }
    }
    try requireAnnotation(closedArrow, "closed two-stroke arrow with base")

    let first = [UInt32(0xFF010203), 0xFF111213]
    let second = [UInt32(0xFF212223), 0xFF313233, 0xFF414243, 0xFF515253, 0xFF616263, 0xFF717273]
    let third = [UInt32(0xFF818283), 0xFF919293, 0xFFA1A2A3, 0xFFB1B2B3]
    let mergeValid = first.withUnsafeBufferPointer { firstBuffer in
        second.withUnsafeBufferPointer { secondBuffer in
            third.withUnsafeBufferPointer { thirdBuffer in
                var items = [
                    PinMergeItem(x: 20, y: 30, w: 1, h: 2, pixels: firstBuffer.baseAddress, offset_x: 0, offset_y: 0),
                    PinMergeItem(x: 10, y: 40, w: 2, h: 3, pixels: secondBuffer.baseAddress, offset_x: 0, offset_y: 0),
                    PinMergeItem(x: 10, y: 10, w: 2, h: 2, pixels: thirdBuffer.baseAddress, offset_x: 0, offset_y: 0),
                ]
                let itemCount = Int32(items.count)
                var width: Int32 = 0
                var height: Int32 = 0
                let arranged = items.withUnsafeMutableBufferPointer {
                    pin_merge_arrange($0.baseAddress, itemCount, PIN_MERGE_HORIZONTAL, &width, &height)
                }
                guard arranged && width == 5 && height == 3 else { return false }
                var output = [UInt32](repeating: 0, count: Int(width * height))
                let rendered = output.withUnsafeMutableBufferPointer { pixels in
                    items.withUnsafeBufferPointer {
                        pin_merge_render(pixels.baseAddress, width, height, $0.baseAddress, itemCount)
                    }
                }
                guard rendered else { return false }
                return output[0] == 0xFF818283 && output[2] == 0xFF212223 && output[4] == 0xFF010203 &&
                    output[14] == 0xFFFFFFFF
            }
        }
    }
    try requireAnnotation(mergeValid, "horizontal pin merge")
    var tooWide = [PinMergeItem(x: 0, y: 0, w: 32768, h: 1, pixels: nil, offset_x: 0, offset_y: 0),
                   PinMergeItem(x: 32768, y: 0, w: 32768, h: 1, pixels: nil, offset_x: 0, offset_y: 0)]
    let tooWideCount = Int32(tooWide.count)
    var width: Int32 = 0
    var height: Int32 = 0
    let widthOverflow = tooWide.withUnsafeMutableBufferPointer {
        pin_merge_arrange($0.baseAddress, tooWideCount, PIN_MERGE_HORIZONTAL, &width, &height)
    }
    try requireAnnotation(!widthOverflow, "pin merge width limit")
    var tooLargeItem = [PinMergeItem(x: 0, y: 0, w: 65536, h: 1, pixels: nil, offset_x: 0, offset_y: 0),
                        PinMergeItem(x: 0, y: 1, w: 1, h: 1, pixels: nil, offset_x: 0, offset_y: 0)]
    let tooLargeItemCount = Int32(tooLargeItem.count)
    let itemWidthOverflow = tooLargeItem.withUnsafeMutableBufferPointer {
        pin_merge_arrange($0.baseAddress, tooLargeItemCount, PIN_MERGE_VERTICAL, &width, &height)
    }
    try requireAnnotation(!itemWidthOverflow, "pin merge source dimension limit")
    var tooLarge = [PinMergeItem(x: 0, y: 0, w: 4097, h: 8192, pixels: nil, offset_x: 0, offset_y: 0),
                    PinMergeItem(x: 4097, y: 0, w: 4097, h: 8192, pixels: nil, offset_x: 0, offset_y: 0)]
    let tooLargeCount = Int32(tooLarge.count)
    let pixelOverflow = tooLarge.withUnsafeMutableBufferPointer {
        pin_merge_arrange($0.baseAddress, tooLargeCount, PIN_MERGE_HORIZONTAL, &width, &height)
    }
    var untouched: UInt32 = 0x12345678
    let renderOverflow = withUnsafeMutablePointer(to: &untouched) { pixels in
        tooLarge.withUnsafeBufferPointer {
            pin_merge_render(pixels, 8194, 8192, $0.baseAddress, tooLargeCount)
        }
    }
    try requireAnnotation(!pixelOverflow && !renderOverflow && untouched == 0x12345678,
                          "pin merge 64M pixel limit")

    let storedShapeSetting = defaults.object(forKey: "anno_shape_recognize")
    defaults.set(true, forKey: "anno_shape_recognize")
    guard let editor = AnnotationSession(baseImg: OwnedImg(width: 160, height: 120)!,
                                         colorSpace: CGColorSpace(name: CGColorSpace.sRGB)!, scale: 1,
                                         annotations: [], isPictureMode: false) else {
        throw AnnotationFailure(check: "creating shape recognition editor")
    }
    defer {
        editor.teardown()
        if let storedShapeSetting { defaults.set(storedShapeSetting, forKey: "anno_shape_recognize") }
        else { defaults.removeObject(forKey: "anno_shape_recognize") }
    }
    func drawStroke(_ points: [POINT], flags: NSEvent.ModifierFlags = []) {
        for (index, point) in points.enumerated() {
            let type: NSEvent.EventType = index == 0 ? .leftMouseDown :
                index == points.count - 1 ? .leftMouseUp : .leftMouseDragged
            let event = NSEvent.mouseEvent(with: type, location: .zero, modifierFlags: flags,
                                           timestamp: 0, windowNumber: 0, context: nil,
                                           eventNumber: index, clickCount: 1, pressure: 1)!
            editor.handle(event, at: CGPoint(x: CGFloat(point.x), y: CGFloat(point.y)))
        }
    }
    editor.selectTool(T_PEN)
    drawStroke([POINT(x: 10, y: 10), POINT(x: 40, y: 10), POINT(x: 70, y: 10), POINT(x: 100, y: 10)], flags: .option)
    try requireAnnotation(editor.history.annotations.count == 1 &&
                          editor.history.annotations[0].raw.tool == T_PEN, "Option bypass preserves freehand")
    editor.undo()
    editor.selectTool(T_LINE)
    drawStroke([POINT(x: 10, y: 60), POINT(x: 100, y: 60)])
    guard let lineItem = editor.history.annotations.last, let linePoints = lineItem.raw.pt else {
        throw AnnotationFailure(check: "two-stroke arrow base line")
    }
    let savedLine = [linePoints[0], linePoints[1]]
    editor.selectTool(T_PEN)
    drawStroke([POINT(x: 100, y: 60), POINT(x: 74, y: 80), POINT(x: 100, y: 60), POINT(x: 74, y: 40)])
    try requireAnnotation(editor.history.annotations.count == 1 && editor.history.annotations[0].raw.tool == T_ARROW,
                          "two-stroke arrow upgrades line")
    guard let upgraded = editor.history.annotations[0].raw.pt else {
        throw AnnotationFailure(check: "upgraded arrow points")
    }
    try requireAnnotation(upgraded[0].x == savedLine[0].x && upgraded[0].y == savedLine[0].y &&
                          upgraded[1].x == savedLine[1].x && upgraded[1].y == savedLine[1].y,
                          "arrow upgrade preserves line points")
    let commandZ = NSEvent.keyEvent(with: .keyDown, location: .zero, modifierFlags: [.command], timestamp: 0,
                                    windowNumber: 0, context: nil, characters: "z",
                                    charactersIgnoringModifiers: "z", isARepeat: false, keyCode: UInt16(kVK_ANSI_Z))!
    try requireAnnotation(editor.keyDown(commandZ) && editor.history.annotations.count == 1 &&
                          editor.history.annotations[0].raw.tool == T_LINE &&
                          editor.history.annotations[0].raw.pt[0].x == savedLine[0].x &&
                          editor.history.annotations[0].raw.pt[0].y == savedLine[0].y &&
                          editor.history.annotations[0].raw.pt[1].x == savedLine[1].x &&
                          editor.history.annotations[0].raw.pt[1].y == savedLine[1].y,
                          "one Cmd-Z restores exact line")

    let blank = [UInt32](repeating: 0xFFFFFFFF, count: 4)
    let textured = [UInt32(0xFF000000), 0xFFFFFFFF, 0xFF000000, 0xFFFFFFFF]
    let protects = blank.withUnsafeBufferPointer { patch in
        textured.withUnsafeBufferPointer {
            scroll_flat_patch(patch.baseAddress, 2, $0.baseAddress, 2, 2, 2)
        }
    }
    try requireAnnotation(protects, "flat patch preserves texture")
    print("S9B1 shared_shapes=8 arrow_merge=2 pin_merge=horizontal overflow=protected flat_patch=protected option_bypass=1 cmdz_line_restore=1 lazy_default=0")
}
#endif
