#pragma once
#include "MiuCore.h"
#include "MiuCommandPalette.h"
#include <type_traits>

namespace MiuCore {
template<class C, class = void> struct PaletteHasVirtualCursor : std::false_type {};
template<class C> struct PaletteHasVirtualCursor<C, std::void_t<decltype(std::declval<C>().isVirtual)>> : std::true_type {};
// One undo transaction, including all overlapping/multiple selections.
template<class Cursor>
bool applyPaletteLineTransform(PieceTable& pt, std::vector<Cursor>& cursors,
                               UndoManagerT<Cursor>& undo, const std::vector<size_t>& lines,
                               bool join) {
    if (cursors.empty() || lines.empty()) return false;
    EditBatchT<Cursor> batch;
    batch.beforeCursors = cursors;
    std::vector<std::pair<size_t,size_t>> ranges;
    bool selected = std::any_of(cursors.begin(), cursors.end(), [](const Cursor& c) { return c.hasSelection(); });
    if (!join && !selected) ranges.push_back({0, pt.length()});
    else for (const auto& c : cursors) {
        if (selected && !c.hasSelection()) continue;
        size_t first = static_cast<size_t>(std::upper_bound(lines.begin(), lines.end(), c.start()) - lines.begin() - 1);
        size_t lastPos = c.hasSelection() ? c.end() - 1 : c.head;
        size_t last = static_cast<size_t>(std::upper_bound(lines.begin(), lines.end(), lastPos) - lines.begin() - 1);
        if (join && !c.hasSelection() && last + 1 < lines.size()) ++last;
        ranges.push_back({lines[first], last + 1 < lines.size() ? lines[last + 1] : pt.length()});
    }
    std::sort(ranges.begin(), ranges.end());
    std::vector<std::pair<size_t,size_t>> merged;
    for (auto r : ranges) {
        if (!merged.empty() && r.first < merged.back().second) merged.back().second = std::max(r.second, merged.back().second);
        else merged.push_back(r);
    }
    for (auto it = merged.rbegin(); it != merged.rend(); ++it) {
        auto [start,end] = *it;
        auto old = pt.getRange(start, end - start);
        auto replacement = transformPaletteLines(old, join);
        if (replacement == old) continue;
        batch.ops.push_back({EditOp::Erase, start, old});
        pt.erase(start, end - start);
        batch.ops.push_back({EditOp::Insert, start, replacement});
        pt.insert(start, replacement);
        auto adjust = [&](size_t p) {
            if (p <= start) return p;
            if (p >= end) return p - (end - start) + replacement.size();
            size_t offset = std::min(p - start, replacement.size());
            while (offset && offset < replacement.size() && (static_cast<unsigned char>(replacement[offset]) & 0xc0) == 0x80) --offset;
            return start + offset;
        };
        for (auto& c : cursors) {
            c.head = adjust(c.head); c.anchor = adjust(c.anchor);
            if constexpr (PaletteHasVirtualCursor<Cursor>::value) c.isVirtual = false;
        }
    }
    if (batch.ops.empty()) return false;
    batch.afterCursors = cursors;
    undo.push(batch);
    return true;
}
}
