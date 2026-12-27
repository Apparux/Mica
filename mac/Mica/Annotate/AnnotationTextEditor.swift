import AppKit
import CoreText
import MicaCore

final class AnnotationTextEditor: NSTextView, NSLayoutManagerDelegate {
    let item: OwnedAnno
    let index: Int?
    private let scale: CGFloat
    private let space: NSColorSpace
    private let storage: NSTextStorage
    private var baseline: CGFloat = 0
    private let inlineUndo = UndoManager()
    override var undoManager: UndoManager? { inlineUndo }
    weak var session: AnnotationSession?
    var isBlank: Bool { string.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty }

    init(item: OwnedAnno, index: Int?, session: AnnotationSession) {
        self.item = item
        self.index = index
        self.session = session
        scale = session.scale
        space = NSColorSpace(cgColorSpace: session.colorSpace)!
        storage = NSTextStorage()
        let manager = NSLayoutManager()
        let container = NSTextContainer(containerSize: CGSize(width: CGFloat.greatestFiniteMagnitude,
                                                             height: CGFloat.greatestFiniteMagnitude))
        storage.addLayoutManager(manager)
        manager.addTextContainer(container)
        super.init(frame: .zero, textContainer: container)
        manager.delegate = self
        manager.usesFontLeading = false
        manager.usesDefaultHyphenation = false
        isRichText = false
        importsGraphics = false
        drawsBackground = false
        textContainerInset = .zero
        container.lineFragmentPadding = 0
        container.widthTracksTextView = false
        container.heightTracksTextView = false
        isHorizontallyResizable = false
        isVerticallyResizable = false
        isAutomaticQuoteSubstitutionEnabled = false
        isAutomaticDashSubstitutionEnabled = false
        isAutomaticSpellingCorrectionEnabled = false
        isAutomaticTextReplacementEnabled = false
        isContinuousSpellCheckingEnabled = false
        allowsUndo = true
        string = item.text
        setSelectedRange(NSRange(location: storage.length, length: 0))
        applyStyle()
    }

    required init?(coder: NSCoder) { fatalError() }

    func focus() {
        window?.makeKey()
        window?.makeFirstResponder(self)
        inputContext?.invalidateCharacterCoordinates()
    }

    override func draw(_ dirtyRect: NSRect) {
        let context = NSGraphicsContext.current!.cgContext
        context.saveGState()
        context.setAllowsFontSmoothing(false)
        context.setAllowsFontSubpixelQuantization(false)
        super.draw(dirtyRect)
        context.restoreGState()
    }

    func applyStyle() {
        let layout = AnnotationTextRenderer(item)
        baseline = layout.ascentPx / scale
        let paragraph = NSMutableParagraphStyle()
        paragraph.minimumLineHeight = layout.lineHeightPx / scale
        paragraph.maximumLineHeight = paragraph.minimumLineHeight
        paragraph.lineBreakMode = .byClipping
        let font = CTFontCreateCopyWithAttributes(layout.font, CTFontGetSize(layout.font) / scale, nil, nil)
        let channels = [16, 8, 0].map { CGFloat((layout.color >> $0) & 255) / 255 }
        let ink = NSColor(colorSpace: space, components: channels + [1], count: 4)
        let attributes: [NSAttributedString.Key: Any] = [
            .font: font, .foregroundColor: ink, .paragraphStyle: paragraph,
            .underlineStyle: item.textStyle & OwnedAnno.underline == 0 ? 0 : NSUnderlineStyle.single.rawValue
        ]
        defaultParagraphStyle = paragraph
        storage.setAttributes(attributes, range: NSRange(location: 0, length: storage.length))
        typingAttributes = attributes
        insertionPointColor = ink
        resize(layout)
    }

    private func resize(_ layout: AnnotationTextRenderer) {
        setFrameSize(CGSize(width: max(12, layout.widthPx / scale + 2), height: layout.heightPx / scale))
        inputContext?.invalidateCharacterCoordinates()
    }

    func layoutManager(_ layoutManager: NSLayoutManager, shouldSetLineFragmentRect lineFragmentRect: UnsafeMutablePointer<NSRect>,
                       lineFragmentUsedRect: UnsafeMutablePointer<NSRect>, baselineOffset: UnsafeMutablePointer<CGFloat>,
                       in textContainer: NSTextContainer, forGlyphRange glyphRange: NSRange) -> Bool {
        baselineOffset.pointee = baseline
        return true
    }

    override func didChangeText() {
        super.didChangeText()
        guard item.setText(string) else { return }
        resize(AnnotationTextRenderer(item))
        session?.updateTextPreview()
    }

    override func firstRect(forCharacterRange range: NSRange, actualRange: NSRangePointer?) -> NSRect {
        let caret = hasMarkedText() ? selectedRange() : range
        return super.firstRect(forCharacterRange: caret, actualRange: actualRange)
    }

    override func cancelOperation(_ sender: Any?) {
        if hasMarkedText() {
            let marked = markedRange()
            inputContext?.discardMarkedText()
            insertText("", replacementRange: marked)
            return
        }
        session?.commitTextEdit()
    }

    override func scrollWheel(with event: NSEvent) {
        session?.toolbar.properties?.scrollWheel(with: event)
    }
}
