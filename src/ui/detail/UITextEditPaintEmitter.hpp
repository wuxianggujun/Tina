#pragma once

#include "UITextPaintEmitter.hpp"
#include "UITextEditModel.hpp"
#include "UITextTruncation.hpp"

#include <tina/core/base/Types.hpp>
#include <tina/ui/UICommittedLayout.hpp>
#include <tina/ui/UICommittedPaint.hpp>
#include <tina/ui/UIText.hpp>
#include <tina/ui/UITextEdit.hpp>

#include <memory_resource>
#include <optional>
#include <string_view>
#include <vector>

namespace Tina::UI::Detail {

struct UITextEditPaintState final {
    bool focused = false;
    bool preeditActive = false;
    std::string_view committedText{};
    UITextSelection selection{};
    UITextEditCaretAffinity caretAffinity = UITextEditCaretAffinity::Downstream;
    std::string_view preeditText{};
    u32 preeditCursorCodepoint = 0;
    UITextStyle style{};
    UIContentAlignment alignment{};
    UIPremultipliedRgba8Color textColor{};
    UIPremultipliedRgba8Color selectionColor = premultiply(UITextEditPaint{}.selectionBackgroundColor);
    UIPremultipliedRgba8Color caretColor = premultiply(UITextEditPaint{}.caretColor);
    UITextPaintRasterSource rasterSource{};
    // Single-line overflow policy plus the geometry it is resolved against. Both
    // widths come from the committed content placement, so truncation never
    // re-derives geometry from worldRect + padding. A non-positive
    // availableWidth disables truncation, which keeps unmeasured/zero-size boxes
    // on Clip behaviour; a positive intrinsicWidth that already fits skips the
    // measure work entirely.
    UITextOverflow overflow = UITextOverflow::Clip;
    UITextWrapMode textWrapMode = UITextWrapMode::NoWrap;
    UITextLineClamp textLineClamp{};
    float availableWidth = 0.0F;
    float intrinsicWidth = 0.0F;
    bool multilineEnabled = false;
    UITextEditWrapMode wrapMode = UITextEditWrapMode::NoWrap;
    std::span<const UITextEditVisualLine> visualLines{};
    UITextEditVisualLayout visualLayout{};
    bool followCaretY = false;
    float scrollY = 0.0F;
    float scrollX = 0.0F;
};

// Geometry emitted for the focused TextEdit caret. UIContext publishes this
// value only after the complete Layout/Hit/Paint/Semantics transaction commits,
// so platform IME placement never observes a half-published UI candidate.
struct UITextEditCaretGeometry final {
    UILogicalRect worldRect{};
    UILogicalRect effectiveClip{};
    float scrollX = 0.0F;
};

struct UITextEditPaintResult final {
    std::optional<UITextEditCaretGeometry> caret{};
    // An ancestor may clip the caret even after the edit scrolled to it.
    float scrollY = 0.0F;
};

// Scratch belongs to UIContext, never to the stack or a process-global cache.
// Capacity grows with actual text and is reused by measurement/count/paint.
struct UITextEditPaintScratch final {
    // One focused edit per UIContext. The two paint passes may share the
    // composition and visualLines below, never rasterizer-owned scalar views.
    struct CountedPreedit final {
        UINodeId node{};
        UITextPaintRangeTint tint{};
        u32 caret = 0;
        usize lineCount = 0;
    };

    explicit UITextEditPaintScratch(std::pmr::memory_resource& resource)
        : lineLayout(resource), truncation(resource), composition(&resource), visualLines(&resource) {}

    UITextLineLayout lineLayout;
    UITextTruncationScratch truncation;
    std::pmr::vector<char> composition;
    std::pmr::vector<UITextEditVisualLine> visualLines;
    std::optional<CountedPreedit> countedPreedit;
};

class UITextEditPaintEmitter final {
  public:
    [[nodiscard]] static Core::Result<usize> countEntries(
        UITextEditPaintScratch& scratch, const UICommittedLayoutEntry& layoutEntry,
        const UITextEditPaintState& state) noexcept;

    [[nodiscard]] static Core::Result<UITextEditPaintResult>
    append(UITextEditPaintScratch& scratch, std::pmr::vector<UICommittedPaintEntry>& output,
           const UICommittedLayoutEntry& layoutEntry, u32& nextPaintOrdinal,
           const UITextEditPaintState& state, bool reuseCountedPreedit = false) noexcept;
};

} // namespace Tina::UI::Detail
