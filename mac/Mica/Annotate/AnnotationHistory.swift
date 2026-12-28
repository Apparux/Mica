import CoreGraphics
import MicaCore

final class AnnotationHistory {
    private enum Operation {
        case add(Int)
        case addBatch([OwnedAnno])
        case deleteBatch(Int, [OwnedAnno])
        case delete(Int, OwnedAnno)
        case deleteRenumber(Int, OwnedAnno)
        case restoreRenumber(Int)
        case edit(Int, OwnedAnno)
        case selection(CGRect)
    }

    private(set) var annotations = [OwnedAnno]()
    private var done = [Operation]()
    private var undone = [Operation]()
    private var nudging: Int?
    private var selectionStart: CGRect?
    private(set) var selection: CGRect

    init?(_ initial: [OwnedAnno], selection: CGRect) {
        self.selection = selection
        for item in initial {
            guard let copy = item.clone() else { return nil }
            add(copy)
        }
    }

    var canUndo: Bool { !done.isEmpty }
    var canRedo: Bool { !undone.isEmpty }

    private func record(_ step: Operation) {
        endNudge()
        done.append(step)
        undone.removeAll()
    }

    func add(_ annotation: OwnedAnno) {
        record(.add(annotations.count))
        annotations.append(annotation)
    }

    func addBatch(_ items: [OwnedAnno]) {
        record(.addBatch(items))
        annotations.append(contentsOf: items)
    }

    func delete(_ index: Int) {
        let item = annotations.remove(at: index)
        let number = item.number
        if item.raw.tool == T_NUMBER,
           !annotations.contains(where: { $0.raw.tool == T_NUMBER && $0.number == number }),
           annotations.contains(where: { $0.raw.tool == T_NUMBER && $0.number > number }) {
            shiftNumbers(from: number + 1, by: -1)
            record(.deleteRenumber(index, item))
            return
        }
        record(.delete(index, item))
    }

    private func shiftNumbers(from number: Int32, by delta: Int32) {
        for item in annotations where item.raw.tool == T_NUMBER && item.number >= number {
            item.number += delta
        }
    }

    func edit(_ index: Int, original: OwnedAnno) {
        record(.edit(index, original))
    }

    func replace(_ index: Int, with item: OwnedAnno) {
        edit(index, original: annotations[index])
        annotations[index] = item
    }

    func beginNudge(_ index: Int) -> Bool {
        if nudging == index { return true }
        guard let original = annotations[index].clone() else { return false }
        edit(index, original: original)
        nudging = index
        return true
    }

    func endNudge() { nudging = nil }

    func setSelection(_ rect: CGRect, final: Bool, recordChange: Bool = true) {
        if selectionStart == nil { selectionStart = selection }
        selection = rect
        guard final else { return }
        if recordChange, !annotations.isEmpty, let start = selectionStart, start != rect {
            record(.selection(start))
        }
        selectionStart = nil
    }

    // Store the inverse operation. Only a removed item or the other version of an edit owns points.
    private func apply(_ step: Operation) -> Operation {
        endNudge()
        switch step {
        case .add(let index):
            return .delete(index, annotations.remove(at: index))
        case .addBatch(let items):
            let start = annotations.count - items.count
            let removed = Array(annotations[start...])
            annotations.removeLast(items.count)
            return .deleteBatch(start, removed)
        case .deleteBatch(let index, let items):
            annotations.insert(contentsOf: items, at: index)
            return .addBatch(items)
        case .delete(let index, let item):
            annotations.insert(item, at: index)
            return .add(index)
        case .deleteRenumber(let index, let item):
            shiftNumbers(from: item.number, by: 1)
            annotations.insert(item, at: index)
            return .restoreRenumber(index)
        case .restoreRenumber(let index):
            let item = annotations.remove(at: index)
            shiftNumbers(from: item.number + 1, by: -1)
            return .deleteRenumber(index, item)
        case .edit(let index, var snapshot):
            swap(&annotations[index], &snapshot)
            return .edit(index, snapshot)
        case .selection(var rect):
            swap(&selection, &rect)
            return .selection(rect)
        }
    }

    func undo() {
        if let step = done.popLast() { undone.append(apply(step)) }
    }

    func redo() {
        if let step = undone.popLast() { done.append(apply(step)) }
    }
}
