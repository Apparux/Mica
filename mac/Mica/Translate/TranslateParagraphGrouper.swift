import Foundation

struct TranslateParagraphGrouper: ParagraphGrouper {
    func group(_ lines: [TranslateOcrLine]) throws -> [TranslateParagraph] {
        guard lines.count <= 256 else { throw TranslateErrorCode.paragraph }
        let entries = lines.enumerated().filter { !$0.element.text.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty }
        guard !entries.isEmpty else { return [] }

        if entries.contains(where: { !$0.element.angle.isFinite || abs($0.element.angle) > 0.06 ||
            $0.element.bounds.isEmpty || $0.element.bounds.height > $0.element.bounds.width * 1.8 }) {
            return entries.map { paragraph([$0]) }
        }

        let heights = entries.map { $0.element.bounds.height }.sorted()
        let medianHeight = max(1, heights[heights.count / 2])
        if hasTabularRows(entries, tolerance: medianHeight * 0.7) {
            return entries.map { paragraph([$0]) }
        }

        let left = entries.map { $0.element.bounds.minX }.min()!
        let right = entries.map { $0.element.bounds.maxX }.max()!
        let columnGap = max(medianHeight * 2.5, (right - left) * 0.07)
        var columns = [[(offset: Int, element: TranslateOcrLine)]]()
        for entry in entries.sorted(by: { $0.element.bounds.minX < $1.element.bounds.minX }) {
            if let last = columns.indices.last,
               entry.element.bounds.minX - (columns[last].map { $0.element.bounds.maxX }.max() ?? 0) <= columnGap {
                columns[last].append(entry)
                continue
            }
            columns.append([entry])
        }

        var result = [TranslateParagraph]()
        for column in columns {
            let ordered = column.sorted { $0.element.bounds.midY < $1.element.bounds.midY }
            let spacing = zip(ordered, ordered.dropFirst()).map { $1.element.bounds.midY - $0.element.bounds.midY }
            if spacing.contains(where: { $0 < medianHeight * 0.55 }) {
                return entries.map { paragraph([$0]) }
            }
            // Consistent baselines distinguish loose column leading from a paragraph break.
            let regularColumn = columns.count > 1 && spacing.count >= 2 &&
                spacing.max()! - spacing.min()! <= medianHeight * 0.5 && spacing.max()! <= medianHeight * 3.5
            var current = [(offset: Int, element: TranslateOcrLine)]()
            for entry in ordered {
                guard let previous = current.last else {
                    current.append(entry)
                    continue
                }
                let above = previous.element.bounds
                let below = entry.element.bounds
                let height = min(above.height, below.height)
                let aligned = abs(below.minX - above.minX) <= height * 1.4 ||
                    abs(below.midX - above.midX) <= height * 0.85
                if !aligned || (!regularColumn && below.minY - above.maxY > height * 1.75) ||
                    max(above.height, below.height) > height * 1.65 {
                    result.append(paragraph(current))
                    current = [entry]
                    continue
                }
                current.append(entry)
            }
            if !current.isEmpty { result.append(paragraph(current)) }
        }
        return result
    }

    private func paragraph(_ entries: [(offset: Int, element: TranslateOcrLine)]) -> TranslateParagraph {
        let first = entries[0].element
        var text = first.text
        for entry in entries.dropFirst() {
            let next = entry.element.text
            let bullet = next.first.map { "•·▪◦*-–—".contains($0) } ?? false
            let separator = isCJK(text.last) && isCJK(next.first) ? "" : " "
            text += (bullet ? "\n" : separator) + next
        }
        var bounds = entries.dropFirst().reduce(first.bounds) { $0.union($1.element.bounds) }
        let angle = entries.count == 1 && first.angle.isFinite ? first.angle : 0
        if angle != 0, let size = first.orientedSize {
            bounds = CGRect(x: bounds.midX - size.width / 2, y: bounds.midY - size.height / 2,
                            width: size.width, height: size.height)
        }
        return TranslateParagraph(text: text, bounds: bounds, lineIndices: entries.map(\.offset), angle: angle)
    }

    private func hasTabularRows(_ entries: [(offset: Int, element: TranslateOcrLine)], tolerance: CGFloat) -> Bool {
        let ordered = entries.sorted { $0.element.bounds.midY < $1.element.bounds.midY }
        var rows = [[(offset: Int, element: TranslateOcrLine)]]()
        for entry in ordered {
            if let last = rows.indices.last,
               abs(entry.element.bounds.midY - (rows[last].map { $0.element.bounds.midY }.reduce(0, +) / CGFloat(rows[last].count))) <= tolerance {
                rows[last].append(entry)
                continue
            }
            rows.append([entry])
        }
        let aligned = rows.filter { $0.count > 1 }
        guard aligned.count >= 3 else { return false }
        let medianHeight = tolerance / 0.7
        let compactCells = entries.filter { $0.element.bounds.width <= medianHeight * 4 }
        guard CGFloat(compactCells.count) / CGFloat(entries.count) >= 0.7 else { return false }
        let span = aligned.flatMap { $0 }.map { $0.element.bounds.midX }
        return (span.max()! - span.min()!) > tolerance * 5
    }

    private func isCJK(_ character: Character?) -> Bool {
        guard let character else { return false }
        return character.unicodeScalars.allSatisfy {
            (0x3000...0x303f).contains($0.value) || (0x3400...0x9fff).contains($0.value) || (0x3040...0x30ff).contains($0.value) ||
            (0xac00...0xd7af).contains($0.value)
        }
    }
}
