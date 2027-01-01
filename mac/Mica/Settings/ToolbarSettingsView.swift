import AppKit
import Carbon

final class ToolbarSettingsView: SettingsPage, NSTableViewDataSource, NSTableViewDelegate {
    private final class ItemTable: NSTableView {
        override var canBecomeKeyView: Bool { !isHiddenOrHasHiddenAncestor }

        override func keyDown(with event: NSEvent) {
            let code = Int(event.keyCode)
            if event.modifierFlags.contains(.option), code == kVK_UpArrow || code == kVK_DownArrow {
                (delegate as? ToolbarSettingsView)?.move(selectedRow, to: selectedRow + (code == kVK_UpArrow ? -1 : 1))
                return
            }
            if code == kVK_Tab {
                event.modifierFlags.contains(.shift) ? window?.selectPreviousKeyView(self) : window?.selectNextKeyView(self)
                return
            }
            super.keyDown(with: event)
        }
    }

    var onRecording: ((Bool) -> Void)?
    private static let dragType = NSPasteboard.PasteboardType("io.github.dark-hxx.Mica.toolbar-item")
    private var layoutConfig = ToolbarConfig(defaults: AppConfig.shared.defaults)
    private lazy var snapshot = layoutConfig.snapshot()
    private var items: [ToolbarItem] { layoutConfig.tools + layoutConfig.actions }
    private var selected: ToolbarItem { items[table.selectedRow] }
    let table: NSTableView = ItemTable()
    let preview = NSStackView()
    private var previewIcons = [ToolbarItem: NSImage]()
    private lazy var fold = option(title("P_TOOL_FOLD"), action: #selector(toggleFold))
    private lazy var placement = popup([], selected: -1, action: #selector(place))
    private let hint = NSTextField(wrappingLabelWithString: "")
    private lazy var recorder = HotkeyRecorderControl(label: title("P_TOOL_KEY_EDIT")) { [weak self] key in
        self?.assign(key) == true
    }

    override init() {
        super.init()
        spacing = 10
        preview.spacing = 1
        preview.distribution = .fillEqually
        preview.widthAnchor.constraint(equalToConstant: rowWidth).isActive = true
        preview.heightAnchor.constraint(equalToConstant: 28).isActive = true
        preview.setAccessibilityLabel(title("P_TOOL_PREVIEW"))
        addArrangedSubview(preview)
        addArrangedSubview(fold)
        table.headerView = nil
        table.style = .fullWidth
        table.rowHeight = 28
        table.intercellSpacing = .zero
        table.allowsEmptySelection = false
        table.setAccessibilityLabel(title("P_TOOLBAR"))
        let column = NSTableColumn(identifier: NSUserInterfaceItemIdentifier("toolbar"))
        column.resizingMask = .autoresizingMask
        table.addTableColumn(column)
        table.dataSource = self
        table.delegate = self
        table.registerForDraggedTypes([Self.dragType])
        table.setDraggingSourceOperationMask(.move, forLocal: true)
        let scroll = NSScrollView()
        scroll.hasVerticalScroller = true
        scroll.documentView = table
        scroll.widthAnchor.constraint(equalToConstant: rowWidth).isActive = true
        scroll.heightAnchor.constraint(equalToConstant: 280).isActive = true
        addArrangedSubview(scroll)
        recorder.onRecording = { [weak self] active in
            self?.onRecording?(active)
            if !active { self?.updateSelection() }
        }
        row(recorder, placement)
        hint.font = .systemFont(ofSize: 12)
        hint.preferredMaxLayoutWidth = rowWidth
        hint.widthAnchor.constraint(equalToConstant: rowWidth).isActive = true
        addArrangedSubview(hint)
        reload(row: 0)
    }

    required init?(coder: NSCoder) { fatalError() }

    private func placementTitle(_ item: ToolbarItem) -> String {
        if layoutConfig.disabled.contains(item) { return title("P_TOOL_OFF") }
        if !layoutConfig.fold { return title("P_TOOL_SHOW") }
        return title(layoutConfig.folded.contains(item) ? "P_TOOL_MORE" : "P_TOOL_BAR")
    }

    private func reload(row: Int) {
        snapshot = layoutConfig.snapshot()
        fold.state = layoutConfig.fold ? .on : .off
        for view in preview.arrangedSubviews { view.removeFromSuperview() }
        previewIcons.removeAll(keepingCapacity: true)
        for item in snapshot.main {
            let icon = item.image(scale: window?.backingScaleFactor ?? 2)
            previewIcons[item] = icon
            let button = NSButton(image: icon, target: self, action: #selector(locate))
            button.isBordered = false
            button.refusesFirstResponder = true
            button.tag = item.tag
            button.setAccessibilityLabel(item.title)
            button.toolTip = snapshot.tip(item)
            button.isEnabled = item != .undo && item != .redo
            preview.addArrangedSubview(button)
        }
        let choices = layoutConfig.fold ? ["P_TOOL_BAR", "P_TOOL_MORE", "P_TOOL_OFF"] : ["P_TOOL_SHOW", "P_TOOL_OFF"]
        placement.removeAllItems()
        placement.addItems(withTitles: choices.map(title))
        table.reloadData()
        table.selectRowIndexes(IndexSet(integer: row), byExtendingSelection: false)
        table.scrollRowToVisible(row)
        updateSelection()
    }

    @objc private func locate(_ button: NSButton) {
        let item = button.tag == ToolbarItem.more.tag ? snapshot.more.first { $0 != .redo } :
            items.first { $0.tag == button.tag }
        guard let item, let row = items.firstIndex(of: item) else { return }
        table.selectRowIndexes(IndexSet(integer: row), byExtendingSelection: false)
        table.scrollRowToVisible(row)
        window?.makeFirstResponder(table)
    }

    func numberOfRows(in tableView: NSTableView) -> Int { items.count }

    func tableView(_ tableView: NSTableView, viewFor tableColumn: NSTableColumn?, row: Int) -> NSView? {
        let item = items[row]
        let icon = NSImageView(image: previewIcons[item] ?? item.image(scale: window?.backingScaleFactor ?? 2))
        let label = NSTextField(labelWithString: item.title)
        let key = NSTextField(labelWithString: snapshot.shortcut(item))
        let state = NSTextField(labelWithString: placementTitle(item))
        let line = NSStackView(views: [icon, label, NSView(), key, state])
        line.alignment = .centerY
        line.edgeInsets = NSEdgeInsets(top: 0, left: 8, bottom: 0, right: 10)
        state.alignment = .right
        state.widthAnchor.constraint(equalToConstant: 88).isActive = true
        line.setAccessibilityLabel([item.title, key.stringValue, state.stringValue].joined(separator: " "))
        return line
    }

    func tableViewSelectionDidChange(_ notification: Notification) {
        if table.selectedRow >= 0 { updateSelection() }
    }

    private func updateSelection() {
        let item = selected
        recorder.isEnabled = !item.fixedKey
        recorder.refresh(snapshot.shortcut(item))
        recorder.setAccessibilityLabel(item.title + " " + title("P_TOOL_KEY_EDIT"))
        placement.setAccessibilityLabel(item.title)
        placement.selectItem(withTitle: placementTitle(item))
        hint.textColor = .secondaryLabelColor
        hint.stringValue = title("MAC_TOOL_HINT")
    }

    private func save() {
        layoutConfig.save(to: config.defaults)
        reload(row: table.selectedRow)
    }

    @objc private func toggleFold() {
        layoutConfig.fold = fold.state == .on
        save()
    }

    @objc private func place() {
        let item = selected
        layoutConfig.disabled.remove(item)
        if placement.title == title("P_TOOL_OFF") { layoutConfig.disabled.insert(item) }
        if placement.title == title("P_TOOL_MORE") { layoutConfig.folded.insert(item) }
        if placement.title == title("P_TOOL_BAR") { layoutConfig.folded.remove(item) }
        save()
    }

    private func assign(_ key: HotkeyBinding?) -> Bool {
        let item = selected
        if let key, !key.isUnset {
            if ToolbarConfig.reserved.contains(key) {
                hint.stringValue = title("P_TOOL_KEY_RESERVED")
                hint.textColor = .systemRed
                return false
            }
            if let other = items.first(where: {
                $0 != item && (layoutConfig.custom[$0] ?? $0.defaultKey) == key
            }) {
                hint.stringValue = L10n.format("P_TOOL_KEY_CONFLICT", other.title)
                hint.textColor = .systemRed
                return false
            }
        }
        layoutConfig.custom[item] = key
        save()
        return true
    }

    func tableView(_ tableView: NSTableView, pasteboardWriterForRow row: Int) -> NSPasteboardWriting? {
        let data = NSPasteboardItem()
        data.setString(String(row), forType: Self.dragType)
        return data
    }

    func tableView(_ tableView: NSTableView, validateDrop info: NSDraggingInfo, proposedRow row: Int,
                   proposedDropOperation operation: NSTableView.DropOperation) -> NSDragOperation {
        guard info.draggingSource as? NSTableView === table, operation == .above,
              let raw = info.draggingPasteboard.string(forType: Self.dragType), let from = Int(raw) else { return [] }
        let section = layoutConfig.tools.count
        return (from < section ? row <= section : row >= section) ? .move : []
    }

    func tableView(_ tableView: NSTableView, acceptDrop info: NSDraggingInfo, row: Int,
                   dropOperation: NSTableView.DropOperation) -> Bool {
        guard let raw = info.draggingPasteboard.string(forType: Self.dragType), let from = Int(raw) else { return false }
        move(from, to: row > from ? row - 1 : row)
        return true
    }

    private func move(_ from: Int, to row: Int) {
        guard items.indices.contains(row), row != from else { return }
        let count = layoutConfig.tools.count
        guard (from < count) == (row < count) else { return }
        if from < count {
            let tool = layoutConfig.tools.remove(at: from)
            layoutConfig.tools.insert(tool, at: row)
        }
        if from >= count {
            let action = layoutConfig.actions.remove(at: from - count)
            layoutConfig.actions.insert(action, at: row - count)
        }
        layoutConfig.save(to: config.defaults)
        reload(row: row)
    }

    override func resetPage() {
        layoutConfig = ToolbarConfig()
        save()
    }
}
