#pragma once

#include <tina/asset_format/World2DSnapshot.hpp>
#include <tina/asset/MediaCook.hpp>
#include <tina/editor/EditorDocumentTabs.hpp>
#include <tina/ui/UIEventRouting.hpp>
#include <tina/ui/UIImageSource.hpp>
#include <tina/ui/UILayout.hpp>
#include <tina/ui/UIRoutedPointerListenerToken.hpp>

#include <array>
#include <optional>
#include <string>
#include <vector>

namespace Tina::EditorApp::WorkspaceInternal {

// A routed event may be followed by a tab, selection or project change before
// updateUI gets to the inspector. Never resolve a gesture against a new target.
struct InspectorTarget final {
    Editor::EditorDocumentKey document{};
    Core::u64 revision{};
    Core::u64 selection{};
    Core::u32 entity{};
    Core::u32 project{};
    Core::u64 tabSwitches{};
    bool operator==(const InspectorTarget&) const = default;

    // FX fields and a rename of an explicit hierarchy row belong to the
    // document even if the viewport selection changes during input routing.
    [[nodiscard]] InspectorTarget documentOnly() const noexcept
    {
        auto owner = *this;
        owner.selection = 0U;
        owner.entity = 0U;
        return owner;
    }
};

enum class InspectorToolAction : Core::u8 {
    ToggleReferences, Locate, Reimport, ChangeAudioStorage,
    ColorSpace, Filter, Wrap, Mipmaps, Compression, ApplyTexture, RevertTexture,
    TogglePivotMode, ResetRegion, CenterPivot,
};

struct InspectorToolRequest final {
    InspectorToolAction action{};
    Core::AssetId asset{};
    Core::u64 catalog{};
    InspectorTarget target{};
};

struct InspectorReference final {
    Core::AssetId asset{};
    Core::u64 key{};
    std::string label;
    Core::u32 entity{};
};

struct AssetInspectorTools final {
    UI::UINodeId controls{}, importRow{}, importInfo{}, reimport{}, changeStorage{};
    UI::UINodeId toggleReferences{}, locate{};
    UI::UINodeId texturePanel{}, color{}, filter{}, wrap{}, mips{}, compression{}, columns{}, rowsInput{}, apply{}, revert{};
    UI::UILayoutStyle textureLayout{};
    Asset::TextureImportSettings draft{};
    bool textureVisible{};
    UI::UILayoutStyle layout{}, importLayout{};
    std::vector<InspectorReference> rows;
    Core::u64 nextKey{1};
    Core::AssetId owner{};
    InspectorTarget scene{};
    Core::u64 catalog{};
    bool reverse{};
    bool dirty{true};
};

struct SpriteRegion final {
    float left{}, top{}, right{1.0F}, bottom{1.0F};
    float pivotX{0.5F}, pivotY{0.5F};
    bool operator==(const SpriteRegion&) const = default;
};

struct SpriteRegionControl final {
    UI::UINodeId root{}, canvas{}, mode{}, reset{}, center{}, summary{};
    UI::UILayoutStyle layout{};
    UI::UILogicalRect imageRect{};
    UI::UIImageSource image{};
    SpriteRegion value{};
    bool pivotMode{};
    bool flipX{}, flipY{};
    bool available{};
    bool editable{};
};

struct InspectorGesture final {
    InspectorTarget target{};
    Core::u64 catalog{};
    Platform::PointerId pointer{};
    UI::UILogicalPoint start{}, current{};
    UI::UILogicalRect canvas{};
    Core::usize index{};
    float initial{};
    SpriteRegion region{};
    bool pivot{};
    bool released{};
    bool cancelled{};
    bool changed{};
    bool needsPreview{true};
};

struct EditorInspectorTools final {
    static constexpr Core::usize AxisCount = 9;
    std::array<UI::UINodeId, AxisCount> fields{};
    std::array<std::optional<float>, AxisCount> values{};
    std::array<std::array<UI::UIRoutedPointerListenerToken, 4>, AxisCount + 1> listeners{};
    AssetInspectorTools assets{};
    SpriteRegionControl sprite{};
    std::optional<InspectorGesture> gesture;
    std::optional<InspectorToolRequest> request;
    Core::u64 catalog{1};
};

} // namespace Tina::EditorApp::WorkspaceInternal
