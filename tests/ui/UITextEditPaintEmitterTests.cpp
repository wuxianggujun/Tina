#include <gtest/gtest.h>

#include "detail/UITextEditPaintEmitter.hpp"

#include <tina/ui/UIErrors.hpp>

#include <array>
#include <memory_resource>
#include <string>
#include <vector>

namespace Tina::Tests {
namespace {

class UITextEditPaintEmitterTests : public testing::Test {
  protected:
    UI::Detail::UITextEditPaintScratch scratch{*std::pmr::get_default_resource()};
};

[[nodiscard]] UI::UITextStyle testStyle() noexcept
{
    return UI::UITextStyle{
        .logicalSize = 10.0F,
        .advanceScale = 0.5F,
        .lineHeightScale = 1.5F,
    };
}

[[nodiscard]] UI::UIPremultipliedRgba8Color textColor() noexcept
{
    return UI::premultiply(UI::rgb(0xDDE6ED));
}

[[nodiscard]] UI::UICommittedLayoutEntry testLayout() noexcept
{
    return UI::UICommittedLayoutEntry{
        .effectiveClip = {.x = 0.0F, .y = 0.0F, .width = 100.0F, .height = 100.0F},
        .contentPlacement =
            {
                .contentBox = {.x = 5.0F, .y = 6.0F, .width = 50.0F, .height = 30.0F},
                .origin = {.x = 10.0F, .y = 12.0F},
            },
    };
}

class BorrowInvalidatingRasterizer final : public UI::IUITextRasterizer {
  public:
    [[nodiscard]] Core::Result<UI::UIFontFaceId> openFace(
        std::span<const std::byte>, i32) override
    {
        return Face;
    }

    [[nodiscard]] Core::Status closeFace(UI::UIFontFaceId) noexcept override
    {
        return Core::success();
    }

    [[nodiscard]] Core::Result<UI::UITextMetrics> measure(
        UI::UIFontFaceId, std::string_view utf8, UI::UITextStyle style, UI::UITextRasterScale = {}) override
    {
        return UI::UITextMetrics{
            .measuredSize = {
                .width = static_cast<float>(utf8.size()) * 5.0F,
                .height = utf8.empty() ? 0.0F : style.logicalSize * style.lineHeightScale,
            },
            .codepointCount = static_cast<u32>(utf8.size()),
            .lineCount = utf8.empty() ? 0U : 1U,
        };
    }

    [[nodiscard]] Core::Result<UI::UITextShapeView> shape(
        UI::UIFontFaceId face, std::string_view utf8, UI::UITextStyle style) override
    {
        ++shapeCallCount;
        lastShapeDirection = style.direction;
        auto prepared = prepareGeometry(face, utf8, style);
        if (!prepared) { return Core::failure(prepared.error()); }
        return UI::UITextShapeView{prepared->metrics, prepared->baselineFromLineTop, prepared->scalars};
    }

    [[nodiscard]] Core::Result<UI::UITextRasterBatch> raster(
        UI::UIFontFaceId face, std::string_view utf8, UI::UITextStyle style, UI::UITextRasterScale = {}) override
    {
        ++rasterCallCount;
        lastRasterDirection = style.direction;
        return prepareGeometry(face, utf8, style);
    }

    [[nodiscard]] Core::Result<UI::UITextRasterBatch> prepareGeometry(
        UI::UIFontFaceId, std::string_view utf8, UI::UITextStyle style)
    {
        usize glyphCount = 0;
        u32 byte = 0;
        u32 line = 0;
        float x = 0.0F;
        for (const char character : utf8)
        {
            if (character == '\n')
            {
                ++line;
                ++byte;
                x = 0.0F;
                continue;
            }
            if (glyphCount >= glyphs.size())
            {
                return Core::failure(UI::UIErrorCode::CapacityExceeded,
                                     "Borrow-invalidating rasterizer capacity exhausted");
            }
            const float advance = character == 'B' ? 7.0F : character == '^' ? 0.0F : 3.0F;
            glyphs[glyphCount] = UI::UITextGlyphRaster{
                .face = Face,
                .glyphIndex = static_cast<u32>(static_cast<unsigned char>(character)),
                .clusterByteBegin = byte, .clusterByteEnd = byte + 1U, .line = line,
                .originX = x, .originY = line * style.logicalSize * style.lineHeightScale, .advance = advance,
                .bearingY = style.logicalSize * style.lineHeightScale,
                .width = 1, .height = 1, .coveragePitch = 4,
                .logicalWidth = 1.0F, .logicalHeight = 1.0F, .rasterSize = {1, 1},
            };
            scalars[glyphCount] = {.advance = advance, .visualStartX = x, .visualEndX = x + advance,
                .clusterByteBegin = byte, .clusterByteEnd = byte + 1U, .line = line, .hasVisualPosition = true};
            ++glyphCount;
            ++byte;
            x += advance;
        }
        return UI::UITextRasterBatch{
            .metrics = {
                .measuredSize = {
                    .width = 0.0F,
                    .height = utf8.empty() ? 0.0F : style.logicalSize * style.lineHeightScale,
                },
                .codepointCount = static_cast<u32>(utf8.size()),
                .lineCount = utf8.empty() ? 0U : 1U,
            },
            .baselineFromLineTop = style.logicalSize * style.lineHeightScale,
            .glyphs = std::span<const UI::UITextGlyphRaster>(glyphs.data(), glyphCount),
            .scalars = std::span(scalars).first(glyphCount),
            .coverage = coverage,
        };
    }

    Core::Status setFallbackChain(std::span<const UI::UIFontFaceId>) override { return Core::success(); }
    Core::Status primeGlyphCache(UI::UIFontFaceId, std::span<const std::byte>) override
    { return Core::failure(UI::UIErrorCode::InvalidFont, "Synthetic rasterizer does not accept cooked fonts"); }

    [[nodiscard]] UI::UITextRasterizerCapacity capacity() const noexcept override
    {
        return {.initialFaceCapacity = 1, .maxGlyphsPerRaster = static_cast<u32>(glyphs.size()),
                .coverageByteCapacity = 4};
    }

    static constexpr UI::UIFontFaceId Face{.index = 0, .generation = 1};
    std::array<UI::UITextGlyphRaster, 8> glyphs{};
    std::array<UI::UITextScalarMetrics, 8> scalars{};
    std::array<u8, 4> coverage{255, 255, 255, 255};
    std::unique_ptr<UI::UIGlyphAtlas> atlas = *UI::UIGlyphAtlas::Create({32, 32, 8});
    u32 rasterCallCount = 0;
    u32 shapeCallCount = 0;
    UI::UITextDirection lastShapeDirection = UI::UITextDirection::Auto;
    UI::UITextDirection lastRasterDirection = UI::UITextDirection::Auto;
};

TEST_F(UITextEditPaintEmitterTests, LongSelectionOnlyProcessesRowsNearTheAncestorClip)
{
    BorrowInvalidatingRasterizer rasterizer;
    std::array<UI::Detail::UITextEditVisualLine, 64> lines{};
    std::string text(64, 'A');
    text[32] = 'B';
    UI::Detail::UITextEditVisualLayout visual{};
    ASSERT_TRUE(UI::Detail::buildTextEditVisualLayout(text, 5, 30, 15, 5,
        UI::UITextEditWrapMode::SoftWrap, {}, lines, visual));
    ASSERT_EQ(visual.lineCount, 64U);
    UI::Detail::UITextEditPaintState state{
        .focused = true, .committedText = text, .selection = {0, 64},
        .style = testStyle(), .textColor = textColor(),
        .rasterSource = {.rasterizer = &rasterizer, .face = BorrowInvalidatingRasterizer::Face,
                         .atlas = rasterizer.atlas.get()},
        .multilineEnabled = true, .wrapMode = UI::UITextEditWrapMode::SoftWrap,
        .visualLines = lines, .visualLayout = visual, .scrollY = 32 * 15.0F,
    };
    auto layout = testLayout();
    layout.effectiveClip = {5, 12, 50, 15};
    const auto count = UI::Detail::UITextEditPaintEmitter::countEntries(scratch, layout, state);
    ASSERT_TRUE(count);
    // One visible row plus the two adjacent rows for overhanging glyphs.
    EXPECT_EQ(*count, 6U);
    EXPECT_EQ(rasterizer.rasterCallCount, 3U);
    EXPECT_EQ(rasterizer.shapeCallCount, 0U);
    std::pmr::vector<UI::UICommittedPaintEntry> output;
    output.reserve(*count);
    u32 ordinal = 0;
    const auto result = UI::Detail::UITextEditPaintEmitter::append(scratch, output, layout, ordinal, state);
    ASSERT_TRUE(result);
    EXPECT_FALSE(result->caret);
    ASSERT_EQ(output.size(), *count);
    EXPECT_EQ(ordinal, *count);
    EXPECT_EQ(rasterizer.rasterCallCount, 6U);
    EXPECT_EQ(rasterizer.shapeCallCount, 0U);
    EXPECT_FLOAT_EQ(output[2].worldRect.width, 7.0F);
    EXPECT_FLOAT_EQ(output[3].worldRect.y, 12.0F);

    // Even when the ancestor hides the entire edit, keep its scroll for hit testing.
    state.followCaretY = true;
    layout.effectiveClip = {};
    output.clear();
    EXPECT_EQ(UI::Detail::UITextEditPaintEmitter::countEntries(scratch, layout, state), 0U);
    const auto hidden = UI::Detail::UITextEditPaintEmitter::append(scratch, output, layout, ordinal, state);
    ASSERT_TRUE(hidden);
    EXPECT_FLOAT_EQ(hidden->scrollY, visual.maximumScrollY);
    EXPECT_FALSE(hidden->caret);
    EXPECT_TRUE(output.empty());
    EXPECT_EQ(rasterizer.rasterCallCount, 6U);
    EXPECT_EQ(rasterizer.shapeCallCount, 0U);
}

TEST_F(UITextEditPaintEmitterTests, ScrolledUtf8SelectionPaintsOnlyTheLastNonemptyRow)
{
    // Each pair is two scalars but four bytes. Wrap 32 pairs per row.
    std::string text;
    for (int i = 0; i < 1024; ++i) { text += "中A"; }
    text += "\n\n猫B\n";
    std::array<UI::Detail::UITextEditVisualLine, 35> lines{};
    UI::Detail::UITextEditVisualLayout visual{};
    ASSERT_TRUE(UI::Detail::buildTextEditVisualLayout(text, 320, 15, 15, 5,
        UI::UITextEditWrapMode::SoftWrap, {}, lines, visual));
    ASSERT_EQ(visual.lineCount, lines.size());
    EXPECT_EQ(lines[32].beginByte, 4097U);
    EXPECT_EQ(lines[32].endByte, 4097U);
    EXPECT_EQ(lines[33].beginByte, 4098U);
    EXPECT_EQ(lines[33].endByte, 4102U);
    EXPECT_EQ(lines.back().beginByte, text.size());
    EXPECT_EQ(lines.back().endByte, text.size());
    const UI::Detail::UITextEditPaintState state{
        .focused = true, .committedText = text, .selection = {2050, 2052},
        .style = testStyle(), .textColor = textColor(), .multilineEnabled = true,
        .wrapMode = UI::UITextEditWrapMode::SoftWrap, .visualLines = lines,
        .visualLayout = visual, .scrollY = lines[33].top,
    };
    auto layout = testLayout();
    layout.effectiveClip = {5, 12, 50, 15};
    std::pmr::vector<UI::UICommittedPaintEntry> output;
    output.reserve(4);
    u32 ordinal = 0;
    ASSERT_EQ(UI::Detail::UITextEditPaintEmitter::countEntries(scratch, layout, state), 4U);
    const auto result = UI::Detail::UITextEditPaintEmitter::append(scratch, output, layout, ordinal, state);
    ASSERT_TRUE(result);
    ASSERT_TRUE(result->caret);
    ASSERT_EQ(output.size(), 4U);
    EXPECT_EQ(output[0].solidFill, state.selectionColor);
    EXPECT_FLOAT_EQ(output[0].worldRect.width, 10.0F);
    EXPECT_FLOAT_EQ(result->caret->worldRect.x, 20.0F);
    EXPECT_FLOAT_EQ(result->caret->worldRect.y, 12.0F);

    // A range past the snapshot must fail in both passes before emitting anything.
    lines[33].endByte += 2;
    output.clear();
    ordinal = 0;
    EXPECT_FALSE(UI::Detail::UITextEditPaintEmitter::countEntries(scratch, layout, state));
    EXPECT_FALSE(UI::Detail::UITextEditPaintEmitter::append(scratch, output, layout, ordinal, state));
    EXPECT_TRUE(output.empty());
    EXPECT_EQ(ordinal, 0U);
}

TEST_F(UITextEditPaintEmitterTests, VisualRowsEmitPerRowSelectionAndCaret)
{
    const std::array lines{
        UI::Detail::UITextEditVisualLine{.beginCodepoint = 0, .endCodepoint = 1,
                                         .beginScalarIndex = 0, .beginByte = 0, .endByte = 1, .top = 0.0F},
        UI::Detail::UITextEditVisualLine{.beginCodepoint = 2, .endCodepoint = 3,
                                         .beginScalarIndex = 1, .beginByte = 2, .endByte = 3, .top = 15.0F},
    };
    const UI::Detail::UITextEditPaintState state{
        .focused = true,
        .committedText = "A\nB",
        .selection = {.anchorCodepoint = 0, .caretCodepoint = 3},
        .style = testStyle(),
        .textColor = textColor(),
        .multilineEnabled = true,
        .visualLines = lines,
        .visualLayout = {.lineCount = 2, .lineHeight = 15.0F, .contentHeight = 30.0F},
    };
    EXPECT_EQ(UI::Detail::UITextEditPaintEmitter::countEntries(scratch, testLayout(), state), 5U);

    std::pmr::vector<UI::UICommittedPaintEntry> output;
    output.reserve(5);
    u32 nextPaintOrdinal = 0;
    const auto paintResult = UI::Detail::UITextEditPaintEmitter::append(scratch,
        output, testLayout(), nextPaintOrdinal, state);

    ASSERT_EQ(output.size(), 5U);
    EXPECT_EQ(output[0].solidFill, state.selectionColor);
    EXPECT_FLOAT_EQ(output[0].worldRect.y, 12.0F);
    EXPECT_FLOAT_EQ(output[1].worldRect.y, 12.0F);
    EXPECT_EQ(output[2].solidFill, state.selectionColor);
    EXPECT_FLOAT_EQ(output[2].worldRect.y, 27.0F);
    EXPECT_FLOAT_EQ(output[3].worldRect.y, 27.0F);
    EXPECT_FLOAT_EQ(output[4].worldRect.x, 15.0F);
    EXPECT_FLOAT_EQ(output[4].worldRect.y, 27.0F);
    ASSERT_TRUE(paintResult.has_value()) << (paintResult ? "" : paintResult.error().message);
    ASSERT_TRUE(paintResult->caret.has_value());
    EXPECT_EQ(paintResult->caret->worldRect, output[4].worldRect);
    EXPECT_EQ(nextPaintOrdinal, 5U);
}

TEST_F(UITextEditPaintEmitterTests, SoftWrapCaretAffinitySelectsTheSharedBoundaryRow)
{
    const std::array lines{
        UI::Detail::UITextEditVisualLine{
            .beginCodepoint = 0, .endCodepoint = 1,
            .beginScalarIndex = 0, .beginByte = 0, .endByte = 1, .top = 0.0F},
        UI::Detail::UITextEditVisualLine{
            .beginCodepoint = 1, .endCodepoint = 2,
            .beginScalarIndex = 1, .beginByte = 1, .endByte = 2, .top = 15.0F},
    };
    UI::Detail::UITextEditPaintState state{
        .focused = true,
        .committedText = "AB",
        .selection = {.anchorCodepoint = 1, .caretCodepoint = 1},
        .caretAffinity = UI::Detail::UITextEditCaretAffinity::Upstream,
        .style = testStyle(),
        .textColor = textColor(),
        .multilineEnabled = true,
        .wrapMode = UI::UITextEditWrapMode::SoftWrap,
        .visualLines = lines,
        .visualLayout = {.lineCount = 2, .lineHeight = 15.0F, .contentHeight = 30.0F},
    };

    std::pmr::vector<UI::UICommittedPaintEntry> output;
    output.reserve(UI::Detail::UITextEditPaintEmitter::countEntries(scratch, testLayout(), state).value());
    u32 nextPaintOrdinal = 0;
    auto paintResult = UI::Detail::UITextEditPaintEmitter::append(scratch,
        output, testLayout(), nextPaintOrdinal, state);
    ASSERT_TRUE(paintResult.has_value()) << (paintResult ? "" : paintResult.error().message);
    ASSERT_TRUE(paintResult->caret.has_value());
    EXPECT_FLOAT_EQ(paintResult->caret->worldRect.y, 12.0F);

    state.caretAffinity = UI::Detail::UITextEditCaretAffinity::Downstream;
    output.clear();
    nextPaintOrdinal = 0;
    paintResult = UI::Detail::UITextEditPaintEmitter::append(scratch,
        output, testLayout(), nextPaintOrdinal, state);
    ASSERT_TRUE(paintResult.has_value()) << (paintResult ? "" : paintResult.error().message);
    ASSERT_TRUE(paintResult->caret.has_value());
    EXPECT_FLOAT_EQ(paintResult->caret->worldRect.y, 27.0F);
}

TEST_F(UITextEditPaintEmitterTests, MultilineLfPaintKeepsRowsClippedAndCountsDrawableGlyphs)
{
    const UI::Detail::UITextEditPaintState state{
        .committedText = "A\nB",
        .style = testStyle(),
        .textColor = textColor(),
    };
    EXPECT_EQ(UI::Detail::UITextEditPaintEmitter::countEntries(scratch, testLayout(), state), 2U);

    std::pmr::vector<UI::UICommittedPaintEntry> output;
    output.reserve(2);
    u32 nextPaintOrdinal = 0;
    const auto paintResult = UI::Detail::UITextEditPaintEmitter::append(scratch,
        output, testLayout(), nextPaintOrdinal, state);

    ASSERT_EQ(output.size(), 2U);
    EXPECT_FLOAT_EQ(output[0].worldRect.x, 10.0F);
    EXPECT_FLOAT_EQ(output[0].worldRect.y, 12.0F);
    EXPECT_FLOAT_EQ(output[1].worldRect.x, 10.0F);
    EXPECT_FLOAT_EQ(output[1].worldRect.y, 27.0F);
    EXPECT_EQ(output[0].effectiveClip, testLayout().contentPlacement.contentBox);
    ASSERT_TRUE(paintResult);
    EXPECT_FALSE(paintResult->caret.has_value());
    EXPECT_EQ(nextPaintOrdinal, 2U);
}
TEST_F(UITextEditPaintEmitterTests, CountsAndEmitsUnfocusedCommittedText)
{
    const UI::Detail::UITextEditPaintState state{
        .committedText = "ABC",
        .style = testStyle(),
        .textColor = textColor(),
    };
    EXPECT_EQ(UI::Detail::UITextEditPaintEmitter::countEntries(scratch, testLayout(), state), 3U);

    std::pmr::vector<UI::UICommittedPaintEntry> output;
    output.reserve(3);
    u32 nextPaintOrdinal = 4;
    const UI::UICommittedLayoutEntry layout = testLayout();
    const auto paintResult = UI::Detail::UITextEditPaintEmitter::append(scratch,
        output, layout, nextPaintOrdinal, state);

    ASSERT_EQ(output.size(), 3U);
    EXPECT_FLOAT_EQ(output[0].worldRect.x, 10.0F);
    EXPECT_FLOAT_EQ(output[0].worldRect.y, 12.0F);
    EXPECT_FLOAT_EQ(output[2].worldRect.x, 20.0F);
    EXPECT_EQ(output[0].effectiveClip, layout.contentPlacement.contentBox);
    EXPECT_EQ(output[0].paintOrdinal, 4U);
    EXPECT_EQ(output[2].paintOrdinal, 6U);
    ASSERT_TRUE(paintResult);
    EXPECT_FALSE(paintResult->caret.has_value());
    EXPECT_EQ(nextPaintOrdinal, 7U);
}

TEST_F(UITextEditPaintEmitterTests, EmitsSelectionBeforeSelectedTextAndPlacesReverseCaretAtSelectionStart)
{
    const UI::UIPremultipliedRgba8Color selectionColor = UI::premultiply(UI::rgb(0x1266AA));
    const UI::UIPremultipliedRgba8Color caretColor = UI::premultiply(UI::rgb(0xF2C94C));
    const UI::Detail::UITextEditPaintState state{
        .focused = true,
        .committedText = "ABC",
        .selection = {.anchorCodepoint = 2, .caretCodepoint = 1},
        .style = testStyle(),
        .textColor = textColor(),
        .selectionColor = selectionColor,
        .caretColor = caretColor,
    };
    EXPECT_EQ(UI::Detail::UITextEditPaintEmitter::countEntries(scratch, testLayout(), state), 5U);

    std::pmr::vector<UI::UICommittedPaintEntry> output;
    output.reserve(5);
    u32 nextPaintOrdinal = 0;
    const auto paintResult = UI::Detail::UITextEditPaintEmitter::append(scratch,
        output, testLayout(), nextPaintOrdinal, state);

    ASSERT_EQ(output.size(), 5U);
    // The full line is shaped/drawn together after selection backgrounds.
    EXPECT_EQ(output[0].kind, UI::UICommittedPaintKind::SolidQuad);
    EXPECT_EQ(output[0].solidFill, selectionColor);
    EXPECT_FLOAT_EQ(output[0].worldRect.x, 15.0F);
    EXPECT_FLOAT_EQ(output[0].worldRect.y, 12.0F);
    EXPECT_FLOAT_EQ(output[0].worldRect.width, 5.0F);
    EXPECT_FLOAT_EQ(output[0].worldRect.height, 15.0F);
    EXPECT_EQ(output[1].solidFill, textColor());
    EXPECT_FLOAT_EQ(output[1].worldRect.x, 10.0F);
    EXPECT_EQ(output[1].paintOrdinal, 1U);
    EXPECT_EQ(output[2].paintOrdinal, 2U);
    EXPECT_EQ(output[3].paintOrdinal, 3U);
    EXPECT_FLOAT_EQ(output[4].worldRect.x, 15.0F);
    EXPECT_FLOAT_EQ(output[4].worldRect.width, 2.0F);
    EXPECT_EQ(output[4].solidFill, caretColor);
    EXPECT_EQ(output[4].paintOrdinal, 4U);
    ASSERT_TRUE(paintResult.has_value()) << (paintResult ? "" : paintResult.error().message);
    ASSERT_TRUE(paintResult->caret.has_value());
    EXPECT_EQ(paintResult->caret->worldRect, output[4].worldRect);
    EXPECT_EQ(nextPaintOrdinal, 5U);
}

TEST_F(UITextEditPaintEmitterTests, ReverseSelectionOnLaterRowIncludesEntireLastGraphemeOnly)
{
    const std::array lines{
        UI::Detail::UITextEditVisualLine{.beginCodepoint = 0, .endCodepoint = 1, .endByte = 1},
        UI::Detail::UITextEditVisualLine{.beginCodepoint = 2, .endCodepoint = 7, .beginByte = 2, .endByte = 8, .top = 15.0F},
    };
    UI::Detail::UITextEditPaintState state{
        .focused = true, .committedText = "X\nAe\u0301BC", .style = testStyle(), .textColor = {},
        .multilineEnabled = true, .visualLines = lines,
        .visualLayout = {.lineCount = 2, .lineHeight = 15.0F, .contentHeight = 30.0F},
    };
    // End inside the e + accent cluster, then exactly on its trailing boundary.
    // Both must include the accent and exclude B and C.
    for (const u32 end : {4U, 5U})
    {
        state.selection = {end, 3};
        const auto count = UI::Detail::UITextEditPaintEmitter::countEntries(scratch, testLayout(), state);
        ASSERT_EQ(count, 2U);
        std::pmr::vector<UI::UICommittedPaintEntry> output;
        output.reserve(*count);
        u32 ordinal = 0;
        const auto caret = UI::Detail::UITextEditPaintEmitter::append(scratch, output, testLayout(), ordinal, state);
        ASSERT_TRUE(caret && caret->caret);
        ASSERT_EQ(output.size(), *count);
        EXPECT_EQ(output.front().solidFill, state.selectionColor);
        EXPECT_EQ(output.front().worldRect, (UI::UILogicalRect{15.0F, 27.0F, 10.0F, 15.0F}));
        EXPECT_EQ(caret->caret->worldRect, (UI::UILogicalRect{15.0F, 27.0F, 2.0F, 15.0F}));
    }
}

TEST_F(UITextEditPaintEmitterTests, ReplacesSelectionWithPreeditAndPlacesCaretAtPreeditCursor)
{
    const UI::Detail::UITextEditPaintState state{
        .focused = true,
        .preeditActive = true,
        .committedText = "ABC",
        .selection = {.anchorCodepoint = 1, .caretCodepoint = 2},
        .preeditText = "xy",
        .preeditCursorCodepoint = 1,
        .style = testStyle(),
        .textColor = textColor(),
    };
    EXPECT_EQ(UI::Detail::UITextEditPaintEmitter::countEntries(scratch, testLayout(), state), 5U);

    std::pmr::vector<UI::UICommittedPaintEntry> output;
    output.reserve(5);
    u32 nextPaintOrdinal = 8;
    const auto paintResult = UI::Detail::UITextEditPaintEmitter::append(scratch,
        output, testLayout(), nextPaintOrdinal, state);

    const UI::UIPremultipliedRgba8Color expectedPreedit = UI::premultiply(UI::UIStraightSrgba8Color{
        .red = 0,
        .green = 180,
        .blue = 255,
        .alpha = 255,
    });
    ASSERT_EQ(output.size(), 5U);
    EXPECT_EQ(output[0].solidFill, textColor());
    EXPECT_EQ(output[1].solidFill, expectedPreedit);
    EXPECT_EQ(output[2].solidFill, expectedPreedit);
    EXPECT_EQ(output[3].solidFill, textColor());
    EXPECT_FLOAT_EQ(output[4].worldRect.x, 20.0F);
    EXPECT_EQ(output[4].paintOrdinal, 12U);
    ASSERT_TRUE(paintResult.has_value()) << (paintResult ? "" : paintResult.error().message);
    ASSERT_TRUE(paintResult->caret.has_value());
    EXPECT_EQ(paintResult->caret->worldRect, output[4].worldRect);
    EXPECT_EQ(nextPaintOrdinal, 13U);
}

TEST_F(UITextEditPaintEmitterTests, SingleLineUsesRasterDirectionAndPositionsForSelectionAndCaret)
{
    BorrowInvalidatingRasterizer rasterizer;
    UI::Detail::UITextEditPaintState state{
        .focused = true, .committedText = "ABC", .selection = {2, 2},
        .style = testStyle(), .textColor = textColor(),
        .rasterSource = {.rasterizer = &rasterizer, .face = rasterizer.Face, .atlas = rasterizer.atlas.get()},
    };
    for (const auto direction : {UI::UITextDirection::Auto, UI::UITextDirection::LeftToRight,
                                 UI::UITextDirection::RightToLeft})
    {
        state.style.direction = direction;
        for (const bool selected : {false, true})
        {
            state.selection = {selected ? 3U : 2U, 2U};
            rasterizer.shapeCallCount = rasterizer.rasterCallCount = 0;
            const auto count = UI::Detail::UITextEditPaintEmitter::countEntries(scratch, testLayout(), state);
            ASSERT_EQ(count, selected ? 5U : 4U);
            EXPECT_EQ(rasterizer.shapeCallCount, 0U);
            EXPECT_EQ(rasterizer.rasterCallCount, 1U);
            EXPECT_EQ(rasterizer.lastRasterDirection, direction);

            std::pmr::vector<UI::UICommittedPaintEntry> output;
            output.reserve(*count);
            u32 ordinal = 0;
            const auto caret = UI::Detail::UITextEditPaintEmitter::append(scratch, output, testLayout(), ordinal, state);
            ASSERT_TRUE(caret && caret->caret);
            EXPECT_EQ(rasterizer.shapeCallCount, 0U);
            EXPECT_EQ(rasterizer.rasterCallCount, 2U);
            EXPECT_EQ(rasterizer.lastRasterDirection, direction);
            ASSERT_EQ(output.size(), *count);
            EXPECT_FLOAT_EQ(caret->caret->worldRect.x, 20.0F);
            EXPECT_EQ(output.front().glyphRunOrigin, output.back().glyphRunOrigin);
            EXPECT_FLOAT_EQ(output.back().glyphRunOrigin.y, 27.0F);
            if (selected) { EXPECT_FLOAT_EQ(output.front().worldRect.width, 3.0F); }
        }
    }
}

TEST_F(UITextEditPaintEmitterTests, ReshapedVisualRowsDoNotReadInvalidatedBorrowedScalars)
{
    BorrowInvalidatingRasterizer rasterizer;
    const std::array lines{
        UI::Detail::UITextEditVisualLine{
            .beginCodepoint = 0, .endCodepoint = 1, .beginScalarIndex = 0,
            .beginByte = 0, .endByte = 1, .top = 0.0F},
        UI::Detail::UITextEditVisualLine{
            .beginCodepoint = 2, .endCodepoint = 3, .beginScalarIndex = 1,
            .beginByte = 2, .endByte = 3, .top = 15.0F},
    };
    const UI::Detail::UITextEditPaintState state{
        .focused = true,
        .committedText = "A\nB",
        .selection = {.anchorCodepoint = 3, .caretCodepoint = 3},
        .style = testStyle(),
        .textColor = textColor(),
        .rasterSource = {.rasterizer = &rasterizer,
                         .face = BorrowInvalidatingRasterizer::Face, .atlas = rasterizer.atlas.get()},
        .multilineEnabled = true,
        .visualLines = lines,
        .visualLayout = {.lineCount = 2, .lineHeight = 15.0F, .contentHeight = 30.0F},
    };

    std::pmr::vector<UI::UICommittedPaintEntry> output;
    output.reserve(UI::Detail::UITextEditPaintEmitter::countEntries(scratch, testLayout(), state).value());
    u32 nextPaintOrdinal = 0;
    const auto paintResult = UI::Detail::UITextEditPaintEmitter::append(scratch,
        output, testLayout(), nextPaintOrdinal, state);

    EXPECT_EQ(rasterizer.rasterCallCount, 4U); // Both rows in preflight and paint.
    EXPECT_EQ(rasterizer.shapeCallCount, 0U);
    ASSERT_EQ(output.size(), 3U);
    EXPECT_FLOAT_EQ(output[0].worldRect.x, 10.0F);
    EXPECT_FLOAT_EQ(output[1].worldRect.x, 10.0F);
    EXPECT_FLOAT_EQ(output[1].worldRect.y, 27.0F);
    ASSERT_TRUE(paintResult.has_value()) << (paintResult ? "" : paintResult.error().message);
    ASSERT_TRUE(paintResult->caret.has_value());
    EXPECT_FLOAT_EQ(paintResult->caret->worldRect.x, 17.0F);
    EXPECT_FLOAT_EQ(paintResult->caret->worldRect.y, 27.0F);
}

TEST_F(UITextEditPaintEmitterTests, SelectionUsesRasterPositionsAndPreservesUpstreamCaret)
{
    BorrowInvalidatingRasterizer rasterizer;
    const std::array lines{
        UI::Detail::UITextEditVisualLine{.beginCodepoint = 0, .endCodepoint = 1, .endByte = 1},
        UI::Detail::UITextEditVisualLine{.beginCodepoint = 1, .endCodepoint = 2, .beginScalarIndex = 1,
                                         .beginByte = 1, .endByte = 2, .top = 15.0F},
        UI::Detail::UITextEditVisualLine{.beginCodepoint = 3, .endCodepoint = 3, .beginScalarIndex = 2,
                                         .beginByte = 3, .endByte = 3, .top = 30.0F},
        UI::Detail::UITextEditVisualLine{.beginCodepoint = 4, .endCodepoint = 5, .beginScalarIndex = 2,
                                         .beginByte = 4, .endByte = 5, .top = 45.0F},
    };
    auto layout = testLayout();
    layout.contentPlacement.contentBox.height = 70.0F;
    UI::Detail::UITextEditPaintState state{
        .focused = true, .committedText = "AB\n\nC", .selection = {2, 1},
        .caretAffinity = UI::Detail::UITextEditCaretAffinity::Upstream,
        .style = testStyle(), .textColor = textColor(),
        .rasterSource = {.rasterizer = &rasterizer, .face = rasterizer.Face, .atlas = rasterizer.atlas.get()},
        .multilineEnabled = true, .visualLines = lines,
        .visualLayout = {.lineCount = 4, .lineHeight = 15.0F, .contentHeight = 60.0F},
    };
    const auto count = UI::Detail::UITextEditPaintEmitter::countEntries(scratch, layout, state);
    ASSERT_EQ(count, 5U);
    EXPECT_EQ(rasterizer.shapeCallCount, 0U);
    EXPECT_EQ(rasterizer.rasterCallCount, 3U);
    std::pmr::vector<UI::UICommittedPaintEntry> output;
    output.reserve(*count);
    u32 ordinal = 0;
    const auto caret = UI::Detail::UITextEditPaintEmitter::append(scratch, output, layout, ordinal, state);
    ASSERT_TRUE(caret && caret->caret);
    EXPECT_EQ(rasterizer.shapeCallCount, 0U);
    EXPECT_EQ(rasterizer.rasterCallCount, 6U);
    ASSERT_EQ(output.size(), *count);
    EXPECT_EQ(output[1].solidFill, state.selectionColor);
    EXPECT_FLOAT_EQ(output[1].worldRect.width, 7.0F);
    EXPECT_FLOAT_EQ(output[1].worldRect.y, 27.0F);
    EXPECT_FLOAT_EQ(caret->caret->worldRect.x, 13.0F);
    EXPECT_FLOAT_EQ(caret->caret->worldRect.y, 12.0F);

    state.selection = {2, 4}; // Only the two line breaks, including the empty row.
    rasterizer.shapeCallCount = 0;
    EXPECT_EQ(UI::Detail::UITextEditPaintEmitter::countEntries(scratch, layout, state), 4U);
    EXPECT_EQ(rasterizer.shapeCallCount, 0U);
    output.clear();
    ordinal = 0;
    ASSERT_TRUE(UI::Detail::UITextEditPaintEmitter::append(scratch, output, layout, ordinal, state));
    EXPECT_EQ(rasterizer.shapeCallCount, 0U);
    ASSERT_EQ(output.size(), 4U);
    EXPECT_FLOAT_EQ(output.back().worldRect.y, 57.0F);
}

TEST_F(UITextEditPaintEmitterTests, TransparentTextStillRastersPreeditAfterSelectionCollapses)
{
    BorrowInvalidatingRasterizer rasterizer;
    const UI::Detail::UITextEditPaintState state{
        .focused = true, .preeditActive = true, .committedText = "ACA", .selection = {2, 1},
        .preeditText = "B", .preeditCursorCodepoint = 1, .style = testStyle(), .textColor = {},
        .rasterSource = {.rasterizer = &rasterizer, .face = rasterizer.Face, .atlas = rasterizer.atlas.get()},
    };
    const auto count = UI::Detail::UITextEditPaintEmitter::countEntries(scratch, testLayout(), state);
    ASSERT_EQ(count, 2U);
    EXPECT_EQ(rasterizer.rasterCallCount, 1U);
    EXPECT_EQ(rasterizer.shapeCallCount, 0U);
    std::pmr::vector<UI::UICommittedPaintEntry> output;
    output.reserve(*count);
    u32 ordinal = 0;
    const auto caret = UI::Detail::UITextEditPaintEmitter::append(scratch, output, testLayout(), ordinal, state);
    ASSERT_TRUE(caret && caret->caret);
    EXPECT_EQ(rasterizer.shapeCallCount, 0U);
    EXPECT_EQ(rasterizer.rasterCallCount, 2U);
    ASSERT_EQ(output.size(), *count);
    EXPECT_EQ(output[0].kind, UI::UICommittedPaintKind::Glyph);
    EXPECT_FLOAT_EQ(output[0].worldRect.x, 13.0F);
    EXPECT_FLOAT_EQ(caret->caret->worldRect.x, 20.0F);
}

TEST_F(UITextEditPaintEmitterTests, TransparentMultilineOnlyRastersTheRowContainingPreedit)
{
    BorrowInvalidatingRasterizer rasterizer;
    const UI::Detail::UITextEditPaintState state{
        .focused = true, .preeditActive = true, .committedText = "A\nC\nD", .selection = {2, 2},
        .preeditText = "B", .preeditCursorCodepoint = 1, .layoutRevision = 1,
        .style = testStyle(), .textColor = {},
        .rasterSource = {.rasterizer = &rasterizer, .face = rasterizer.Face, .atlas = rasterizer.atlas.get()},
        .availableWidth = 50.0F, .multilineEnabled = true,
    };
    auto layout = testLayout();
    layout.contentPlacement.contentBox.height = 60.0F;
    ASSERT_EQ(UI::Detail::UITextEditPaintEmitter::countEntries(scratch, layout, state), 2U);
    EXPECT_EQ(rasterizer.rasterCallCount, 1U);
    std::pmr::vector<UI::UICommittedPaintEntry> output;
    output.reserve(2);
    u32 ordinal = 0;
    const auto result = UI::Detail::UITextEditPaintEmitter::append(scratch, output, layout, ordinal, state);
    ASSERT_TRUE(result && result->caret);
    ASSERT_EQ(output.size(), 2U);
    EXPECT_EQ(rasterizer.rasterCallCount, 2U);
    EXPECT_EQ(rasterizer.shapeCallCount, 1U); // Composed layout only.
    EXPECT_FLOAT_EQ(output.front().worldRect.y, 27.0F);
    EXPECT_FLOAT_EQ(result->caret->worldRect.x, 17.0F);
    EXPECT_EQ(output.front().glyphRunOrigin, output.back().glyphRunOrigin);
}

TEST_F(UITextEditPaintEmitterTests, TransparentSelectionAndEmptyCaretKeepMetricsWithoutRasterOrAtlas)
{
    BorrowInvalidatingRasterizer rasterizer;
    UI::Detail::UITextEditPaintState state{
        .focused = true, .committedText = "ABC", .selection = {1, 2},
        .style = testStyle(), .textColor = {},
        .rasterSource = {.rasterizer = &rasterizer, .face = rasterizer.Face},
    };
    state.style.direction = UI::UITextDirection::RightToLeft;
    const auto layout = testLayout();
    ASSERT_EQ(UI::Detail::UITextEditPaintEmitter::countEntries(scratch, layout, state), 2U);
    EXPECT_EQ(rasterizer.shapeCallCount, 1U);
    std::pmr::vector<UI::UICommittedPaintEntry> output;
    output.reserve(2);
    u32 ordinal = 0;
    auto result = UI::Detail::UITextEditPaintEmitter::append(scratch, output, layout, ordinal, state);
    ASSERT_TRUE(result && result->caret);
    ASSERT_EQ(output.size(), 2U);
    EXPECT_FLOAT_EQ(output.front().worldRect.x, 13.0F);
    EXPECT_FLOAT_EQ(output.front().worldRect.width, 7.0F);
    EXPECT_FLOAT_EQ(result->caret->worldRect.x, 20.0F);
    EXPECT_EQ(rasterizer.lastShapeDirection, state.style.direction);
    EXPECT_EQ(rasterizer.shapeCallCount, 2U);

    state.committedText = {};
    state.selection = {};
    state.textColor = textColor();
    output.clear();
    ASSERT_EQ(UI::Detail::UITextEditPaintEmitter::countEntries(scratch, layout, state), 1U);
    result = UI::Detail::UITextEditPaintEmitter::append(scratch, output, layout, ordinal, state);
    ASSERT_TRUE(result && result->caret);
    ASSERT_EQ(output.size(), 1U);
    EXPECT_FLOAT_EQ(result->caret->worldRect.x, 10.0F);
    EXPECT_FLOAT_EQ(output.front().glyphRunOrigin.y, 27.0F);
    EXPECT_EQ(rasterizer.shapeCallCount, 3U);
    EXPECT_EQ(rasterizer.rasterCallCount, 0U);
}

TEST_F(UITextEditPaintEmitterTests, ZeroAdvanceGlyphDoesNotMoveFollowingGlyphOrCaret)
{
    BorrowInvalidatingRasterizer rasterizer;
    const std::array lines{
        UI::Detail::UITextEditVisualLine{
            .beginCodepoint = 0, .endCodepoint = 3, .beginScalarIndex = 0,
            .beginByte = 0, .endByte = 3, .top = 0.0F},
    };
    const UI::Detail::UITextEditPaintState state{
        .focused = true,
        .committedText = "A^B",
        .selection = {.anchorCodepoint = 3, .caretCodepoint = 3},
        .style = testStyle(),
        .textColor = textColor(),
        .rasterSource = {.rasterizer = &rasterizer,
                         .face = BorrowInvalidatingRasterizer::Face, .atlas = rasterizer.atlas.get()},
        .multilineEnabled = true,
        .visualLines = lines,
        .visualLayout = {.lineCount = 1, .lineHeight = 15.0F, .contentHeight = 15.0F},
    };

    std::pmr::vector<UI::UICommittedPaintEntry> output;
    output.reserve(UI::Detail::UITextEditPaintEmitter::countEntries(scratch, testLayout(), state).value());
    u32 nextPaintOrdinal = 0;
    const auto paintResult = UI::Detail::UITextEditPaintEmitter::append(scratch,
        output, testLayout(), nextPaintOrdinal, state);

    ASSERT_EQ(output.size(), 4U);
    EXPECT_FLOAT_EQ(output[1].worldRect.x, 13.0F);
    EXPECT_FLOAT_EQ(output[2].worldRect.x, 13.0F);
    ASSERT_TRUE(paintResult.has_value()) << (paintResult ? "" : paintResult.error().message);
    ASSERT_TRUE(paintResult->caret.has_value());
    EXPECT_FLOAT_EQ(paintResult->caret->worldRect.x, 20.0F);
}

TEST_F(UITextEditPaintEmitterTests, MultilinePreeditUsesSoftWrapAndVerticalScrollForCaret)
{
    const UI::Detail::UITextEditPaintState state{
        .focused = true,
        .preeditActive = true,
        .committedText = "ABCD",
        .selection = {.anchorCodepoint = 2, .caretCodepoint = 2},
        .preeditText = "xy",
        .preeditCursorCodepoint = 1,
        .style = testStyle(),
        .textColor = textColor(),
        .availableWidth = 12.0F,
        .multilineEnabled = true,
        .wrapMode = UI::UITextEditWrapMode::SoftWrap,
        .scrollY = 15.0F,
    };
    UI::UICommittedLayoutEntry layout = testLayout();
    layout.contentPlacement.contentBox.width = 12.0F;

    std::pmr::vector<UI::UICommittedPaintEntry> output;
    output.reserve(UI::Detail::UITextEditPaintEmitter::countEntries(scratch, layout, state).value());
    u32 nextPaintOrdinal = 0;
    const auto paintResult = UI::Detail::UITextEditPaintEmitter::append(scratch,
        output, layout, nextPaintOrdinal, state);

    ASSERT_EQ(output.size(), 7U);
    ASSERT_TRUE(paintResult.has_value()) << (paintResult ? "" : paintResult.error().message);
    ASSERT_TRUE(paintResult->caret.has_value());
    EXPECT_FLOAT_EQ(paintResult->caret->worldRect.x, 15.0F);
    EXPECT_FLOAT_EQ(paintResult->caret->worldRect.y, 12.0F);
    EXPECT_EQ(paintResult->caret->effectiveClip,
              (UI::UILogicalRect{.x = 5.0F, .y = 6.0F, .width = 12.0F, .height = 30.0F}));
    EXPECT_EQ(output.back().worldRect, paintResult->caret->worldRect);
}

TEST_F(UITextEditPaintEmitterTests, ClippedPreeditKeepsAbsoluteTintOffsetsAndBothPartialRows)
{
    const UI::Detail::UITextEditPaintState state{
        .focused = true, .preeditActive = true, .committedText = "中A文BCD",
        .selection = {3, 3}, .preeditText = "xy", .preeditCursorCodepoint = 1,
        .style = testStyle(), .textColor = textColor(), .availableWidth = 10.0F,
        .multilineEnabled = true, .wrapMode = UI::UITextEditWrapMode::SoftWrap,
        .scrollY = 15.0F,
    };
    auto layout = testLayout();
    layout.contentPlacement.contentBox.width = 10.0F;
    layout.effectiveClip = {5, 26, 10, 2}; // One pixel each of 文x and yB.
    const auto count = UI::Detail::UITextEditPaintEmitter::countEntries(scratch, layout, state);
    ASSERT_EQ(count, 5U);
    std::pmr::vector<UI::UICommittedPaintEntry> output;
    output.reserve(*count);
    u32 ordinal = 0;
    const auto result = UI::Detail::UITextEditPaintEmitter::append(scratch, output, layout, ordinal, state);
    ASSERT_TRUE(result);
    ASSERT_TRUE(result->caret);
    ASSERT_EQ(output.size(), *count);
    EXPECT_EQ(output[0].solidFill, textColor());
    EXPECT_NE(output[1].solidFill, textColor());
    EXPECT_EQ(output[2].solidFill, output[1].solidFill);
    EXPECT_EQ(output[3].solidFill, textColor());
    EXPECT_FLOAT_EQ(output[0].worldRect.y, 12.0F);
    EXPECT_FLOAT_EQ(output[2].worldRect.y, 27.0F);
    EXPECT_FLOAT_EQ(result->caret->worldRect.y, 27.0F);
    EXPECT_EQ(result->caret->effectiveClip, layout.effectiveClip);
}

TEST_F(UITextEditPaintEmitterTests, CachedPreeditReplacesUtf8SelectionAndSurvivesScratchReuse)
{
    UI::Detail::UITextEditPaintState state{
        .focused = true, .preeditActive = true, .committedText = "中A原文B",
        .selection = {4, 2}, .preeditText = "你好", .preeditCursorCodepoint = 1,
        .layoutRevision = 1,
        .style = testStyle(), .textColor = textColor(), .availableWidth = 10.0F,
        .multilineEnabled = true, .wrapMode = UI::UITextEditWrapMode::SoftWrap,
    };
    auto layout = testLayout();
    layout.contentPlacement.contentBox = {10, 12, 10, 45};
    for (const bool overwriteRows : {false, true})
    {
        const auto count = UI::Detail::UITextEditPaintEmitter::countEntries(scratch, layout, state);
        ASSERT_EQ(count, 6U);
        if (overwriteRows)
        {
            // An edit without committed rows must invalidate the shared row storage.
            const UI::Detail::UITextEditPaintState other{
                .committedText = "X", .style = testStyle(), .textColor = textColor(), .multilineEnabled = true};
            ASSERT_TRUE(UI::Detail::UITextEditPaintEmitter::countEntries(scratch, layout, other));
        }
        std::pmr::vector<UI::UICommittedPaintEntry> output;
        output.reserve(*count);
        u32 ordinal = 0;
        const auto result = UI::Detail::UITextEditPaintEmitter::append(
            scratch, output, layout, ordinal, state);
        ASSERT_TRUE(result && result->caret);
        ASSERT_EQ(output.size(), *count);
        EXPECT_EQ(std::string_view(scratch.composition.data(), scratch.composition.size()), "中A你好B");
        EXPECT_EQ(output[1].solidFill, textColor());
        EXPECT_NE(output[2].solidFill, textColor());
        EXPECT_EQ(output[3].solidFill, output[2].solidFill);
        EXPECT_EQ(output[4].solidFill, textColor());
        EXPECT_FLOAT_EQ(result->caret->worldRect.x, output[3].worldRect.x);
        EXPECT_FLOAT_EQ(result->caret->worldRect.y, output[3].worldRect.y);
    }
    // Moving the replacement range need not change the document layout.
    state.selection = {0, 2};
    ASSERT_TRUE(UI::Detail::UITextEditPaintEmitter::countEntries(scratch, layout, state));
    EXPECT_EQ(std::string_view(scratch.composition.data(), scratch.composition.size()), "你好原文B");
    EXPECT_EQ(scratch.visualLines.front().endCodepoint, 2U);
    state.availableWidth = layout.contentPlacement.contentBox.width = 15.0F;
    ASSERT_TRUE(UI::Detail::UITextEditPaintEmitter::countEntries(scratch, layout, state));
    EXPECT_EQ(scratch.visualLines.front().endCodepoint, 3U);
    state.style.logicalSize = 15.0F;
    ++state.layoutRevision;
    ASSERT_TRUE(UI::Detail::UITextEditPaintEmitter::countEntries(scratch, layout, state));
    EXPECT_EQ(scratch.visualLines.front().endCodepoint, 2U);
}

TEST_F(UITextEditPaintEmitterTests, TransparentCommittedTextOnlyBudgetsVisiblePreeditAndCaret)
{
    const UI::Detail::UITextEditPaintState state{
        .focused = true, .preeditActive = true, .committedText = "ABCDE",
        .selection = {2, 2}, .preeditText = "x", .preeditCursorCodepoint = 1,
        .style = testStyle(), .textColor = {}};
    auto count = UI::Detail::UITextEditPaintEmitter::countEntries(scratch, testLayout(), state);
    ASSERT_TRUE(count);
    EXPECT_EQ(*count, 2U);
    std::pmr::vector<UI::UICommittedPaintEntry> output;
    output.reserve(*count);
    u32 ordinal = 0;
    const auto result = UI::Detail::UITextEditPaintEmitter::append(scratch, output, testLayout(), ordinal, state);
    ASSERT_TRUE(result) << result.error().message;
    EXPECT_EQ(output.size(), 2U);
}

} // namespace
} // namespace Tina::Tests
