#pragma once

#include "EditorIconAtlas.generated.hpp"

#include <tina/core/id/AssetId.hpp>
#include <tina/ui/UIIcon.hpp>

#include <cstddef>

namespace Tina::EditorApp::WorkspaceInternal {

[[nodiscard]] inline constexpr Core::AssetId editorIconAtlasAssetId() noexcept
{
    Core::AssetId::Bytes bytes{};
    bytes[0] = std::byte{0x54};
    bytes[1] = std::byte{0x49};
    bytes[2] = std::byte{0x4E};
    bytes[3] = std::byte{0x41};
    bytes[4] = std::byte{0x45};
    bytes[5] = std::byte{0x44};
    bytes[6] = std::byte{0x49};
    bytes[7] = std::byte{0x54};
    bytes[8] = std::byte{0x4F};
    bytes[9] = std::byte{0x52};
    bytes[15] = std::byte{0x04};
    return *Core::AssetId::fromBytes(bytes);
}

// The generated strip contains 2x glyphs. Pack the upload in rows and leave
// transparent space around asset symbols so the 48/40 px thumbnail slots
// display a 24/20 px glyph. Toolbar and tree icons sample the inner rect.
inline constexpr auto EditorIconSheet = [] {
    constexpr Core::u32 columns = 10U;
    constexpr Core::u32 cell = EditorIconRasterExtent;
    constexpr std::array symbols{
        EditorIcon::Sprite, EditorIcon::TileMap, EditorIcon::Mesh, EditorIcon::SkinnedMesh,
        EditorIcon::Prefab, EditorIcon::AudioPlayer, EditorIcon::AnimatedSprite, EditorIcon::World,
        EditorIcon::Navigation, EditorIcon::Emitter, EditorIcon::Paint, EditorIcon::Cook, EditorIcon::Scene};
    struct Sheet {
        Core::u32 width = columns * cell;
        Core::u32 height = 0;
        std::array<UI::UIImagePixelRect, EditorIconCount> glyphs{};
        std::array<UI::UIImagePixelRect, EditorIconCount> previews{};
    } sheet;
    constexpr Core::u32 side = 2U * cell;
    constexpr Core::u32 perRow = columns / 2U;
    for (Core::u32 i = 0; i < symbols.size(); ++i) {
        const auto index = static_cast<Core::u32>(symbols[i]);
        const auto x = i % perRow * side;
        const auto y = i / perRow * side;
        sheet.previews[index] = {x, y, side, side};
        sheet.glyphs[index] = {x + cell / 2U, y + cell / 2U, cell, cell};
        sheet.height = y + side;
    }
    const auto start = sheet.height;
    Core::u32 slot = 0;
    for (Core::u32 i = 0; i < EditorIconCount; ++i) {
        if (sheet.glyphs[i].width) continue;
        const auto y = start + slot / columns * cell;
        sheet.glyphs[i] = {slot % columns * cell, y, cell, cell};
        sheet.previews[i] = sheet.glyphs[i];
        sheet.height = y + cell;
        ++slot;
    }
    return sheet;
}();

[[nodiscard]] inline constexpr UI::UIIconContent
editorIconContent(EditorIcon icon) noexcept
{
    return UI::UIIconContent{
        .source = {
            .texture = editorIconAtlasAssetId(),
            .sourcePixels = EditorIconSheet.glyphs[static_cast<Core::u32>(icon)],
            .texturePixelExtent = {
                .width = EditorIconSheet.width,
                .height = EditorIconSheet.height,
            },
            .intrinsicLogicalSize = {
                .width = static_cast<float>(EditorIconLogicalExtent),
                .height = static_cast<float>(EditorIconLogicalExtent),
            },
        },
        .sampling = UI::UIImageSampling::Linear,
    };
}

[[nodiscard]] inline constexpr UI::UIImageSource editorAssetIconSource(EditorIcon icon) noexcept
{
    auto source = editorIconContent(icon).source;
    source.sourcePixels = EditorIconSheet.previews[static_cast<Core::u32>(icon)];
    const auto extent = static_cast<float>(source.sourcePixels.width) / EditorIconRasterScale;
    source.intrinsicLogicalSize = {extent, extent};
    return source;
}

} // namespace Tina::EditorApp::WorkspaceInternal
