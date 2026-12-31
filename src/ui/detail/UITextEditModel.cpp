#include "UITextEditModel.hpp"
#include "UIGraphemeBreak.hpp"

#include <tina/ui/UIErrors.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace Tina::UI::Detail {
namespace {

[[nodiscard]] bool utf8UnitLength(std::string_view text, usize offset, usize& length) noexcept
{
    if (offset >= text.size())
    {
        return false;
    }
    const auto first = static_cast<unsigned char>(text[offset]);
    if (first <= 0x7FU)
    {
        length = 1;
        return true;
    }
    if ((first & 0xE0U) == 0xC0U)
    {
        length = 2;
    }
    else if ((first & 0xF0U) == 0xE0U)
    {
        length = 3;
    }
    else if ((first & 0xF8U) == 0xF0U)
    {
        length = 4;
    }
    else
    {
        return false;
    }
    if (length > text.size() - offset)
    {
        return false;
    }
    for (usize index = 1; index < length; ++index)
    {
        if ((static_cast<unsigned char>(text[offset + index]) & 0xC0U) != 0x80U)
        {
            return false;
        }
    }
    return true;
}

[[nodiscard]] float resolvedAdvance(usize glyphIndex, float fallbackAdvance,
                                    std::span<const UITextScalarMetrics> glyphs) noexcept
{
    if (glyphIndex >= glyphs.size())
    {
        return fallbackAdvance;
    }
    const float advance = glyphs[glyphIndex].advance;
    return std::isfinite(advance) && advance >= 0.0F
               ? advance
               : fallbackAdvance;
}

// Consume the borrowed span before the next shape call. Wrapping changes the
// visual positions of a row, especially for RTL text and ligatures.
[[nodiscard]] Core::Result<std::span<const UITextScalarMetrics>> rowMetrics(
    const UITextEditVisualLine& row, std::string_view rowText,
    std::span<const UITextScalarMetrics> glyphs, const UITextEditNavigationFont& font,
    UITextEditLayoutText textState)
{
    if (rowText.empty()) { return std::span<const UITextScalarMetrics>{}; }
    if (font.rasterizer && font.face.hasValue())
    {
        auto style = font.style;
        if (textState == UITextEditLayoutText::MatchesLayout)
        {
            style.direction = row.rightToLeft ? UITextDirection::RightToLeft : UITextDirection::LeftToRight;
        }
        auto shaped = font.rasterizer->shape(font.face, rowText, style);
        if (!shaped) { return Core::failure(shaped.error()); }
        return shaped->scalars;
    }
    if (textState == UITextEditLayoutText::PendingLayout) { return std::span<const UITextScalarMetrics>{}; }
    const usize begin = row.beginScalarIndex;
    const usize count = row.endCodepoint - row.beginCodepoint;
    return begin <= glyphs.size() && count <= glyphs.size() - begin
               ? glyphs.subspan(begin, count) : std::span<const UITextScalarMetrics>{};
}

} // namespace

bool containsLineBreak(std::string_view text) noexcept
{
    return text.find('\r') != std::string_view::npos ||
           text.find('\n') != std::string_view::npos;
}

usize utf8ByteOffsetForCodepoint(std::string_view text, u32 codepointOffset) noexcept
{
    usize byteOffset = 0;
    u32 codepoint = 0;
    while (byteOffset < text.size() && codepoint < codepointOffset)
    {
        usize unitLength = 0;
        if (!utf8UnitLength(text, byteOffset, unitLength))
        {
            return text.size();
        }
        byteOffset += unitLength;
        ++codepoint;
    }
    return (std::min)(byteOffset, text.size());
}

bool buildTextEditVisualLayout(
    std::string_view text, float viewportWidth, float viewportHeight, float lineHeight,
    float fallbackAdvance, UITextEditWrapMode wrapMode,
    std::span<const UITextScalarMetrics> glyphs, std::span<UITextEditVisualLine> output,
    UITextEditVisualLayout& result) noexcept
{
    result = {};
    if (!(std::isfinite(viewportWidth) && viewportWidth >= 0.0F &&
          std::isfinite(viewportHeight) && viewportHeight >= 0.0F &&
          std::isfinite(lineHeight) && lineHeight > 0.0F))
    {
        return false;
    }
    if (!(std::isfinite(fallbackAdvance) && fallbackAdvance > 0.0F) || output.empty() ||
        text.size() > (std::numeric_limits<u32>::max)())
    {
        return false;
    }

    u32 lineBegin = 0;
    usize lineBeginByte = 0;
    u32 lineBeginGlyphIndex = 0;
    u32 glyphIndex = 0;
    float lineWidth = 0.0F;
    u32 lineCount = 0;
    const auto appendLine = [&](u32 end, usize endByte) noexcept -> bool {
        if (lineCount >= output.size() || lineCount == (std::numeric_limits<u32>::max)())
        {
            return false;
        }
        const float top = static_cast<float>(lineCount) * lineHeight;
        if (!std::isfinite(top) || !std::isfinite(lineWidth))
        {
            return false;
        }
        output[lineCount++] = UITextEditVisualLine{
            .beginCodepoint = lineBegin,
            .endCodepoint = end,
            .beginScalarIndex = lineBeginGlyphIndex,
            .beginByte = static_cast<u32>(lineBeginByte),
            .endByte = static_cast<u32>(endByte),
            .top = top,
            .rightToLeft = lineBeginGlyphIndex < glyphs.size() && glyphs[lineBeginGlyphIndex].paragraphRightToLeft,
        };
        return true;
    };

    usize clusterByteOffset = 0;
    u32 clusterCodepointOffset = 0;
    while (clusterByteOffset < text.size())
    {
        UIGraphemeCluster cluster{};
        if (!nextGraphemeCluster(
                text, clusterByteOffset, clusterCodepointOffset, cluster))
        {
            return false;
        }
        const bool hardBreak =
            cluster.endCodepoint == cluster.beginCodepoint + 1U &&
            cluster.endByte == cluster.beginByte + 1U &&
            text[cluster.beginByte] == '\n';
        if (hardBreak)
        {
            if (!appendLine(cluster.beginCodepoint, cluster.beginByte))
            {
                return false;
            }
            lineBegin = cluster.endCodepoint;
            lineBeginByte = cluster.endByte;
            lineBeginGlyphIndex = glyphIndex;
            lineWidth = 0.0F;
            continue;
        }

        const u32 clusterBeginGlyphIndex = glyphIndex;
        // A shaped ligature / Indic syllable is indivisible for soft wrapping,
        // even when the dependency-free grapheme subset has an earlier break.
        if (glyphIndex < glyphs.size())
        {
            const u32 shapedEnd = glyphs[glyphIndex].clusterByteEnd;
            while (cluster.endByte < shapedEnd && clusterByteOffset < text.size())
            {
                UIGraphemeCluster continuation{};
                if (!nextGraphemeCluster(text, clusterByteOffset, clusterCodepointOffset, continuation)) { return false; }
                cluster.endByte = continuation.endByte;
                cluster.endCodepoint = continuation.endCodepoint;
            }
        }
        float clusterAdvance = 0.0F;
        for (u32 codepoint = cluster.beginCodepoint;
             codepoint < cluster.endCodepoint; ++codepoint)
        {
            const float advance =
                resolvedAdvance(clusterBeginGlyphIndex + (codepoint - cluster.beginCodepoint),
                                fallbackAdvance, glyphs);
            if (!(std::isfinite(advance) && advance >= 0.0F) ||
                !std::isfinite(clusterAdvance + advance))
            {
                return false;
            }
            clusterAdvance += advance;
        }
        const float nextWidth = lineWidth + clusterAdvance;
        if (!std::isfinite(nextWidth))
        {
            return false;
        }
        if (wrapMode == UITextEditWrapMode::SoftWrap && lineWidth > 0.0F && nextWidth > viewportWidth)
        {
            if (!appendLine(cluster.beginCodepoint, cluster.beginByte))
            {
                return false;
            }
            lineBegin = cluster.beginCodepoint;
            lineBeginByte = cluster.beginByte;
            lineBeginGlyphIndex = clusterBeginGlyphIndex;
            lineWidth = clusterAdvance;
        }
        else
        {
            lineWidth = nextWidth;
        }
        glyphIndex += cluster.endCodepoint - cluster.beginCodepoint;
    }

    if (!appendLine(clusterCodepointOffset, clusterByteOffset))
    {
        return false;
    }
    const float contentHeight = static_cast<float>(lineCount) * lineHeight;
    if (!std::isfinite(contentHeight))
    {
        return false;
    }
    result = UITextEditVisualLayout{
        .lineCount = lineCount,
        .lineHeight = lineHeight,
        .contentHeight = contentHeight,
        .maximumScrollY = (std::max)(0.0F, contentHeight - viewportHeight),
    };
    return std::isfinite(result.maximumScrollY);
}

bool isTextEditSoftWrapBoundary(
    std::span<const UITextEditVisualLine> lines, usize lineIndex,
    u32 codepoint) noexcept
{
    if (lineIndex >= lines.size())
    {
        return false;
    }
    const UITextEditVisualLine& line = lines[lineIndex];
    // Only a soft wrap shares a scalar boundary. LF consumes one scalar.
    return codepoint == line.endCodepoint &&
           lineIndex + 1U < lines.size() &&
           lines[lineIndex + 1U].beginCodepoint == codepoint;
}

UITextEditVisualHit textEditHitFromVisualPosition(
    std::string_view text, float relativeX, float relativeY, float scrollY,
    const UITextEditVisualLayout& layout,
    std::span<const UITextEditVisualLine> lines, float fallbackAdvance,
    UITextEditLayoutText textState, std::span<const UITextScalarMetrics> glyphs,
    UITextEditNavigationFont font) noexcept
{
    if (layout.lineCount == 0 || lines.size() < layout.lineCount ||
        !(std::isfinite(relativeY) && std::isfinite(scrollY) &&
          std::isfinite(layout.lineHeight) && layout.lineHeight > 0.0F))
    {
        return {};
    }
    const float contentY = relativeY + scrollY;
    u32 row = 0;
    if (std::isfinite(contentY))
    {
        const float rowValue = std::floor(contentY / layout.lineHeight);
        row = rowValue <= 0.0F ? 0U : static_cast<u32>((std::min)(
            rowValue, static_cast<float>(layout.lineCount - 1U)));
    }
    else if (contentY > 0.0F)
    {
        row = layout.lineCount - 1U;
    }
    const UITextEditVisualLine& line = lines[row];
    if (line.beginCodepoint > line.endCodepoint)
    {
        return {};
    }
    usize lineBeginByte = line.beginByte;
    usize lineEndByte = line.endByte;
    u32 beginCodepoint = line.beginCodepoint;
    if (textState == UITextEditLayoutText::PendingLayout)
    {
        // Preserve the committed row geometry, but advance both endpoints in
        // one pass over live graphemes. An old row can now start past EOF.
        usize byte = 0;
        u32 scalar = 0;
        UIGraphemeCluster cluster{};
        while (scalar < line.beginCodepoint && nextGraphemeCluster(text, byte, scalar, cluster)) {}
        lineBeginByte = byte;
        beginCodepoint = scalar;
        while (scalar < line.endCodepoint && nextGraphemeCluster(text, byte, scalar, cluster)) {}
        lineEndByte = byte;
    }
    if (lineBeginByte > lineEndByte || lineEndByte > text.size())
    {
        return {};
    }
    if (lineBeginByte == lineEndByte) { return {.codepoint = beginCodepoint}; }
    const std::string_view lineText =
        text.substr(lineBeginByte, lineEndByte - lineBeginByte);
    const auto metrics = rowMetrics(line, lineText, glyphs, font, textState);
    const u32 codepoint = beginCodepoint + textEditCodepointFromHorizontalPosition(
        lineText, relativeX, fallbackAdvance, metrics ? *metrics : std::span<const UITextScalarMetrics>{});
    return {
        .codepoint = codepoint,
        .affinity = isTextEditSoftWrapBoundary(
                        lines.first(layout.lineCount), row, codepoint)
                        ? UITextEditCaretAffinity::Upstream
                        : UITextEditCaretAffinity::Downstream,
    };
}

u32 textEditCodepointFromHorizontalPosition(
    std::string_view text, float relativeX, float fallbackAdvance,
    std::span<const UITextScalarMetrics> glyphs) noexcept
{
    if (text.empty())
    {
        return 0;
    }
    if (!glyphs.empty() && glyphs.front().hasVisualPosition)
    {
        // Visual positions need not be monotonic in logical order. Choose the
        // closest grapheme boundary, not a left-to-right sum of advances.
        float bestDistance = (std::numeric_limits<float>::max)();
        u32 best = 0;
        usize byte = 0;
        u32 scalar = 0;
        UIGraphemeCluster cluster{};
        const auto consider = [&](u32 boundary, float x) {
            const float distance = std::abs(relativeX - x);
            if (distance < bestDistance || (distance == bestDistance && boundary > best))
            { bestDistance = distance; best = boundary; }
        };
        while (nextGraphemeCluster(text, byte, scalar, cluster))
        {
            if (cluster.endCodepoint > glyphs.size()) { break; }
            consider(cluster.beginCodepoint, glyphs[cluster.beginCodepoint].visualStartX);
            consider(cluster.endCodepoint, glyphs[cluster.endCodepoint - 1U].visualEndX);
        }
        return best;
    }
    if (!(relativeX > 0.0F)) { return 0; }
    if (!(std::isfinite(fallbackAdvance) && fallbackAdvance > 0.0F))
    {
        fallbackAdvance = 1.0F;
    }

    float cursorX = 0.0F;
    usize clusterByteOffset = 0;
    u32 clusterCodepointOffset = 0;
    UIGraphemeCluster cluster{};
    while (nextGraphemeCluster(
        text, clusterByteOffset, clusterCodepointOffset, cluster))
    {
        float clusterAdvance = 0.0F;
        for (u32 codepoint = cluster.beginCodepoint;
             codepoint < cluster.endCodepoint; ++codepoint)
        {
            const float glyphAdvance =
                resolvedAdvance(codepoint, fallbackAdvance, glyphs);
            if (!std::isfinite(clusterAdvance + glyphAdvance))
            {
                return cluster.beginCodepoint;
            }
            clusterAdvance += glyphAdvance;
        }
        const float midpoint = cursorX + clusterAdvance * 0.5F;
        if (!std::isfinite(midpoint) || relativeX < midpoint)
        {
            return cluster.beginCodepoint;
        }
        cursorX += clusterAdvance;
        if (!std::isfinite(cursorX))
        {
            return cluster.endCodepoint;
        }
    }
    return clusterCodepointOffset;
}

float textEditCaretHorizontalPosition(u32 codepoint, float fallbackAdvance,
                                     std::span<const UITextScalarMetrics> scalars) noexcept
{
    if (!scalars.empty() && scalars.front().hasVisualPosition)
    {
        return codepoint < scalars.size() ? scalars[codepoint].visualStartX : scalars.back().visualEndX;
    }
    float x = 0.0F;
    for (u32 index = 0; index < codepoint; ++index) { x += resolvedAdvance(index, fallbackAdvance, scalars); }
    return x;
}

u32 textEditHorizontalDragStep(std::string_view text, u32 caret, bool right,
                               std::span<const UITextScalarMetrics> scalars) noexcept
{
    if (scalars.empty() || !scalars.front().hasVisualPosition)
    {
        return right ? nextGraphemeBoundary(text, caret) : previousGraphemeBoundary(text, caret);
    }

    // Logical neighbours may be on the opposite side of the caret in a shaped
    // run. Compare the exact insertion positions used by paint, skipping ties.
    const float origin = textEditCaretHorizontalPosition(caret, 0.0F, scalars);
    float nearest = (std::numeric_limits<float>::max)();
    u32 next = caret;
    usize byte = 0;
    u32 boundary = 0;
    UIGraphemeCluster cluster{};
    do
    {
        const float x = textEditCaretHorizontalPosition(boundary, 0.0F, scalars);
        const float distance = right ? x - origin : origin - x;
        if (distance > 0.0F && distance < nearest)
        {
            next = boundary;
            nearest = distance;
        }
    } while (nextGraphemeCluster(text, byte, boundary, cluster));
    return next;
}

namespace {

[[nodiscard]] usize firstRowEndingAtOrAfter(
    std::span<const UITextEditVisualLine> lines, u32 caret) noexcept
{
    const auto it = std::lower_bound(lines.begin(), lines.end(), caret,
        [](const UITextEditVisualLine& line, u32 position) { return line.endCodepoint < position; });
    return static_cast<usize>(it - lines.begin());
}

[[nodiscard]] bool canWrapAt(std::string_view text, usize byte) noexcept
{
    return byte > 0 && byte < text.size() && text[byte - 1] != '\n' && text[byte] != '\n';
}

// The start of a published row is a known grapheme boundary. Keep the
// suffix available so Right can cross LF or a soft break. At the start of a
// hard line, Left also needs the preceding LF (one byte and one scalar).
struct NavigationText final {
    std::string_view suffix;
    u32 origin;
};

[[nodiscard]] std::optional<NavigationText> navigationTextAt(
    std::string_view text, std::span<const UITextEditVisualLine> lines,
    UITextEditLayoutText state, u32 position) noexcept
{
    NavigationText result{text, 0};
    if (state == UITextEditLayoutText::MatchesLayout)
    {
        const usize index = firstRowEndingAtOrAfter(lines, position);
        if (index == lines.size()) { return std::nullopt; }
        const auto& row = lines[index];
        if (row.beginCodepoint > position || row.beginByte > text.size()) { return std::nullopt; }
        const bool includeLf = position == row.beginCodepoint && row.beginCodepoint > 0 &&
                               row.beginByte > 0 && text[row.beginByte - 1U] == '\n';
        result = {text.substr(row.beginByte - includeLf), row.beginCodepoint - includeLf};
    }
    if (!isGraphemeBoundary(result.suffix, position - result.origin)) { return std::nullopt; }
    return result;
}

struct NavigationRows final {
    UITextEditVisualLine source;
    UITextEditVisualLine target;
};

// Between a text mutation and layout publication, LF and EOF belong to the
// live document. Only keep published soft breaks still between two graphemes.
// Walk as far as the requested row without measuring or publishing layout.
[[nodiscard]] std::optional<NavigationRows> pendingNavigationRows(
    std::string_view text, std::span<const UITextEditVisualLine> lines, u32 caret,
    UITextEditCaretAffinity affinity, UITextEditCommand command) noexcept
{
    usize byte = 0;
    u32 scalar = 0;
    usize index = 0;
    const auto nextRow = [&]() noexcept -> std::optional<UITextEditVisualLine> {
        UITextEditVisualLine row{.beginCodepoint = scalar, .beginByte = static_cast<u32>(byte)};
        while (byte < text.size())
        {
            if (text[byte] == '\n') { break; }
            while (index < lines.size() && lines[index].endCodepoint < scalar) { ++index; }
            if (isTextEditSoftWrapBoundary(lines, index, scalar) && canWrapAt(text, byte))
            {
                ++index;
                break;
            }
            UIGraphemeCluster cluster{};
            if (!nextGraphemeCluster(text, byte, scalar, cluster)) { return std::nullopt; }
        }
        row.endCodepoint = scalar;
        row.endByte = static_cast<u32>(byte);
        if (byte < text.size() && text[byte] == '\n') { ++byte; ++scalar; }
        return row;
    };

    auto current = nextRow();
    auto previous = current;
    while (current && (caret > current->endCodepoint ||
           (caret == current->endCodepoint && affinity == UITextEditCaretAffinity::Downstream &&
            canWrapAt(text, current->endByte))))
    {
        if (current->endByte == text.size()) { return std::nullopt; }
        previous = current;
        current = nextRow();
    }
    if (!current) { return std::nullopt; }
    if (command == UITextEditCommand::MoveUp) { return NavigationRows{*current, *previous}; }
    if (command == UITextEditCommand::MoveDown && current->endByte < text.size())
    {
        const auto target = nextRow();
        if (!target) { return std::nullopt; }
        return NavigationRows{*current, *target};
    }
    return NavigationRows{*current, *current};
}

} // namespace

bool isTextEditSelectionAligned(std::string_view text, UITextSelection selection,
                                std::span<const UITextEditVisualLine> currentLines) noexcept
{
    const auto aligned = [&](u32 position) noexcept {
        if (currentLines.empty()) { return isGraphemeBoundary(text, position); }
        return navigationTextAt(text, currentLines, UITextEditLayoutText::MatchesLayout, position).has_value();
    };
    return aligned(selection.anchorCodepoint) && (selection.isCollapsed() || aligned(selection.caretCodepoint));
}

Core::Result<UITextEditCommandPlan> planTextEditVisualCommand(
    std::string_view text, UITextSelection currentSelection, UITextEditCommand command,
    bool extendSelection, UITextEditLayoutText textState,
    std::span<const UITextEditVisualLine> lines, UITextEditCaretAffinity caretAffinity,
    std::optional<float> preferredX,
    float fallbackAdvance, std::span<const UITextScalarMetrics> glyphs,
    UITextEditNavigationFont font)
{
    const u32 caretPosition = currentSelection.caretCodepoint;
    const auto caretText = navigationTextAt(text, lines, textState, caretPosition);
    if (lines.empty() || (command != UITextEditCommand::MoveLeft && command != UITextEditCommand::MoveRight &&
                          command != UITextEditCommand::MoveUp && command != UITextEditCommand::MoveDown &&
                          command != UITextEditCommand::MoveHome && command != UITextEditCommand::MoveEnd) ||
        !caretText || (!currentSelection.isCollapsed() &&
                       !navigationTextAt(text, lines, textState, currentSelection.anchorCodepoint)))
    {
        return Core::failure(UIErrorCode::InvalidText, "Invalid TextEdit visual command or selection");
    }
    const u32 selectionBegin = (std::min)(currentSelection.anchorCodepoint, currentSelection.caretCodepoint);
    const u32 selectionEnd = (std::max)(currentSelection.anchorCodepoint, currentSelection.caretCodepoint);
    UITextEditCommandPlan plan{.nextSelection = currentSelection};
    const auto applyCaret = [&](u32 caret) noexcept {
        plan.nextSelection.caretCodepoint = caret;
        if (!extendSelection)
        {
            plan.nextSelection.anchorCodepoint = caret;
        }
    };
    const auto atSharedBoundary = [&](u32 caret) noexcept {
        return isTextEditSoftWrapBoundary(lines, firstRowEndingAtOrAfter(lines, caret), caret) &&
               (textState == UITextEditLayoutText::MatchesLayout ||
                canWrapAt(text, utf8ByteOffsetForCodepoint(text, caret)));
    };
    if (!extendSelection && !currentSelection.isCollapsed())
    {
        const bool towardStart = command == UITextEditCommand::MoveLeft ||
                                 command == UITextEditCommand::MoveUp ||
                                 command == UITextEditCommand::MoveHome;
        const u32 targetCaret = towardStart ? selectionBegin : selectionEnd;
        applyCaret(targetCaret);
        if ((command == UITextEditCommand::MoveUp || command == UITextEditCommand::MoveRight ||
             command == UITextEditCommand::MoveEnd) && atSharedBoundary(targetCaret))
        {
            plan.nextCaretAffinity = UITextEditCaretAffinity::Upstream;
        }
        return plan;
    }

    if (command == UITextEditCommand::MoveLeft || command == UITextEditCommand::MoveRight)
    {
        if (!extendSelection && atSharedBoundary(currentSelection.caretCodepoint))
        {
            if (command == UITextEditCommand::MoveLeft &&
                caretAffinity == UITextEditCaretAffinity::Downstream)
            {
                plan.nextCaretAffinity = UITextEditCaretAffinity::Upstream;
                return plan;
            }
            if (command == UITextEditCommand::MoveRight &&
                caretAffinity == UITextEditCaretAffinity::Upstream)
            {
                plan.nextCaretAffinity = UITextEditCaretAffinity::Downstream;
                return plan;
            }
        }

        const u32 local = caretPosition - caretText->origin;
        const u32 targetCaret = caretText->origin + (command == UITextEditCommand::MoveLeft
            ? previousGraphemeBoundary(caretText->suffix, local)
            : nextGraphemeBoundary(caretText->suffix, local));
        applyCaret(targetCaret);
        if (command == UITextEditCommand::MoveRight && atSharedBoundary(targetCaret))
        {
            plan.nextCaretAffinity = UITextEditCaretAffinity::Upstream;
        }
        return plan;
    }

    NavigationRows rows{};
    if (textState == UITextEditLayoutText::PendingLayout)
    {
        const auto pending = pendingNavigationRows(text, lines, caretPosition, caretAffinity, command);
        if (!pending) { return Core::failure(UIErrorCode::InvalidText, "Invalid TextEdit live row"); }
        rows = *pending;
    }
    else
    {
        usize index = firstRowEndingAtOrAfter(lines, caretPosition);
        if (caretAffinity == UITextEditCaretAffinity::Downstream &&
            isTextEditSoftWrapBoundary(lines, index, caretPosition))
        {
            ++index;
        }
        rows.source = lines[index];
        if (command == UITextEditCommand::MoveUp && index > 0) { --index; }
        if (command == UITextEditCommand::MoveDown && index + 1U < lines.size()) { ++index; }
        rows.target = lines[index];
    }
    const auto& [caretLine, line] = rows;
    const auto valid = [&](const UITextEditVisualLine& row) {
        return row.beginCodepoint <= row.endCodepoint && row.beginByte <= row.endByte && row.endByte <= text.size();
    };
    if (!valid(caretLine) || !valid(line) ||
        caretPosition < caretLine.beginCodepoint || caretPosition > caretLine.endCodepoint)
    {
        return Core::failure(UIErrorCode::InvalidText, "Invalid TextEdit visual row");
    }
    if (command == UITextEditCommand::MoveHome)
    {
        applyCaret(line.beginCodepoint);
        return plan;
    }
    if (command == UITextEditCommand::MoveEnd)
    {
        applyCaret(line.endCodepoint);
        if (canWrapAt(text, line.endByte)) { plan.nextCaretAffinity = UITextEditCaretAffinity::Upstream; }
        return plan;
    }
    const auto slice = [&](const UITextEditVisualLine& row) noexcept {
        return text.substr(row.beginByte, row.endByte - row.beginByte);
    };
    const u32 caretOffset = caretPosition - caretLine.beginCodepoint;
    if (!preferredX && caretLine.beginByte != line.beginByte)
    {
        const auto source = rowMetrics(caretLine, slice(caretLine), glyphs, font, textState);
        if (!source) { return Core::failure(source.error()); }
        preferredX = textEditCaretHorizontalPosition(caretOffset, fallbackAdvance, *source);
    }
    const auto lineText = slice(line);
    const auto target = rowMetrics(line, lineText, glyphs, font, textState);
    if (!target) { return Core::failure(target.error()); }
    if (!preferredX)
    {
        preferredX = textEditCaretHorizontalPosition(caretOffset, fallbackAdvance, *target);
    }
    if (!std::isfinite(*preferredX) || *preferredX < 0.0F)
    {
        return Core::failure(UIErrorCode::InvalidText, "Invalid TextEdit caret position");
    }
    plan.updatedPreferredX = preferredX;
    const u32 targetCaret = line.beginCodepoint +
                            textEditCodepointFromHorizontalPosition(
                                lineText, *preferredX, fallbackAdvance, *target);
    applyCaret(targetCaret);
    if (targetCaret == line.endCodepoint && canWrapAt(text, line.endByte))
    {
        plan.nextCaretAffinity = UITextEditCaretAffinity::Upstream;
    }
    return plan;
}

std::optional<UITextEditCommandPlan> planTextEditCommand(
    std::string_view text, UITextSelection currentSelection,
    UITextEditCommand command, bool extendSelection) noexcept
{
    const u32 textEnd = nextGraphemeBoundary(
        text, (std::numeric_limits<u32>::max)());
    if (currentSelection.anchorCodepoint > textEnd ||
        currentSelection.caretCodepoint > textEnd ||
        !isTextEditSelectionAligned(text, currentSelection))
    {
        return std::nullopt;
    }
    const u32 selectionBegin =
        (std::min)(currentSelection.anchorCodepoint, currentSelection.caretCodepoint);
    const u32 selectionEnd =
        (std::max)(currentSelection.anchorCodepoint, currentSelection.caretCodepoint);
    UITextEditCommandPlan plan{
        .nextSelection = currentSelection,
        .deleteBeginCodepoint = selectionBegin,
        .deleteEndCodepoint = selectionEnd,
    };

    switch (command)
    {
    case UITextEditCommand::MoveLeft: {
        const u32 nextCaret = !extendSelection && !currentSelection.isCollapsed()
                                  ? selectionBegin
                                  : previousGraphemeBoundary(
                                        text, currentSelection.caretCodepoint);
        plan.nextSelection.caretCodepoint = nextCaret;
        if (!extendSelection) { plan.nextSelection.anchorCodepoint = nextCaret; }
        return plan;
    }
    case UITextEditCommand::MoveRight: {
        const u32 advancedCaret =
            nextGraphemeBoundary(text, currentSelection.caretCodepoint);
        const u32 nextCaret = !extendSelection && !currentSelection.isCollapsed() ? selectionEnd : advancedCaret;
        plan.nextSelection.caretCodepoint = nextCaret;
        if (!extendSelection) { plan.nextSelection.anchorCodepoint = nextCaret; }
        return plan;
    }
    case UITextEditCommand::MoveHome:
        plan.nextSelection.caretCodepoint = 0;
        if (!extendSelection) { plan.nextSelection.anchorCodepoint = 0; }
        return plan;
    case UITextEditCommand::MoveEnd:
        plan.nextSelection.caretCodepoint = textEnd;
        if (!extendSelection) { plan.nextSelection.anchorCodepoint = textEnd; }
        return plan;
    case UITextEditCommand::SelectAll:
        plan.nextSelection = {.anchorCodepoint = 0, .caretCodepoint = textEnd};
        return plan;
    case UITextEditCommand::Backspace:
        plan.deletesText = true;
        if (currentSelection.isCollapsed())
        {
            plan.deleteBeginCodepoint =
                previousGraphemeBoundary(text, currentSelection.caretCodepoint);
            plan.deleteEndCodepoint = currentSelection.caretCodepoint;
        }
        return plan;
    case UITextEditCommand::Delete:
        plan.deletesText = true;
        if (currentSelection.isCollapsed())
        {
            plan.deleteBeginCodepoint = currentSelection.caretCodepoint;
            plan.deleteEndCodepoint =
                nextGraphemeBoundary(text, currentSelection.caretCodepoint);
        }
        return plan;
    case UITextEditCommand::MoveUp:
    case UITextEditCommand::MoveDown:
        return plan;
    }
    return std::nullopt;
}

} // namespace Tina::UI::Detail
