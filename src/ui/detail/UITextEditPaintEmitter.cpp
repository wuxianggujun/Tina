#include "UITextEditPaintEmitter.hpp"
#include "UIGraphemeBreak.hpp"
#include "UILayoutPrimitives.hpp"
#include "UIPaintPrimitives.hpp"
#include "UITextTruncation.hpp"
#include <tina/core/text/Utf8.hpp>
#include <tina/ui/UIErrors.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <new>
#include <stdexcept>

namespace Tina::UI::Detail {
namespace {
struct DisplayText final {
    std::span<const UITextEditVisualLine> lines{};
    std::string_view text{};
    UITextSelection selection{};
    UITextPaintRangeTint tint{};
    u32 caret = 0;
    usize lineCount = 0;

    [[nodiscard]] std::optional<std::string_view> rowText(const UITextEditVisualLine& line) const noexcept
    {
        if (line.beginByte > line.endByte || line.endByte > text.size()) { return std::nullopt; }
        return text.substr(line.beginByte, line.endByte - line.beginByte);
    }

    [[nodiscard]] UITextPaintRangeTint rowTint(const UITextEditVisualLine& line) const noexcept
    {
        const usize begin = (std::max<usize>)(line.beginByte, tint.byteBegin);
        const usize end = (std::min<usize>)(line.endByte, tint.byteEnd);
        if (begin >= end) { return {}; }
        return {begin - line.beginByte, end - line.beginByte, tint.color};
    }
};

Core::Result<UITextShapeView> shape(const UITextPaintRasterSource& source, std::string_view text, UITextStyle style)
{
    return source.rasterizer->shape(source.face, text, style);
}

bool hasRaster(const UITextEditPaintState& state) noexcept
{
    return state.rasterSource.rasterizer != nullptr && state.rasterSource.face.hasValue();
}

// Raster already positions the entire row, including zero-ink glyphs. Only
// request a geometry-only run when no glyph images are needed for this row.
Core::Result<UITextRasterBatch> prepareRasterRow(const UITextEditPaintState& state,
    std::string_view text, UITextStyle style, UITextPaintRangeTint tint, bool needsGeometry)
{
    const auto& source = state.rasterSource;
    if (!text.empty() && (!state.textColor.isTransparent() || tint.byteEnd != 0))
    {
        return source.rasterizer->raster(source.face, text, style, source.scale);
    }
    if (!needsGeometry) { return UITextRasterBatch{}; }
    auto run = shape(source, text, style);
    if (!run) { return Core::failure(run.error()); }
    return UITextRasterBatch{.metrics = run->metrics, .baselineFromLineTop = run->baselineFromLineTop,
                             .scalars = run->scalars};
}

Core::Result<UITextTruncationPlan> textPlan(
    UITextTruncationScratch& scratch, const UITextEditPaintState& state) noexcept
{
    return resolveTextTruncation(scratch, state.rasterSource, state.committedText, state.style,
                                state.overflow, state.availableWidth, state.intrinsicWidth);
}

Core::Status prepareDisplay(UINodeId node, const UITextEditPaintState& state,
                            UITextEditPaintScratch& scratch, DisplayText& display)
try
{
    display.text = state.committedText;
    display.selection = state.focused ? state.selection : UITextSelection{};
    display.caret = display.selection.caretCodepoint;
    if (state.multilineEnabled && !state.preeditActive && state.visualLayout.lineCount != 0 &&
        state.visualLayout.lineCount <= state.visualLines.size())
    {
        // Committed rows are immutable and leave the focused edit's scratch intact.
        display.lines = state.visualLines.first(state.visualLayout.lineCount);
        display.lineCount = display.lines.size();
        return Core::success();
    }

    const auto [begin, end] = std::minmax(state.selection.anchorCodepoint, state.selection.caretCodepoint);
    if (state.preeditActive)
    {
        display.caret = begin + state.preeditCursorCodepoint;
        display.selection = {display.caret, display.caret};
        // Layout publication covers document bytes, font, style and wrapping.
        // Compare just the preedit slice, never scan the document on a cursor move.
        if (const auto& cached = scratch.preeditLayout;
            cached && cached->node == node && cached->layoutRevision == state.layoutRevision &&
            cached->selection == state.selection && cached->width == state.availableWidth &&
            cached->scale == state.rasterSource.scale)
        {
            const std::string_view text{scratch.composition.data(), scratch.composition.size()};
            const auto& tint = cached->tint;
            if (text.substr(tint.byteBegin, tint.byteEnd - tint.byteBegin) == state.preeditText)
            {
                display.text = text;
                display.tint = tint;
                display.lineCount = cached->lineCount;
                display.lines = std::span<const UITextEditVisualLine>(scratch.visualLines).first(display.lineCount);
                return Core::success();
            }
        }
    }

    // Invalidate before either shared buffer can change, even on failure.
    scratch.preeditLayout.reset();
    if (state.preeditActive)
    {
        const usize beginByte = utf8ByteOffsetForCodepoint(state.committedText, begin);
        const usize endByte = beginByte + utf8ByteOffsetForCodepoint(state.committedText.substr(beginByte), end - begin);
        const usize retainedBytes = state.committedText.size() - (endByte - beginByte);
        const auto maxBytes = (std::min<usize>)(scratch.composition.max_size(), (std::numeric_limits<u32>::max)());
        if (retainedBytes > maxBytes || state.preeditText.size() > maxBytes - retainedBytes)
        {
            return Core::failure(UIErrorCode::CapacityExceeded, "IME display text exceeds addressable storage");
        }
        const usize bytes = retainedBytes + state.preeditText.size();
        scratch.composition.resize(bytes);
        // Shape the composed string once; never split an Arabic/Indic run at
        // selection or preedit boundaries merely to change its color.
        std::copy_n(state.committedText.data(), beginByte, scratch.composition.data());
        std::copy(state.preeditText.begin(), state.preeditText.end(), scratch.composition.data() + beginByte);
        std::copy(state.committedText.begin() + endByte, state.committedText.end(),
                  scratch.composition.data() + beginByte + state.preeditText.size());
        display.text = {scratch.composition.data(), bytes};
        display.tint = {beginByte, beginByte + state.preeditText.size(), premultiply(rgba8(0, 180, 255))};
    }
    if (display.text.size() > (std::numeric_limits<u32>::max)())
    {
        return Core::failure(UIErrorCode::CapacityExceeded, "TextEdit display exceeds row byte range");
    }
    const auto count = Core::countStrictUtf8CodepointsWithoutNul(display.text);
    if (!count) { return Core::failure(UIErrorCode::InvalidText, "TextEdit display text is not strict UTF-8"); }
    scratch.visualLines.resize(state.multilineEnabled ? static_cast<usize>(*count) + 1U : 1U);
    if (state.multilineEnabled)
    {
        std::span<const UITextScalarMetrics> scalars{};
        if (hasRaster(state))
        {
            auto batch = shape(state.rasterSource, display.text, state.style);
            if (!batch) { return Core::failure(batch.error()); }
            scalars = batch->scalars;
        }
        UITextEditVisualLayout layout{};
        if (!buildTextEditVisualLayout(display.text, state.availableWidth,
            (std::numeric_limits<float>::max)(), state.style.logicalSize * state.style.lineHeightScale,
            state.style.logicalSize * state.style.advanceScale, state.wrapMode, scalars, scratch.visualLines, layout))
        {
            return Core::failure(UIErrorCode::CapacityExceeded, "IME/text display line budget exhausted");
        }
        display.lineCount = layout.lineCount;
    }
    else
    {
        scratch.visualLines[0] = {.beginCodepoint = 0, .endCodepoint = *count,
            .endByte = static_cast<u32>(display.text.size())};
        display.lineCount = 1;
    }
    display.lines = std::span<const UITextEditVisualLine>(scratch.visualLines).first(display.lineCount);
    if (state.preeditActive && state.layoutRevision != 0)
    {
        scratch.preeditLayout = UITextEditPaintScratch::PreeditLayout{
            node, state.layoutRevision, state.selection, state.availableWidth, state.rasterSource.scale,
            display.tint, display.lineCount};
    }
    return Core::success();
}
catch (const std::bad_alloc&)
{
    return Core::failure(Core::CoreErrorCode::OutOfMemory, "TextEdit display scratch allocation failed");
}
catch (const std::length_error&)
{
    return Core::failure(UIErrorCode::CapacityExceeded, "TextEdit display exceeds addressable storage");
}

UITextStyle styleForLine(const UITextEditPaintState& state, const UITextEditVisualLine& line) noexcept
{
    // A single line includes the entire paragraph, even during composition.
    // Its shaper can resolve Auto directly. Wrapped rows need the paragraph's
    // resolved direction because their first strong character may differ.
    auto style = state.style;
    if (state.multilineEnabled)
    {
        style.direction = line.rightToLeft ? UITextDirection::RightToLeft : UITextDirection::LeftToRight;
    }
    return style;
}

// Both intervals are half-open. A caret, an empty row or a selected LF alone
// has no grapheme to highlight, even at a shared soft-wrap boundary.
bool selectionIntersects(const UITextEditVisualLine& line, UITextSelection selection) noexcept
{
    const auto [begin, end] = std::minmax(selection.anchorCodepoint, selection.caretCodepoint);
    return (std::max)(line.beginCodepoint, begin) < (std::min)(line.endCodepoint, end);
}

template<class Visitor>
void selectionRanges(std::string_view lineText, const UITextEditVisualLine& line,
    UITextSelection selection, std::span<const UITextScalarMetrics> scalars, float fallback,
    Visitor&& visitor)
{
    const u32 selectionBegin = (std::min)(selection.anchorCodepoint, selection.caretCodepoint);
    const u32 selectionEnd = (std::max)(selection.anchorCodepoint, selection.caretCodepoint);
    usize byte = 0;
    u32 scalar = 0;
    UIGraphemeCluster cluster{};
    bool pending = false;
    float pendingLeft = 0.0F;
    float pendingRight = 0.0F;
    constexpr float JoinTolerance = 1.0F / 1024.0F;
    // Clusters advance in logical order even for BiDi text. Check the next
    // start so a cluster crossing the selection end is still painted whole.
    while (line.beginCodepoint + scalar < selectionEnd && nextGraphemeCluster(lineText, byte, scalar, cluster))
    {
        if (line.beginCodepoint + cluster.endCodepoint <= selectionBegin) { continue; }
        float left = (std::numeric_limits<float>::max)();
        float right = -(std::numeric_limits<float>::max)();
        for (u32 index = cluster.beginCodepoint; index < cluster.endCodepoint; ++index)
        {
            const float beginX = index < scalars.size() ? scalars[index].visualStartX : index * fallback;
            const float endX = index < scalars.size() ? scalars[index].visualEndX : (index + 1U) * fallback;
            left = (std::min)(left, (std::min)(beginX, endX));
            right = (std::max)(right, (std::max)(beginX, endX));
        }
        if (right <= left) { continue; }
        if (pending && left <= pendingRight + JoinTolerance && right >= pendingLeft - JoinTolerance)
        {
            pendingLeft = (std::min)(pendingLeft, left);
            pendingRight = (std::max)(pendingRight, right);
        }
        else
        {
            if (pending) { visitor(pendingLeft, pendingRight); }
            pending = true;
            pendingLeft = left;
            pendingRight = right;
        }
    }
    if (pending) { visitor(pendingLeft, pendingRight); }
}

usize caretLine(const DisplayText& display, UITextEditCaretAffinity affinity) noexcept
{
    const auto row = std::ranges::lower_bound(display.lines, display.caret, {}, &UITextEditVisualLine::endCodepoint);
    if (row == display.lines.end()) { return display.lineCount - 1U; }
    const usize index = static_cast<usize>(row - display.lines.begin());
    if (affinity == UITextEditCaretAffinity::Downstream &&
        isTextEditSoftWrapBoundary(display.lines, index, display.caret)) { return index + 1U; }
    return index;
}

struct PaintRows final {
    usize first = 0;
    usize end = 0;
    usize caret = 0;
    float scroll = 0.0F;
};

// Both passes must follow the same caret before culling. An ancestor clip can
// hide rows, but must never change the edit's own scroll position.
PaintRows resolvePaintRows(const UITextEditPaintState& state, const DisplayText& display,
                           const UICommittedLayoutEntry& layout, UILogicalRect clip) noexcept
{
    const usize selectedLine = state.focused
        ? caretLine(display, state.preeditActive ? UITextEditCaretAffinity::Downstream : state.caretAffinity)
        : display.lineCount;
    if (!state.multilineEnabled) { return {0, display.lineCount, selectedLine}; }
    const float startY = layout.contentPlacement.origin.y;
    const float height = state.style.logicalSize * state.style.lineHeightScale;
    float scroll = std::isfinite(state.scrollY) ? state.scrollY : 0.0F;
    const auto& viewport = layout.contentPlacement.contentBox;
    if (state.followCaretY && selectedLine < display.lineCount && viewport.height > 0.0F)
    {
        const float insetY = startY - viewport.y;
        const float top = insetY + display.lines[selectedLine].top;
        const float slack = (std::max)(0.0F, viewport.height - height);
        const float maxScroll = state.preeditActive
            ? (std::max)(0.0F, insetY + display.lines.back().top + height - viewport.height)
            : state.visualLayout.maximumScrollY;
        scroll = std::clamp(std::clamp(scroll, top - slack, top), 0.0F, maxScroll);
    }
    if (clip.width <= 0.0F || clip.height <= 0.0F) { return {0, 0, selectedLine, scroll}; }

    // Placeholder quads fit their line boxes. For raster fonts allow an em
    // of overhang plus a device pixel for baseline rounding at either edge.
    const float margin = hasRaster(state) ? state.style.logicalSize + 1.0F / state.rasterSource.scale.y : 0.0F;
    const auto first = std::ranges::partition_point(display.lines, [&](const auto& line) {
        return startY + line.top - scroll + height <= clip.y - margin;
    });
    const auto end = std::partition_point(first, display.lines.end(), [&](const auto& line) {
        return startY + line.top - scroll < clip.bottom() + margin;
    });
    return {static_cast<usize>(first - display.lines.begin()), static_cast<usize>(end - display.lines.begin()),
            selectedLine, scroll};
}

}

Core::Result<usize> UITextEditPaintEmitter::countEntries(
    UITextEditPaintScratch& scratch, const UICommittedLayoutEntry& layoutEntry,
    const UITextEditPaintState& state) noexcept
{
    // Multiline hit testing always uses visual rows and scrollY, even before focus.
    if (!state.focused && !state.multilineEnabled)
    {
        if (state.textColor.isTransparent()) { return usize{0}; }
        const auto planned = textPlan(scratch.truncation, state);
        if (!planned) { return Core::failure(planned.error()); }
        const auto& plan = *planned;
        UITextStyle lineStyle = state.style;
        if (plan.showEllipsis) { lineStyle.direction = plan.rightToLeft ? UITextDirection::RightToLeft : UITextDirection::LeftToRight; }
        auto count = UITextPaintEmitter::countEntries(scratch.lineLayout, plan.visibleText, lineStyle, state.rasterSource,
                                                      state.availableWidth, state.textWrapMode, state.textLineClamp);
        if (!count) { return Core::failure(count.error()); }
        if (plan.showEllipsis)
        {
            auto marker = UITextPaintEmitter::countEntries(scratch.lineLayout, UITextEllipsisUtf8, state.style, state.rasterSource,
                                                          0, UITextWrapMode::NoWrap, {});
            if (!marker) { return Core::failure(marker.error()); }
            *count += *marker;
        }
        return *count;
    }
    DisplayText display;
    if (auto status = prepareDisplay(layoutEntry.node, state, scratch, display); !status) { return Core::failure(status.error()); }
    const auto clip = intersectRects(layoutEntry.effectiveClip, layoutEntry.contentPlacement.contentBox);
    const auto rows = resolvePaintRows(state, display, layoutEntry, clip);
    usize count = rows.first <= rows.caret && rows.caret < rows.end ? 1U : 0U;
    for (usize index = rows.first; index < rows.end; ++index)
    {
        const auto& line = display.lines[index];
        const auto row = display.rowText(line);
        if (!row) { return Core::failure(UIErrorCode::InvalidText, "Invalid TextEdit paint row range"); }
        const auto text = *row;
        const auto tint = display.rowTint(line);
        const bool selected = selectionIntersects(line, display.selection);
        std::span<const UITextScalarMetrics> scalars{};
        if (hasRaster(state))
        {
            auto batch = prepareRasterRow(state, text, styleForLine(state, line), tint, selected);
            if (!batch) { return Core::failure(batch.error()); }
            scalars = batch->scalars;
            count += UITextPaintEmitter::countRasterBatch(*batch, state.textColor, tint);
        }
        else if (!state.textColor.isTransparent())
        {
            count += countDrawableTextCodepoints(text);
        }
        else if (tint.byteEnd != 0)
        {
            count += countDrawableTextCodepoints(text.substr(tint.byteBegin, tint.byteEnd - tint.byteBegin));
        }
        if (!selected) { continue; }
        selectionRanges(text, line, display.selection, scalars, state.style.logicalSize * state.style.advanceScale,
                        [&](float, float) { ++count; });
    }
    return count;
}

Core::Result<UITextEditPaintResult> UITextEditPaintEmitter::append(
    UITextEditPaintScratch& scratch, std::pmr::vector<UICommittedPaintEntry>& output, const UICommittedLayoutEntry& layoutEntry,
    u32& ordinal, const UITextEditPaintState& state) noexcept
{
    UICommittedLayoutEntry layout = layoutEntry;
    layout.effectiveClip = intersectRects(layout.effectiveClip, layout.contentPlacement.contentBox);
    const float startX = layout.contentPlacement.origin.x;
    const float startY = layout.contentPlacement.origin.y;
    if (!state.focused && !state.multilineEnabled)
    {
        const auto planned = textPlan(scratch.truncation, state);
        if (!planned) { return Core::failure(planned.error()); }
        const auto& plan = *planned;
        UITextPaintCursor cursor{startX, startY, state.style.logicalSize * state.style.lineHeightScale, startX};
        UITextStyle lineStyle = state.style;
        if (plan.showEllipsis) { lineStyle.direction = plan.rightToLeft ? UITextDirection::RightToLeft : UITextDirection::LeftToRight; }
        if (plan.showEllipsis && plan.rightToLeft)
        {
            if (auto status = UITextPaintEmitter::append(scratch.lineLayout, output, layout, ordinal, UITextEllipsisUtf8, lineStyle,
                state.textColor, cursor.x, cursor.y, state.rasterSource, &cursor); !status)
            { return Core::failure(status.error()); }
        }
        const bool trailingMarker = plan.showEllipsis && !plan.rightToLeft;
        if (auto status = UITextPaintEmitter::append(scratch.lineLayout, output, layout, ordinal, plan.visibleText, lineStyle,
            state.textColor, cursor.x, startY, state.rasterSource, trailingMarker ? &cursor : nullptr, state.availableWidth,
            state.textWrapMode, state.textLineClamp); !status) { return Core::failure(status.error()); }
        if (trailingMarker)
        {
            if (auto status = UITextPaintEmitter::append(scratch.lineLayout, output, layout, ordinal, UITextEllipsisUtf8, state.style,
                state.textColor, cursor.x, cursor.y, state.rasterSource, nullptr); !status)
            { return Core::failure(status.error()); }
        }
        return UITextEditPaintResult{};
    }
    DisplayText display;
    if (auto status = prepareDisplay(layoutEntry.node, state, scratch, display); !status) { return Core::failure(status.error()); }
    const float height = state.style.logicalSize * state.style.lineHeightScale;
    const float fallback = state.style.logicalSize * state.style.advanceScale;
    const auto rows = resolvePaintRows(state, display, layout, layout.effectiveClip);
    const usize selectedLine = rows.caret;
    std::optional<UITextEditCaretGeometry> caret;
    UILogicalPoint caretRunOrigin{};
    const bool followsGlyphRun = hasRaster(state);
    const auto pixelSnap = followsGlyphRun ? state.style.pixelSnap : UITextPixelSnap::None;
    const auto& box = layout.contentPlacement.contentBox;
    const bool scrollRows = state.focused && state.multilineEnabled &&
                            state.wrapMode == UITextEditWrapMode::NoWrap && box.width > 0.0F;
    const usize firstEntry = output.size();
    float scrollX = 0.0F;
    if (scrollRows)
    {
        // Keep the viewport while browsing vertically, even if the caret row
        // is culled. A wider box or a shorter document can reduce its extent.
        const float extent = startX - box.x + state.intrinsicWidth - box.width;
        scrollX = std::clamp(state.scrollX, 0.0F, (std::max)(0.0F, extent));
    }
    for (usize index = rows.first; index < rows.end; ++index)
    {
        const auto& line = display.lines[index];
        const auto row = display.rowText(line);
        if (!row) { return Core::failure(UIErrorCode::InvalidText, "Invalid TextEdit paint row range"); }
        const auto text = *row;
        const auto lineStyle = styleForLine(state, line);
        const float y = startY + line.top - rows.scroll;
        const bool hasSelection = selectionIntersects(line, display.selection);
        const auto tint = display.rowTint(line);
        const auto batch = followsGlyphRun
            ? prepareRasterRow(state, text, lineStyle, tint, index == selectedLine || hasSelection)
            : Core::Result<UITextRasterBatch>{UITextRasterBatch{}};
        if (!batch) { return Core::failure(batch.error()); }
        const float baselineY = y + batch->baselineFromLineTop;
        float lineX = startX - scrollX;
        if (index == selectedLine)
        {
            const float caretX = textEditCaretHorizontalPosition(display.caret - line.beginCodepoint, fallback, batch->scalars);
            const float caretWidth = (std::min)(TextEditCaretWidth, box.width);
            if (scrollRows)
            {
                const float insertion = startX - box.x + caretX;
                const float next = std::clamp(scrollX, insertion - box.width, insertion);
                if (next != scrollX)
                {
                    // Reuse this row's shaped caret. Only earlier visible rows
                    // of this edit need adjustment, never their viewport clips.
                    lineX = startX - next;
                    for (auto& entry : std::span(output).subspan(firstEntry))
                    {
                        entry.worldRect.x += scrollX - next;
                        if (followsGlyphRun) { entry.glyphRunOrigin.x = lineX; }
                    }
                    scrollX = next;
                }
            }
            else if (!state.multilineEnabled && box.width > 0.0F)
            {
                const float lineWidth = followsGlyphRun ? batch->metrics.measuredSize.width
                    : static_cast<float>(line.endCodepoint - line.beginCodepoint) * fallback;
                // Only center/end origins depend on the width of the composed
                // line. Keep the published origin for start/stretch placement.
                if (state.preeditActive && (state.alignment.horizontal == UIAxisAlignment::Center ||
                                            state.alignment.horizontal == UIAxisAlignment::End))
                {
                    const UILogicalSize composedSize{lineWidth, height};
                    lineX = resolveContentPlacement(box, {}, 0.0F, 0.0F, state.alignment, &composedSize).origin.x;
                }
                const float inset = lineX - box.x;
                const float caretInBox = inset + caretX;
                const float maxScroll = (std::max)(0.0F, inset + (std::max)(lineWidth, caretX) + caretWidth - box.width);
                // Keep the last published offset while the caret still fits.
                scrollX = std::clamp(state.scrollX, 0.0F, maxScroll);
                scrollX = (std::max)(scrollX, caretInBox + caretWidth - box.width);
                scrollX = (std::min)(scrollX, caretInBox);
                lineX -= scrollX;
            }
            float caretLeft = lineX + caretX;
            // Fit the stroke inside a full row without shifting text or pinning
            // offscreen insertion points to the edge of the viewport.
            if (state.multilineEnabled && (scrollRows || caretLeft <= box.right()))
            {
                caretLeft = (std::min)(caretLeft, box.right() - caretWidth);
            }
            caret = UITextEditCaretGeometry{{caretLeft, y, caretWidth, height}, layout.effectiveClip};
        }
        const UILogicalPoint runOrigin = followsGlyphRun ? UILogicalPoint{lineX, baselineY} : UILogicalPoint{};
        // Paint the caret last, but retain its own row's scrolled baseline.
        if (index == selectedLine) { caretRunOrigin = runOrigin; }
        if (hasSelection)
        {
            bool exhausted = false;
            selectionRanges(text, line, display.selection, batch->scalars, fallback, [&](float left, float right) {
                if (output.size() == output.capacity()) { exhausted = true; return; }
                output.push_back(UICommittedPaintEntry{.node = layout.node,
                    .worldRect = {lineX + left, y, right - left, height}, .effectiveClip = layout.effectiveClip,
                    .paintOrdinal = ordinal++, .solidFill = state.selectionColor, .kind = UICommittedPaintKind::SolidQuad,
                    .glyphPixelSnap = pixelSnap, .followsGlyphRun = followsGlyphRun, .glyphRunOrigin = runOrigin});
            });
            if (exhausted) { return Core::failure(UIErrorCode::CapacityExceeded, "Text selection paint budget exhausted"); }
        }
        if (followsGlyphRun)
        {
            if (batch->glyphs.empty()) { continue; }
            if (auto status = UITextPaintEmitter::appendRasterBatch(output, layout, ordinal, *batch, lineStyle,
                state.textColor, lineX, y, state.rasterSource, tint); !status) { return Core::failure(status.error()); }
        }
        else if (auto status = UITextPaintEmitter::append(scratch.lineLayout, output, layout, ordinal, text, lineStyle,
            state.textColor, lineX, y, state.rasterSource, nullptr, 0, UITextWrapMode::NoWrap, {}, tint); !status)
        { return Core::failure(status.error()); }
    }
    if (caret)
    {
        if (output.size() == output.capacity()) { return Core::failure(UIErrorCode::CapacityExceeded, "Text caret paint budget exhausted"); }
        output.push_back(UICommittedPaintEntry{.node = layout.node, .worldRect = caret->worldRect,
            .effectiveClip = caret->effectiveClip, .paintOrdinal = ordinal++, .solidFill = state.caretColor,
            .kind = UICommittedPaintKind::SolidQuad, .glyphPixelSnap = pixelSnap,
            .followsGlyphRun = followsGlyphRun, .glyphRunOrigin = caretRunOrigin});
    }
    return UITextEditPaintResult{caret, scrollX, rows.scroll};
}
} // namespace Tina::UI::Detail
