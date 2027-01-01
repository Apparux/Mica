#if MICA_SELF_TEST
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
    let blank = [UInt32](repeating: 0xFFFFFFFF, count: 4)
    let textured = [UInt32(0xFF000000), 0xFFFFFFFF, 0xFF000000, 0xFFFFFFFF]
    let protects = blank.withUnsafeBufferPointer { patch in
        textured.withUnsafeBufferPointer {
            scroll_flat_patch(patch.baseAddress, 2, $0.baseAddress, 2, 2, 2)
        }
    }
    try requireAnnotation(protects, "flat patch preserves texture")
    defaults.removeObject(forKey: "anno_shape_recognize")
    print("S9B1 shared_shapes=7 arrow_merge=1 pin_merge=horizontal flat_patch=protected lazy_default=0")
}
#endif
