import MicaCore

final class AnnotationHistory {
    private(set) var annotations: [OwnedAnno]
    private var undone = [OwnedAnno]()

    init(_ initial: [OwnedAnno]) {
        annotations = initial.map { $0.clone() }
    }

    var canUndo: Bool { !annotations.isEmpty }
    var canRedo: Bool { !undone.isEmpty }

    func add(_ annotation: OwnedAnno) {
        annotations.append(annotation)
        undone.removeAll()
    }

    func undo() {
        if let last = annotations.popLast() { undone.append(last) }
    }

    func redo() {
        if let last = undone.popLast() { annotations.append(last) }
    }
}
