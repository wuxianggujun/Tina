#pragma once

// Tina Editor desktop composition: shared retained tool chrome backed by
// validated World2D and World3D authoring documents and Scene GPU previews.

#include <tina/core/base/Types.hpp>

#include "EditorAnimationPreview.hpp"
#include "core/io/PathUtil.hpp"
#include "EditorCompositeImageResolver.hpp"
#include "EditorDoubleClick.hpp"
#include "EditorFileDialog.hpp"
#include "EditorFrameProfile.hpp"
#include "EditorIconResources.hpp"
#include "EditorInspectorTools.hpp"
#include "EditorSettingsText.hpp"
#include "EditorSourceImportLaunchOptions.hpp"
#include "EditorSourceImportTransaction.hpp"
#include "EditorSourceImportSelection.hpp"
#include "EditorSourceImportService.hpp"
#include "EditorSourceWatch.hpp"
#include <future>
#include "EditorWorkspaceUiRecipes.hpp"

#include <tina/animation3d/Skeleton3D.hpp>
#include <tina/audio/AudioEngine.hpp>
#include <tina/audio/EncodedPcmStreamer.hpp>
#if defined(TINA_EDITOR_AUDIO_MINIAUDIO)
#include <tina/audio/miniaudio/MiniaudioDevice.hpp>
#endif
#include <tina/asset/AssetGpuMesh.hpp>
#include <tina/asset/AssetGpuShader.hpp>
#include <tina/asset/AssetGpuTexture.hpp>
#include <tina/asset/AssetErrors.hpp>
#include <tina/asset/AssetSystem.hpp>
#include <tina/asset/CatalogCook.hpp>
#include <tina/asset/CatalogPackage.hpp>
#include <tina/asset/CatalogPackageChangeDetector.hpp>
#include <tina/asset/CatalogPackagePublish.hpp>
#include <tina/asset/CatalogPackageValidation.hpp>
#include <tina/asset/CookedAssetFile.hpp>
#include <tina/asset/Mesh3DBindingRegistry.hpp>
#include <tina/asset/Mesh3DShaderOverride.hpp>
#include <tina/asset/MediaCook.hpp>
#include <tina/asset/ShaderBindingRegistry.hpp>
#include <tina/asset/SourceImportCapture.hpp>
#include <tina/asset/SourceImportPipeline.hpp>
#include <tina/asset/SourceImportPlan.hpp>
#include <tina/asset/SourceImportProbe.hpp>
#include <tina/asset/Sprite2DBindingRegistry.hpp>
#include <tina/asset/TileChunkRender.hpp>
#include <tina/asset/TileMapInstance.hpp>
#include <tina/asset_format/PrefabPayload.hpp>
#include <tina/asset_format/SourceImportMetadataFormat.hpp>
#include <tina/asset_format/TilesetPayload.hpp>
#include <tina/asset_format/World2DSnapshot.hpp>
#include <tina/core/base/ScopeExit.hpp>
#include <tina/core/error/Error.hpp>
#include <tina/core/io/ReadFile.hpp>
#include <tina/core/io/WriteFile.hpp>
#include <tina/core/text/ArgParser.hpp>
#include <tina/core/text/JsonWriter.hpp>
#include <tina/core/text/ParseFloat.hpp>
#include <tina/core/text/ParseInteger.hpp>
#include <tina/core/text/Utf8.hpp>
#include <tina/desktop/DesktopEngine.hpp>
#include <tina/platform/Clipboard.hpp>
#include <tina/platform/PlatformFrame.hpp>
#include <tina/platform/ShellReveal.hpp>
#include <tina/gameplay2d/Scene2DRuntime.hpp>
#include <tina/gameplay3d/Scene3DRuntime.hpp>
#include <tina/editor/EditorNodePropertyOperations.hpp>
#include <tina/editor/EditorDocumentTabs.hpp>
#include <tina/editor/EditorErrors.hpp>
#include <tina/editor/EditorMarqueeSelection.hpp>
#include <tina/editor/EditorPlaySession.hpp>
#include <tina/editor/EditorProjectCreation.hpp>
#include <tina/editor/EditorSceneOperations.hpp>
#include <tina/editor/EditorTransformGizmo.hpp>
#include <tina/editor/EditorViewportGrid.hpp>
#include <tina/editor/EditorViewportNavigation.hpp>
#include <tina/editor/EditorViewportPick.hpp>
#include <tina/editor/Fx2DAuthoringDocument.hpp>
#include <tina/editor/Fx2DAuthoringFile.hpp>
#include <tina/editor/Navigation2DAuthoringDocument.hpp>
#include <tina/editor/ProjectAssetBrowser.hpp>
#include <tina/editor/SpriteAnimationAuthoringDocument.hpp>
#include <tina/editor/SpriteAnimationAuthoringFile.hpp>
#include <tina/editor/TileMapAuthoringDocument.hpp>
#include <tina/editor/TileMapAuthoringFile.hpp>
#include <tina/editor/TileMapGameplaySpawnPlan.hpp>
#include <tina/editor/World2DAuthoringDocument.hpp>
#include <tina/editor/World2DAuthoringFile.hpp>
#include <tina/editor/World3DAuthoringDocument.hpp>
#include <tina/editor/World3DAuthoringFile.hpp>
#include <tina/editor_app/EditorApplication.hpp>
#include <tina/render/FramePin.hpp>
#include <tina/render/RenderDevice.hpp>
#include <tina/render/RenderScene.hpp>
#include <tina/runtime/GameApplication.hpp>
#include <tina/runtime/GameState.hpp>
#include <tina/runtime/PlatformEvents.hpp>
#include <tina/runtime/PrimaryWindowUI.hpp>
#include <tina/runtime/RunExitReason.hpp>
#include <tina/scene/Camera2D.hpp>
#include <tina/scene/ExtractRenderScene.hpp>
#include <tina/scene/Fx2DFactory.hpp>
#include <tina/scene/MeshRenderer3D.hpp>
#include <tina/scene/PerspectiveCamera3D.hpp>
#include <tina/scene/PrefabInstantiate.hpp>
#include <tina/scene/SpriteAnimator2D.hpp>
#include <tina/scene/World.hpp>
#include <tina/scene/World2DSnapshot.hpp>
#include <tina/ui/UIElement.hpp>
#include <tina/ui/UICollapsibleSection.hpp>
#include <tina/ui/UIColorField.hpp>
#include <tina/ui/UIColorPicker.hpp>
#include <tina/ui/UIContextConfig.hpp>
#include <tina/ui/UIDataGrid.hpp>
#include <tina/ui/UIDialog.hpp>
#include <tina/ui/UIListView.hpp>
#include <tina/ui/UILayout.hpp>
#include <tina/ui/UILayoutDebugger.hpp>
#include <tina/ui/UIPaint.hpp>
#include <tina/ui/UISnackbar.hpp>
#include <tina/ui/UIStyle.hpp>
#include <tina/ui/UITheme.hpp>
#include <tina/ui/UITreeView.hpp>
#include <tina/ui/UIVirtualGridView.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <bitset>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <format>
#include <functional>
#include <future>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <memory_resource>
#include <numbers>
#include <optional>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#include <Psapi.h>
#pragma comment(lib, "Psapi.lib")
#endif

namespace Tina::EditorApp::WorkspaceInternal {

namespace UI = Tina::UI;
using Tina::Core::u8;
using Tina::Core::u32;
using Tina::Core::u64;
inline constexpr u64 DefaultFrameCount = 0;
inline constexpr u32 DefaultFrameDelayMilliseconds = 0;
inline constexpr u32 WindowLogicalWidth = 1280;
inline constexpr u32 WindowLogicalHeight = 800;
inline constexpr float LeftDockInitialFraction = 0.165F;
inline constexpr float MainCenterInitialFraction = 0.785F;
inline constexpr float ViewportInitialFraction = 0.68F;
inline constexpr u32 HierarchyMaterializedCapacity = 64;
inline constexpr u32 ProjectAssetTypeFilterCount = 7;
inline constexpr u32 ProjectAssetCompactIdCharacterCount = 4;
inline constexpr u32 SourceImportColumnCapacity = 3;
inline constexpr float SourceImportGridHeight = 128.0F;
inline constexpr float SourceImportKindColumnWidth = 88.0F;
inline constexpr float SourceImportSourceColumnWidth = 190.0F;
inline constexpr float SourceImportStatusColumnWidth = 84.0F;
inline constexpr u32 OutputColumnCapacity = 3;
inline constexpr u32 EditorOutputHistoryCapacity = 64U;
inline constexpr Core::usize OutputMessagePreviewBytes = 160U;
// A tall bottom dock can show the entire log. Allow one paint entry per
// preview byte plus the level, context and row chrome, on top of the workspace.
inline constexpr Core::usize EditorPaintSnapshotCapacity =
    UI::UIContextCapacityConfig::DefaultNodeCapacity +
    EditorOutputHistoryCapacity * (OutputMessagePreviewBytes + 28U);
inline constexpr u32 LayoutDebugProjectionCapacity = 4096;
inline constexpr u32 LayoutDebugTreeMaterializedCapacity = 96;
inline constexpr u32 LayoutDebugDetailRowCount = 25;
inline constexpr u32 LayoutDebugOverlayCommandsPerNode = 4;
// Each overlay border quad is split around the debugger window so no outline
// paints across it. A border strip is thin on its short axis, so a single split
// along the long axis is exact and yields at most two pieces per quad.
inline constexpr u32 LayoutDebugOverlayExclusionSplitFactor = 2;
inline constexpr u32 LayoutDebugSelectedOverlayCommandCapacity = 12;
inline constexpr u32 LayoutDebugDisplayListEntryCapacity = 48U * 1024U;
inline constexpr u64 LayoutDebugProfileWarmupFrameCount = 30U;
inline constexpr u64 LayoutDebugProfileMutationFrameCount = 120U;
inline constexpr u64 LayoutDebugProfileCooldownFrameCount = 5U;
inline constexpr u64 LayoutDebugProfileMinimumFrameCount =
    LayoutDebugProfileWarmupFrameCount +
    LayoutDebugProfileMutationFrameCount +
    LayoutDebugProfileCooldownFrameCount;
inline constexpr u32 EditorRenderDrawCallHeadroom = 1024U;
inline constexpr u32 EditorRenderDrawCallCapacity =
    LayoutDebugDisplayListEntryCapacity + EditorRenderDrawCallHeadroom;
static_assert(
    LayoutDebugDisplayListEntryCapacity >=
    LayoutDebugProjectionCapacity * LayoutDebugOverlayCommandsPerNode *
            LayoutDebugOverlayExclusionSplitFactor +
        LayoutDebugSelectedOverlayCommandCapacity *
            LayoutDebugOverlayExclusionSplitFactor + EditorPaintSnapshotCapacity);
static_assert(EditorRenderDrawCallCapacity % 1024U == 0U);
static_assert(EditorRenderDrawCallCapacity < 65535U);
inline constexpr float OutputSeverityColumnWidth = 76.0F;
inline constexpr float OutputContextColumnWidth = 132.0F;
inline constexpr float OutputMessageColumnWidth = 720.0F;
inline constexpr u32 InitialAuthoringEntityCount = 5;
inline constexpr u32 InitialWorld2DAuthoringEntityCount = 17;
inline constexpr u32 AnimationVisibleFrameSlots = 6;
inline constexpr u32 DocumentTabSlots = 7;
inline constexpr u32 RecentProjectCapacity = 10;
// Status-bar frame metrics refresh interval. Long enough that the readout text
// is byte-identical across most frames, short enough to stay legible as a live
// reading.
inline constexpr double StatusFrameMetricIntervalSeconds = 0.25;
inline constexpr float SnackbarSlideDistance = 8.0F;
// Above the compact list threshold, the caption gets the full card width
// below the thumbnail, including four-digit tile numbers.
inline constexpr float TilePaletteMinimumItemWidth = 96.0F;
inline constexpr float TilePaletteItemHeight = 88.0F;
inline constexpr u32 TilePaletteVisibleRows = 3U;
inline constexpr u32 TilePaletteMaxColumns = 10U;
inline constexpr u32 TilePaletteOverscanRows = 1U;
// Fractional scrolling can expose one extra row between the two overscan bands.
inline constexpr u32 TilePaletteMaterializedCapacity =
    TilePaletteMaxColumns * (TilePaletteVisibleRows + 1U + 2U * TilePaletteOverscanRows);
inline constexpr u32 MainMenuCount = 4;
inline constexpr u32 AutomaticColorPickerVisibleStage = 52;
inline constexpr u32 AutomaticFinalSelectionCommitStage = 56;
inline constexpr u32 AutomaticAuthoringStageCount = 57;
// Covers the stages that need more than one frame: the scene Add picker and the
// Delete dialog each spend an extra frame opening and confirming.
inline constexpr u64 AutomaticAuthoringFrameReserve = 13;
inline constexpr float AutomaticInspectorCaptureInset = 8.0F;
inline constexpr u64 AutomaticAuthoringMinimumFrameCount =
    static_cast<u64>(AutomaticAuthoringStageCount) +
    AutomaticAuthoringFrameReserve;
inline constexpr u32 EditorLayoutRegionCount = 9;
inline constexpr u32 GpuViewportSpriteCount = 2;
inline constexpr u32 GpuViewportMeshCount = 3;
// Auto-demo fixture recipe: the original 9 Texture/Sprite/Tileset/Mesh/Material
// assets plus AudioClip 0x60, TileMap 0x42, one TileMapChunk, Fx2D 0x70, and
// NavigationGrid2D 0x52. World2D resource nodes reference those identities, and
// preview treats them as required Catalog loads. Loaded count is the required
// scene/document set (original 7 plus AudioClip, TileMap, Fx2D, NavigationGrid2D,
// and the TileMap's cooked chunk).
inline constexpr u32 AutoDemoFixtureCatalogEntryCount = 14;
inline constexpr u32 AutoDemoFixtureCatalogAssetsLoaded = 12;
inline constexpr u32 InitialTileMapWidthCells = 8;
inline constexpr u32 InitialTileMapHeightCells = 4;
inline constexpr u32 TileMapAuthoringLayerCapacity = 16;
inline constexpr u32 TileMapAuthoringObjectCapacity = 128;
inline constexpr u32 InitialTileMapCellCount = 12;
inline constexpr u32 InitialTileMapChunkCount = 2;
inline constexpr Tina::AssetFormat::TileMapLayerId InitialTileMapLayerId = 1;
inline constexpr Tina::Core::u8 NavigationPreviewAssetMarker = 0x52U;
inline constexpr u32 EditorGameplaySpawnSchema = 0x5453504EU;
inline constexpr u32 EditorGameplaySpawnVersion = 1;
inline constexpr u32 EditorPlayerArchetypeId = 1;
inline constexpr u32 EditorCrateArchetypeId = 2;
inline constexpr float PreviewWorldWidth = 16.0F;
inline constexpr float PreviewWorldHeight = 9.0F;
inline constexpr float PreviewWorld3DCameraDistance = 8.0F;
// Angle conversions come from Tina::Math rather than a local copy of the same two
// constants.
using Tina::Math::DegreesToRadians;
using Tina::Math::RadiansToDegrees;
// Vertical field of view of the 3D preview camera. Single definition on purpose:
// the pick ray must be built from the same value the viewport projects with, and a
// drifted second copy yields picking that misses by a little without ever looking
// obviously wrong.
inline constexpr float ViewportPerspectiveFovDegrees = 55.0F;
inline constexpr Tina::Core::usize ViewportGridVisualNodeCapacity =
    Tina::Editor::EditorViewportGridSegmentCapacity;
inline constexpr Tina::Core::usize ViewportGizmoVisualNodeCapacity = 256;
inline constexpr Tina::Core::usize ViewportPreselectionVisualNodeCapacity = 1;
// Four box edges, or one ellipse ring, per CollisionShape2D. Capacity bounds how
// many shapes an outline pass can draw; extra shapes are skipped, never dropped
// from the document.
inline constexpr Tina::Core::usize ViewportCollisionShapeVisualNodeCapacity = 128;
// One stroke is a single transaction. Reject an oversized batch in full.
inline constexpr Tina::Core::usize TileBrushStrokeCellCapacity = 4096;
inline constexpr Tina::Core::usize TileBrushMapStride = Tina::AssetFormat::TileMapWire::MaxDimension;
// Four edges for the cell cursor and four for the rectangle preview.
inline constexpr Tina::Core::usize TileBrushCursorVisualNodeCapacity = 8;
inline constexpr Tina::Core::usize ViewportOrientationAxisCount = 3;
inline constexpr float ViewportOrientationCompassExtent = 82.0F;
inline constexpr float ViewportOrientationCompass2DExtent = 58.0F;
inline constexpr float ViewportOrientationCompassInset = 12.0F;
inline constexpr float ViewportOrientationAxisLength = 25.0F;
inline constexpr float ViewportOrientationAxis2DLength = 18.0F;
inline constexpr float ViewportOrientationEndpointExtent = 18.0F;
inline constexpr float ViewportOrientationCenterExtent = 6.0F;
inline constexpr Tina::Core::usize ViewportOrientationOrbLayerCount = 5;
inline constexpr Tina::Core::usize ViewportMarqueeCandidateCapacity = 64;
inline constexpr Tina::Core::usize ViewportTransformTargetCapacity =
    ViewportMarqueeCandidateCapacity;
inline constexpr u64 ViewportPrimaryPointerToken = 1;
namespace EditorShortcutActions {

inline constexpr Tina::InputActionId Control{1};
inline constexpr Tina::InputActionId Shift{2};
inline constexpr Tina::InputActionId Save{3};
inline constexpr Tina::InputActionId Undo{4};
inline constexpr Tina::InputActionId Redo{5};
inline constexpr Tina::InputActionId Duplicate{6};
inline constexpr Tina::InputActionId CopySelection{23};
inline constexpr Tina::InputActionId PasteSelection{24};
inline constexpr Tina::InputActionId DeleteSelection{7};
inline constexpr Tina::InputActionId Switch2D{8};
inline constexpr Tina::InputActionId Switch3D{9};
inline constexpr Tina::InputActionId FrameAll{10};
inline constexpr Tina::InputActionId FocusSelection{11};
inline constexpr Tina::InputActionId Play{12};
inline constexpr Tina::InputActionId Step{13};
inline constexpr Tina::InputActionId Stop{14};
inline constexpr Tina::InputActionId Escape{15};
// Held-modifier only, like Control and Shift: nothing is bound to Alt alone. It
// selects the tile brush's sample-under-cursor behaviour.
inline constexpr Tina::InputActionId Alt{17};
inline constexpr Tina::InputActionId PlayerForward{18};
inline constexpr Tina::InputActionId PlayerLeft{19};
inline constexpr Tina::InputActionId PlayerJump{20};
inline constexpr Tina::InputActionId PlayerBackward{21};
inline constexpr Tina::InputActionId PlayerRight{22};
inline constexpr Tina::InputActionId CommandPalette{25};
inline constexpr Tina::InputActionId RenameSelection{26};

}
// namespace EditorShortcutActions
inline 
[[nodiscard]] constexpr Tina::Core::AssetId editorAssetId(u8 marker)
{
    Tina::Core::AssetId::Bytes bytes{};
    bytes[0] = static_cast<std::byte>(marker);
    return *Tina::Core::AssetId::fromBytes(bytes);
}
// Empty roots still require a nonzero dependency. Keep the demo atlas assignable.
inline constexpr Core::AssetId UnassignedTilesetId = editorAssetId(0xF9U);
inline void appendGameplayU32(std::vector<std::byte>& bytes, u32 value)
{
    for (u32 shift = 0; shift < 32U; shift += 8U) {
        bytes.push_back(static_cast<std::byte>((value >> shift) & 0xFFU));
    }
}
[[nodiscard]] inline Tina::Core::Result<std::vector<std::byte>>
encodeEditorGameplaySpawns(
    std::span<const Tina::Editor::TileMapGameplaySpawnRecord> records)
{
    constexpr u32 HeaderBytes = 8;
    constexpr u32 RecordBytes = 28;
    std::vector<std::byte> bytes;
    bytes.reserve(HeaderBytes + records.size() * RecordBytes);
    appendGameplayU32(bytes, static_cast<u32>(records.size()));
    appendGameplayU32(bytes, RecordBytes);
    for (const Tina::Editor::TileMapGameplaySpawnRecord& record : records) {
        appendGameplayU32(bytes, record.stableObjectId);
        appendGameplayU32(bytes, record.gameArchetypeId);
        appendGameplayU32(bytes, static_cast<u32>(record.kind));
        appendGameplayU32(bytes, std::bit_cast<u32>(record.x));
        appendGameplayU32(bytes, std::bit_cast<u32>(record.y));
        appendGameplayU32(bytes, std::bit_cast<u32>(record.width));
        appendGameplayU32(bytes, std::bit_cast<u32>(record.height));
    }
    return bytes;
}
enum class WorkspaceMode : u8 {
    World2D,
    World3D,
};
enum class BottomPanelKind : u8 {
    None,
    Animation,
    Output,
    History,
    Performance,
};

inline constexpr std::array BottomPanels{
    BottomPanelKind::Animation, BottomPanelKind::Output, BottomPanelKind::History,
    BottomPanelKind::Performance};
enum class WorkspacePanelKind : u8 {
    LeftDock,
    Inspector,
};

// Path helpers come from the one shared definition; see src/core/io/PathUtil.hpp and ADR 0040.
// These were four inline copies here, and the Windows spelling disagreed with the asset
// pipeline's, so the editor and the cooker could reach opposite verdicts on the same pair.
using Tina::Core::Detail::pathComponentEquals;
using Tina::Core::Detail::pathIsSameOrDescendant;
using Tina::Core::Detail::pathsReferToSameLocation;
using Tina::Core::Detail::pathToUtf8;

using Detail::EditorAssetImportHistoryEntry;
using Detail::EditorAssetMetadataRecord;

inline constexpr Tina::Core::u32 EditorAssetMetadataCapacity = 4096U;

[[nodiscard]] inline std::filesystem::path editorAssetMetadataPath(
    const Tina::Editor::EditorProjectWorkspace& workspace)
{
    return std::filesystem::u8path(
               workspace.projectRootUtf8().begin(), workspace.projectRootUtf8().end()) /
           ".tina" / "editor-assets.tmeta";
}

[[nodiscard]] inline Tina::Core::Result<std::vector<EditorAssetMetadataRecord>>
loadEditorAssetMetadata(const Tina::Editor::EditorProjectWorkspace& workspace) noexcept
{
    try {
        const auto path = editorAssetMetadataPath(workspace);
        auto bytes = Tina::Core::readFile(
            pathToUtf8(path), {.maxBytes = 2U * 1024U * 1024U,
                               .memoryResource = std::pmr::new_delete_resource()});
        if (!bytes) {
            return std::vector<EditorAssetMetadataRecord>{};
        }
        // The readFile owner stays alive for every borrowed metadata view.
        const std::string_view text(reinterpret_cast<const char*>(bytes->data()), bytes->size());
        if (!Tina::Core::isStrictUtf8WithoutNul(text)) {
            return std::vector<EditorAssetMetadataRecord>{};
        }
        std::vector<EditorAssetMetadataRecord> records;
        records.reserve(EditorAssetMetadataCapacity);
        Tina::Core::usize cursor = 0U;
        while (cursor < text.size() && records.size() < EditorAssetMetadataCapacity) {
            const Tina::Core::usize lineEnd = text.find('\n', cursor);
            const Tina::Core::usize end = lineEnd == std::string::npos ? text.size() : lineEnd;
            const std::string_view line{text.data() + cursor, end - cursor};
            cursor = lineEnd == std::string::npos ? text.size() : lineEnd + 1U;
            if (line.empty() || line == "version=1") {
                continue;
            }
            const Tina::Core::usize first = line.find('\t');
            const Tina::Core::usize second = first == std::string_view::npos
                                            ? std::string_view::npos
                                            : line.find('\t', first + 1U);
            if (first == std::string_view::npos || second == std::string_view::npos ||
                second <= first + 1U) {
                continue;
            }
            const auto id = Tina::Core::AssetId::parseCanonical(line.substr(0U, first));
            const std::string_view display = line.substr(first + 1U, second - first - 1U);
            const std::string_view folder = line.substr(second + 1U);
            if (!id || display.empty() || !Tina::Core::isStrictUtf8WithoutNul(display) ||
                !Tina::Core::isStrictUtf8WithoutNul(folder)) {
                continue;
            }
            records.push_back({
                .assetId = *id,
                .displayName = std::string(display),
                .folderPathUtf8 = std::string(folder),
            });
        }
        return records;
    } catch (const std::bad_alloc&) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::OutOfMemory,
            "Editor asset metadata allocation failed");
    } catch (...) {
        return std::vector<EditorAssetMetadataRecord>{};
    }
}

[[nodiscard]] inline Tina::Core::Status saveEditorAssetMetadata(
    const Tina::Editor::EditorProjectWorkspace& workspace,
    std::span<const Tina::Editor::ProjectAssetDescriptor> assets) noexcept
{
    try {
        std::string text = "version=1\n";
        for (const auto& asset : assets) {
            if (asset.displayName.empty() ||
                !Tina::Core::isStrictUtf8WithoutNul(asset.displayName) ||
                asset.displayName.find_first_of("\t\r\n") != std::string::npos ||
                asset.folderPathUtf8.find_first_of("\t\r\n") != std::string::npos) {
                continue;
            }
            const auto id = asset.assetId.canonicalText();
            text.append(id.data(), id.size());
            text.push_back('\t');
            text += asset.displayName;
            text.push_back('\t');
            text += asset.folderPathUtf8;
            text.push_back('\n');
        }
        return Tina::Core::writeFile(
            pathToUtf8(editorAssetMetadataPath(workspace)),
            std::as_bytes(std::span{text.data(), text.size()}));
    } catch (const std::bad_alloc&) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::OutOfMemory,
            "Editor asset metadata serialization allocation failed");
    } catch (...) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::Io,
            "Editor asset metadata serialization failed");
    }
}

struct EditorSettings final {
    static constexpr u32 SchemaVersion = 2;
    static constexpr u32 MinAutosaveMinutes = 1;
    static constexpr u32 MaxAutosaveMinutes = 60;
    float leftDockFraction = LeftDockInitialFraction;
    float inspectorFraction = MainCenterInitialFraction;
    float bottomPanelFraction = ViewportInitialFraction;
    bool leftDockVisible = true;
    bool inspectorVisible = true;
    BottomPanelKind bottomPanel = BottomPanelKind::None;
    bool layoutDebuggerVisible = false;
    Tina::Editor::EditorTransformGizmoSnap snap{};
    bool autosaveEnabled = true;
    u32 autosaveMinutes = 5;
    std::array<std::string, RecentProjectCapacity> recentProjects{};
    u32 recentProjectCount = 0;
};

struct EditorSnapPreference final {
    std::string_view key;
    std::string_view label;
    std::string_view invalidMessage;
    float Tina::Editor::EditorTransformGizmoSnap::*step;
    float maximum = std::numeric_limits<float>::max();

    [[nodiscard]] std::optional<float> parse(std::string_view text) const noexcept
    {
        const auto value = Tina::Core::parseStrictFloat(text);
        if (!value || *value <= 0.0F || *value > maximum) {
            return std::nullopt;
        }
        return value;
    }
};

inline constexpr std::array EditorSnapPreferences{
    EditorSnapPreference{"snapTranslation", "Move step (world units)",
        "Enter a positive move step in world units.", &Tina::Editor::EditorTransformGizmoSnap::translationStep},
    EditorSnapPreference{"snapRotationDegrees", "Rotate step (degrees)",
        "Enter a rotation step greater than 0 and at most 360 degrees.",
        &Tina::Editor::EditorTransformGizmoSnap::rotationStepDegrees, 360.0F},
    EditorSnapPreference{"snapScale", "Scale step (factor increment)",
        "Enter a positive scale increment.", &Tina::Editor::EditorTransformGizmoSnap::scaleStep},
};

[[nodiscard]] inline bool parseEditorAutosaveMinutes(std::string_view text, u32& minutes) noexcept
{
    return Tina::Core::parseUnsigned(text, minutes) &&
        minutes >= EditorSettings::MinAutosaveMinutes && minutes <= EditorSettings::MaxAutosaveMinutes;
}

[[nodiscard]] inline std::filesystem::path editorSettingsPath()
{
    const char* appData = std::getenv("APPDATA");
    if (appData != nullptr && *appData != '\0') {
        return std::filesystem::u8path(appData) / "TinaEditor" / "settings";
    }
    const char* xdg = std::getenv("XDG_CONFIG_HOME");
    if (xdg != nullptr && *xdg != '\0') {
        return std::filesystem::u8path(xdg) / "TinaEditor" / "settings";
    }
    const char* home = std::getenv("HOME");
    if (home != nullptr && *home != '\0') {
        return std::filesystem::u8path(home) / ".config" / "TinaEditor" / "settings";
    }
    return std::filesystem::path{};
}

[[nodiscard]] inline EditorSettings loadEditorSettings() noexcept
{
    EditorSettings settings{};
    try {
        const auto path = editorSettingsPath();
        if (path.empty()) {
            return settings;
        }
        auto bytes = Tina::Core::readFile(pathToUtf8(path), {
            .maxBytes = 128U * 1024U, .memoryResource = std::pmr::new_delete_resource()});
        if (!bytes) {
            return settings;
        }
        // Keep the bytes owner alive while the lookup returns borrowed values.
        const std::string_view text(reinterpret_cast<const char*>(bytes->data()), bytes->size());
        if (!Tina::Core::isStrictUtf8WithoutNul(text)) {
            return settings;
        }
        const auto value = [text](std::string_view key) noexcept -> std::string_view {
            return findEditorSettingValue(text, key);
        };
        u32 version = 0;
        if (!Tina::Core::parseUnsigned(value("version"), version) ||
            version != EditorSettings::SchemaVersion) return settings;
        const auto parseFloat = [&value](std::string_view key, float fallback) {
            return Tina::Core::parseStrictFloat(value(key)).value_or(fallback);
        };
        settings.leftDockFraction = std::clamp(parseFloat("leftDock", settings.leftDockFraction), 0.1F, 0.8F);
        settings.inspectorFraction = std::clamp(parseFloat("inspector", settings.inspectorFraction), 0.2F, 0.95F);
        settings.bottomPanelFraction = std::clamp(parseFloat("bottom", settings.bottomPanelFraction), 0.2F, 0.95F);
        settings.leftDockVisible = value("leftVisible") != "0";
        settings.inspectorVisible = value("inspectorVisible") != "0";
        settings.snap.enabled = value("snap") == "1";
        for (const auto& field : EditorSnapPreferences) {
            if (const auto step = field.parse(value(field.key))) {
                settings.snap.*(field.step) = *step;
            }
        }
        const auto panel = value("bottomPanel");
        settings.bottomPanel = panel == "animation"
            ? BottomPanelKind::Animation
            : panel == "output"
                ? BottomPanelKind::Output
                : panel == "history" ? BottomPanelKind::History
                : panel == "performance" ? BottomPanelKind::Performance
                                     : BottomPanelKind::None;
        settings.layoutDebuggerVisible = value("layoutDebugger") == "1";
        settings.autosaveEnabled = value("autosave") != "0";
        u32 autosaveMinutes = settings.autosaveMinutes;
        if (parseEditorAutosaveMinutes(value("autosaveMinutes"), autosaveMinutes)) {
            settings.autosaveMinutes = autosaveMinutes;
        }
        for (u32 index = 0; index < RecentProjectCapacity; ++index) {
            const std::string key = "recent" + std::to_string(index);
            const auto recent = value(key);
            if (!recent.empty() && Tina::Core::isStrictUtf8WithoutNul(recent)) {
                settings.recentProjects[settings.recentProjectCount++] = std::string(recent);
            }
        }
    } catch (...) {
        return EditorSettings{};
    }
    return settings;
}

[[nodiscard]] inline Tina::Core::Status saveEditorSettings(const EditorSettings& settings) noexcept
{
    try {
        const auto path = editorSettingsPath();
        if (path.empty()) {
            return Tina::Core::failure(Tina::Core::CoreErrorCode::Io,
                                       "Editor settings directory is unavailable");
        }
        std::string text = "version=" + std::to_string(EditorSettings::SchemaVersion) +
            "\nleftDock=" + std::to_string(settings.leftDockFraction) +
            "\ninspector=" + std::to_string(settings.inspectorFraction) +
            "\nbottom=" + std::to_string(settings.bottomPanelFraction) +
            "\nleftVisible=" + std::to_string(settings.leftDockVisible ? 1 : 0) +
            "\ninspectorVisible=" + std::to_string(settings.inspectorVisible ? 1 : 0) +
            "\nlayoutDebugger=" + std::to_string(settings.layoutDebuggerVisible ? 1 : 0) +
            "\nsnap=" + std::to_string(settings.snap.enabled ? 1 : 0) +
            "\nautosave=" + std::to_string(settings.autosaveEnabled ? 1 : 0) +
            "\nautosaveMinutes=" + std::to_string(settings.autosaveMinutes) +
            "\nbottomPanel=" +
            std::string(settings.bottomPanel == BottomPanelKind::Animation
                            ? "animation"
                            : settings.bottomPanel == BottomPanelKind::Output
                                  ? "output"
                                  : settings.bottomPanel == BottomPanelKind::History
                                        ? "history"
                                        : settings.bottomPanel == BottomPanelKind::Performance
                                              ? "performance" : "none") +
            "\n";
        for (const auto& field : EditorSnapPreferences) {
            text += std::format("{}={}\n", field.key, settings.snap.*(field.step));
        }
        for (u32 index = 0; index < settings.recentProjectCount && index < RecentProjectCapacity; ++index) {
            text += "recent" + std::to_string(index) + "=" + settings.recentProjects[index] + "\n";
        }
        return Tina::Core::writeFile(pathToUtf8(path), std::as_bytes(std::span{text.data(), text.size()}));
    } catch (const std::bad_alloc&) {
        return Tina::Core::failure(Tina::Core::CoreErrorCode::OutOfMemory, "Editor settings serialization allocation failed");
    } catch (...) {
        return Tina::Core::failure(Tina::Core::CoreErrorCode::Io, "Editor settings serialization failed");
    }
}
[[nodiscard]] inline bool isWorkspaceContextDocumentTab(
    const Tina::Editor::EditorDocumentTabDesc& tab) noexcept
{
    if (!tab.pinned) {
        return false;
    }
    switch (tab.key.kind) {
    case Tina::Editor::EditorDocumentKind::World2D:
    case Tina::Editor::EditorDocumentKind::World3D:
    case Tina::Editor::EditorDocumentKind::TileMap2D:
    case Tina::Editor::EditorDocumentKind::SpriteAnimation2D:
        return true;
    case Tina::Editor::EditorDocumentKind::AssetInspector:
    case Tina::Editor::EditorDocumentKind::Fx2D:
    default:
        return false;
    }
}
enum class RgbaCaptureStage : u8 {
    Workspace,
    ColorPicker,
    DeleteDialog,
};
[[nodiscard]] constexpr std::string_view rgbaCaptureStageName(
    RgbaCaptureStage stage) noexcept
{
    switch (stage) {
    case RgbaCaptureStage::Workspace:
        return "workspace";
    case RgbaCaptureStage::ColorPicker:
        return "color-picker";
    case RgbaCaptureStage::DeleteDialog:
        return "delete-dialog";
    }
    return "workspace";
}
enum class ViewportToolMode : u8 {
    Select,
    Translate,
    Rotate,
    Scale,
    TilePaint,
    TileErase,
};
[[nodiscard]] constexpr std::string_view viewportViewPresetName(
    Tina::Editor::EditorViewport3DViewPreset preset) noexcept
{
    using Preset = Tina::Editor::EditorViewport3DViewPreset;
    switch (preset) {
    case Preset::Perspective:
        return "Perspective";
    case Preset::Top:
        return "Top";
    case Preset::Bottom:
        return "Bottom";
    case Preset::Front:
        return "Front";
    case Preset::Back:
        return "Back";
    case Preset::Left:
        return "Left";
    case Preset::Right:
        return "Right";
    }
    return "Custom";
}
[[nodiscard]] constexpr Tina::Editor::EditorViewport3DViewPreset
nextViewportViewPreset(
    std::optional<Tina::Editor::EditorViewport3DViewPreset> current) noexcept
{
    using Preset = Tina::Editor::EditorViewport3DViewPreset;
    if (!current.has_value()) {
        return Preset::Perspective;
    }
    switch (*current) {
    case Preset::Perspective:
        return Preset::Top;
    case Preset::Top:
        return Preset::Front;
    case Preset::Front:
        return Preset::Right;
    case Preset::Right:
        return Preset::Back;
    case Preset::Back:
        return Preset::Left;
    case Preset::Left:
        return Preset::Bottom;
    case Preset::Bottom:
        return Preset::Perspective;
    }
    return Preset::Perspective;
}
struct ViewportTransformTransaction final {
    struct Target final {
        u32 stableEntityId = 0;
        Tina::Scene::EntityId entity{};
        Tina::Scene::LocalTransform baselineLocal{};
        Tina::Scene::WorldTransform baselineWorld{};
        Tina::Scene::LocalTransform previewLocal{};
    };

    WorkspaceMode workspace = WorkspaceMode::World2D;
    Tina::Platform::PointerId pointer = Tina::Platform::PrimaryPointerId;
    u32 stableEntityId = 0;
    u64 baselineRevision = 0;
    u64 selectionRevision = 0;
    Tina::Math::Vec3 pivot{};
    Tina::Scene::LocalTransform baselineTransform{};
    Tina::Scene::LocalTransform previewTransform{};
    std::array<Target, ViewportTransformTargetCapacity> targets{};
    Tina::Core::usize targetCount = 0;
    Tina::Core::usize selectionCount = 0;
    Tina::Editor::EditorTransformGizmoDelta delta{};
    u64 processedGizmoRevision = 0;
    bool captured = false;
    bool baselineReady = false;
    bool previewPublished = false;
    bool commitRequested = false;
    bool cancelRequested = false;
};
struct ViewportNavigationDrag final {
    Tina::Platform::PointerId pointer = Tina::Platform::PrimaryPointerId;
    Tina::Platform::PointerButton button = Tina::Platform::PointerButton::Middle;
    bool captured = false;
};
struct ViewportMarqueeTransaction final {
    Tina::Platform::PointerId pointer = Tina::Platform::PrimaryPointerId;
    UI::UILogicalPoint start{};
    UI::UILogicalPoint current{};
    Tina::Editor::EditorMarqueeSelectionMode mode =
        Tina::Editor::EditorMarqueeSelectionMode::Replace;
    bool captured = false;
    bool commitRequested = false;
    bool cancelRequested = false;
};
// All bounds come from validated map cells. The far edges are exclusive.
struct TileRegion final {
    u32 x = 0;
    u32 y = 0;
    u32 width = 0;
    u32 height = 0;

    [[nodiscard]] bool contains(u32 column, u32 row) const noexcept {
        return column >= x && column < x + width && row >= y && row < y + height;
    }
    [[nodiscard]] bool fits(u32 columns, u32 rows) const noexcept {
        return width && height && x + width <= columns && y + height <= rows &&
               width * height <= TileBrushStrokeCellCapacity;
    }
};

enum class TileRegionAction : u8 { Copy, Paste, Clear, Cancel };
enum class TileGesture : u8 { Brush, Select, Move, Paste, Object };

struct TileObjectShape final {
    AssetFormat::TileMapObjectKind kind{};
    float x{}, y{}, width{}, height{};
    bool operator==(const TileObjectShape&) const = default;
};

struct TileObjectProjection final {
    // Three projected points describe the affine camera, including isometric views.
    std::array<UI::UILogicalPoint, 3> basis{};
    std::optional<TileObjectShape> preview{};
    AssetFormat::TileMapObjectId selected{}, replaced{};
    bool operator==(const TileObjectProjection&) const = default;
};

struct TileObjectDrag final {
    AssetFormat::TileMapObjectId id{};
    UI::UILogicalPoint start{}, current{};
    bool resize = false;
    bool fine = false;
};

struct TileRegionState final {
    u64 revision = 0;
    std::optional<TileRegion> selection{};
    std::optional<TileRegionAction> pending{};
    bool placing = false;
    // Owned row-major data, including empty cells. Never borrow a revision
    // across an edit or send local tile ids to the system clipboard.
    std::vector<Core::u16> clipboard{};
    u32 clipboardWidth = 0;
    u32 clipboardHeight = 0;

    void cancelSelection() noexcept {
        selection.reset();
        pending.reset();
        placing = false;
    }
};

// One pointer gesture publishes at most one revision. Keep the freehand path
// while Shift previews a rectangle so switching back never bakes in a fill.
struct ViewportTileBrushStroke final {
    TileGesture gesture = TileGesture::Brush;
    Tina::Platform::PointerId pointer = Tina::Platform::PrimaryPointerId;
    Tina::AssetFormat::TileMapLayerId layerId = 0;
    Tina::Core::u64 revision = 0;
    // The tile written by this stroke. Captured at pointer-down so changing the
    // palette selection mid-drag cannot split one gesture across two tile ids.
    Tina::Core::u16 localTileId = Tina::AssetFormat::TileMapWire::EmptyTileId;
    bool rectangle = false;
    Tina::Core::u32 anchorX = 0;
    Tina::Core::u32 anchorY = 0;
    Tina::Core::u32 currentX = 0;
    Tina::Core::u32 currentY = 0;
    Tina::Core::usize cellCount = 0;
    bool continuous = true;
    bool freehandOverflow = false;
    bool captured = false;
    bool commitRequested = false;
    bool cancelRequested = false;
    TileObjectDrag object{};

    [[nodiscard]] bool exceedsCapacity() const noexcept {
        if (!rectangle) return freehandOverflow;
        const auto [left, right] = (std::minmax)(anchorX, currentX);
        const auto [bottom, top] = (std::minmax)(anchorY, currentY);
        return (right - left + 1U) * (top - bottom + 1U) > TileBrushStrokeCellCapacity;
    }
};
struct ViewportProjectedPoint final {
    UI::UILogicalPoint screen{};
    float cameraDepth = 0.0F;
    bool projectable = false;
};
struct ViewportOrientationCompassVisualState final {
    WorkspaceMode workspace = WorkspaceMode::World2D;
    float viewportWidth = 0.0F;
    float viewportHeight = 0.0F;
    float cameraYawRadians = 0.0F;
    float cameraPitchRadians = 0.0F;

    friend bool operator==(const ViewportOrientationCompassVisualState&,
                           const ViewportOrientationCompassVisualState&) = default;
};
inline constexpr UI::UITreeViewItemKey HierarchyDocumentRootKey =
    (std::numeric_limits<UI::UITreeViewItemKey>::max)();
// TreeView reserves 8 logical pixels before the disclosure in every row.
[[nodiscard]] inline float hierarchyDisclosureInset(const UI::UITreeViewStyle& style, u32 level) noexcept
{
    return 8.0F + static_cast<float>(level) * style.indentation;
}
struct EditorLaunchOptions final {
    u64 targetFrameCount = DefaultFrameCount;
    u32 frameDelayMilliseconds = DefaultFrameDelayMilliseconds;
    std::string world2DDocumentPathUtf8{};
    std::string world3DDocumentPathUtf8{};
    std::string catalogRootUtf8{};
    std::string rgbaOutputUtf8{};
    std::string reportOutputUtf8{};
    Tina::EditorApp::Detail::EditorSourceImportLaunchOptions sourceImport{};
    WorkspaceMode initialWorkspace = WorkspaceMode::World2D;
    RgbaCaptureStage rgbaStage = RgbaCaptureStage::Workspace;
    bool autoDemo = false;
    bool profileUi = false;
    // Deterministic profile-only workload: repeatedly moves the Layout
    // Debugger overlay so layout/paint/display-list costs can be compared
    // without relying on an external pointer automation harness.
    bool profileUiLayoutDrag = false;
};

struct LifecycleCounters;
[[nodiscard]] Tina::Core::Status validateEditorProjectProtectedPaths(
    const EditorLaunchOptions& options, std::string_view projectRootUtf8, LifecycleCounters& counters);
struct EditorSourceImportPathConflicts final {
    bool diagnosticOutput = false;
    bool settings = false;
};
[[nodiscard]] Core::Status validateEditorSourceImportPaths(
    std::string_view rgbaOutputUtf8, std::string_view reportOutputUtf8,
    std::span<const Detail::EditorSourceImportUnit> intendedUnits,
    std::span<const std::string> selectedPathsUtf8, EditorSourceImportPathConflicts& conflicts,
    std::stop_token stop);
[[nodiscard]] Tina::Core::Status validateEditorDiagnosticInputPath(
    const EditorLaunchOptions& options, std::string_view inputPathUtf8,
    std::string_view inputLabel);
[[nodiscard]] Tina::Core::Status validateEditorSettingsPathSeparation(
    std::string_view pathUtf8, std::string_view pathLabel);
[[nodiscard]] Tina::Core::Status validateEditorProjectWritePath(
    std::string_view pathUtf8, std::string_view pathLabel,
    std::string_view projectRootUtf8, std::string_view catalogRootUtf8);

enum class OutputFilter : u8 {
    All,
    Info,
    Warning,
    Error,
};

enum class EditorOutputTargetKind : u8 {
    None,
    Asset,
    Document,
    SceneNode,
};

struct EditorOutputHistoryEntry final {
    u64 sequence = 0U;
    OutputFilter filter = OutputFilter::Info;
    std::string context{};
    std::string message{};
    // Empty when the original message can be bound directly to the grid.
    std::string rowPreview{};
    EditorOutputTargetKind targetKind = EditorOutputTargetKind::None;
    Tina::Core::AssetId targetAssetId{};
    Tina::Editor::EditorDocumentKey targetDocumentKey{};
    u32 targetStableId = 0U;
};

[[nodiscard]] constexpr Tina::AssetFormat::TargetPlatform editorTargetPlatform() noexcept;
[[nodiscard]] inline Tina::Core::Status validatePhysicalProjectDirectory(
    const std::filesystem::path& path, std::string_view label)
{
    std::error_code statusError;
    const auto status = std::filesystem::symlink_status(path, statusError);
    if (statusError) {
        Tina::Core::Error error{Tina::Core::CoreErrorCode::Io,
                                "Editor could not inspect a project directory"};
        error.setNativeCode(statusError.value());
        error.addContext(label, pathToUtf8(path));
        return Tina::Core::failure(std::move(error));
    }
    if (std::filesystem::is_symlink(status) || !std::filesystem::is_directory(status)) {
        Tina::Core::Error error{Tina::Core::CoreErrorCode::InvalidArgument,
                                "Editor project layout requires physical directories"};
        error.addContext(label, pathToUtf8(path));
        return Tina::Core::failure(std::move(error));
    }
#if defined(_WIN32)
    const DWORD attributes = ::GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) {
        const DWORD nativeCode = ::GetLastError();
        Tina::Core::Error error{Tina::Core::CoreErrorCode::Io,
                                "Editor could not inspect Win32 project directory attributes"};
        error.setNativeCode(static_cast<Tina::Core::i64>(nativeCode));
        error.addContext(label, pathToUtf8(path));
        return Tina::Core::failure(std::move(error));
    }
    if ((attributes & FILE_ATTRIBUTE_DIRECTORY) == 0U ||
        (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0U) {
        Tina::Core::Error error{Tina::Core::CoreErrorCode::InvalidArgument,
                                "Editor project directories must not be junctions or reparse points"};
        error.addContext(label, pathToUtf8(path));
        return Tina::Core::failure(std::move(error));
    }
#endif
    return Tina::Core::success();
}
[[nodiscard]] inline Tina::Core::Result<Tina::Editor::EditorProjectWorkspace>
openExistingEditorProjectWorkspace(std::string_view projectRootUtf8)
{
    if (projectRootUtf8.empty() || !Tina::Core::isStrictUtf8WithoutNul(projectRootUtf8)) {
        return Tina::Core::failure(Tina::Core::CoreErrorCode::InvalidArgument,
                                   "Editor project root must be strict UTF-8 without NUL");
    }

    try {
        const std::filesystem::path projectRoot =
            std::filesystem::u8path(projectRootUtf8.begin(), projectRootUtf8.end());
        const std::filesystem::path sourceRoot = projectRoot / "Source";
        const std::filesystem::path catalogRoot = projectRoot / "Catalog";
        for (const auto& directory : std::array{
                 std::pair{std::cref(projectRoot), std::string_view{"projectRoot"}},
                 std::pair{std::cref(sourceRoot), std::string_view{"sourceRoot"}},
                 std::pair{std::cref(catalogRoot), std::string_view{"cookedCatalogRoot"}},
             }) {
            // Opening a folder with just Source is read-only until all project
            // output paths and the pending document switch have been checked.
            if (directory.first.get() == catalogRoot &&
                std::filesystem::symlink_status(catalogRoot).type() == std::filesystem::file_type::not_found) continue;
            if (auto status = validatePhysicalProjectDirectory(directory.first.get(),
                                                               directory.second);
                !status) {
                return Tina::Core::failure(std::move(status.error()));
            }
        }

        std::error_code canonicalError;
        const auto physicalProject = std::filesystem::weakly_canonical(projectRoot,
                                                                        canonicalError);
        if (canonicalError) {
            return Tina::Core::failure(Tina::Core::CoreErrorCode::Io,
                                       "Editor could not resolve the physical project root");
        }
        const auto physicalSource = std::filesystem::weakly_canonical(sourceRoot,
                                                                       canonicalError);
        if (canonicalError) {
            return Tina::Core::failure(Tina::Core::CoreErrorCode::Io,
                                       "Editor could not resolve the physical Source root");
        }
        const auto physicalCatalog = std::filesystem::weakly_canonical(catalogRoot,
                                                                        canonicalError);
        if (canonicalError) {
            return Tina::Core::failure(Tina::Core::CoreErrorCode::Io,
                                       "Editor could not resolve the physical Catalog root");
        }
        if (physicalSource == physicalProject || physicalCatalog == physicalProject ||
            !pathIsSameOrDescendant(physicalSource, physicalProject) ||
            !pathIsSameOrDescendant(physicalCatalog, physicalProject) ||
            pathIsSameOrDescendant(physicalSource, physicalCatalog) ||
            pathIsSameOrDescendant(physicalCatalog, physicalSource)) {
            return Tina::Core::failure(
                Tina::Core::CoreErrorCode::PermissionDenied,
                "Editor Source and Catalog directories escaped their project root");
        }

        const std::string canonicalProject = pathToUtf8(projectRoot.lexically_normal());
        const std::string canonicalSource = pathToUtf8(sourceRoot.lexically_normal());
        const std::string canonicalCatalog = pathToUtf8(catalogRoot.lexically_normal());
        return Tina::Editor::EditorProjectWorkspace::Create({
            .projectRootUtf8 = canonicalProject,
            .sourceRootUtf8 = canonicalSource,
            .cookedCatalogRootUtf8 = canonicalCatalog,
            .targetPlatform = editorTargetPlatform(),
        });
    } catch (const std::bad_alloc&) {
        return Tina::Core::failure(Tina::Core::CoreErrorCode::OutOfMemory,
                                   "Editor project open allocation failed");
    } catch (const std::filesystem::filesystem_error& exception) {
        Tina::Core::Error error{Tina::Core::CoreErrorCode::Io,
                                "Editor project open filesystem validation failed"};
        error.setNativeCode(exception.code().value());
        return Tina::Core::failure(std::move(error));
    }
}
[[nodiscard]] constexpr Tina::AssetFormat::TargetPlatform editorTargetPlatform() noexcept
{
#if defined(_WIN32)
    return Tina::AssetFormat::TargetPlatform::WindowsX64;
#else
    return Tina::AssetFormat::TargetPlatform::LinuxX64;
#endif
}
struct EditorSourceImportCachePaths final {
    std::filesystem::path root{};
    std::filesystem::path stages{};
    std::filesystem::path baselineState{};
    std::filesystem::path activeCatalogPointer{};
};
struct EditorSourceImportStagePaths final {
    std::string catalogRootUtf8{};
    std::string statePathUtf8{};
};
struct EditorAuthoringCachePaths final {
    std::filesystem::path root{};
    std::filesystem::path stages{};
};
struct ResolvedEditorProjectCatalog final {
    std::string catalogRootUtf8{};
    std::string sourceImportCatalogRootUtf8{};
    std::string sourceImportStatePathUtf8{};
    std::string authoringCatalogRootUtf8{};
    std::vector<Tina::EditorApp::Detail::EditorSourceImportUnit> sourceImportUnits{};
    std::vector<Tina::Asset::SourceImportPipelineUnitOutput> sourceImportUnitOutputs{};
    std::vector<EditorAssetMetadataRecord> assetMetadata{};
    bool importRecovered = false;
    Tina::Asset::CatalogSnapshot snapshot{};
};
inline constexpr char PendingProjectSaveFile[] = "pending-save";
[[nodiscard]] inline EditorSourceImportCachePaths sourceImportCachePaths(
    const Tina::Editor::EditorProjectWorkspace& workspace)
{
    const auto projectRoot = std::filesystem::u8path(
        workspace.projectRootUtf8().begin(), workspace.projectRootUtf8().end());
    const auto root = (projectRoot / ".tina" / "cache" / "source-import").lexically_normal();
    return {
        .root = root,
        .stages = root / "stages",
        .baselineState = root / "baseline-state.tmeta",
        .activeCatalogPointer = root / "active-catalog.path",
    };
}
[[nodiscard]] inline EditorAuthoringCachePaths authoringCachePaths(
    const Tina::Editor::EditorProjectWorkspace& workspace)
{
    const auto projectRoot = std::filesystem::u8path(
        workspace.projectRootUtf8().begin(), workspace.projectRootUtf8().end());
    const auto root = (projectRoot / ".tina" / "cache" / "authoring").lexically_normal();
    return {
        .root = root,
        .stages = root / "stages",
    };
}
// The source-import marker selects both the source snapshot and its optional
// authoring overlay. A new import must never see the previous stage's overlay.
[[nodiscard]] inline std::filesystem::path authoringCatalogPointer(
    const Tina::Editor::EditorProjectWorkspace& workspace, std::string_view sourceCatalogRootUtf8)
{
    if (sourceCatalogRootUtf8 == workspace.cookedCatalogRootUtf8()) {
        return authoringCachePaths(workspace).root / "active-catalog.path";
    }
    return Tina::Core::Detail::pathFromUtf8Bytes(sourceCatalogRootUtf8).parent_path() /
           "authoring-catalog.path";
}
[[nodiscard]] inline Tina::Core::Status ensurePhysicalDirectory(
    const std::filesystem::path& directory, const std::filesystem::path& physicalProjectRoot,
    std::string_view label)
{
    std::error_code createError;
    (void)std::filesystem::create_directory(directory, createError);
    if (createError) {
        Tina::Core::Error error{Tina::Core::CoreErrorCode::Io,
                                "Editor could not create the source-import tool cache"};
        error.setNativeCode(createError.value());
        error.addContext(label, pathToUtf8(directory));
        return Tina::Core::failure(std::move(error));
    }
    if (auto status = validatePhysicalProjectDirectory(directory, label); !status) {
        return status;
    }
    std::error_code canonicalError;
    const auto physicalDirectory = std::filesystem::weakly_canonical(directory, canonicalError);
    if (canonicalError || !pathIsSameOrDescendant(physicalDirectory, physicalProjectRoot)) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::PermissionDenied,
            "Editor source-import tool cache escaped the project root");
    }
    return Tina::Core::success();
}
[[nodiscard]] inline Tina::Core::Result<EditorSourceImportCachePaths>
ensureSourceImportCache(const Tina::Editor::EditorProjectWorkspace& workspace)
{
    try {
        const auto paths = sourceImportCachePaths(workspace);
        const auto projectRoot = std::filesystem::u8path(
            workspace.projectRootUtf8().begin(), workspace.projectRootUtf8().end());
        std::error_code canonicalError;
        const auto physicalProjectRoot =
            std::filesystem::weakly_canonical(projectRoot, canonicalError);
        if (canonicalError) {
            return Tina::Core::failure(
                Tina::Core::CoreErrorCode::Io,
                "Editor could not resolve the source-import project root");
        }
        const std::array directories{
            projectRoot / ".tina",
            projectRoot / ".tina" / "cache",
            paths.root,
            paths.stages,
        };
        constexpr std::array<std::string_view, directories.size()> labels{
            "toolRoot", "cacheRoot", "sourceImportRoot", "sourceImportStages",
        };
        for (u32 index = 0; index < directories.size(); ++index) {
            if (auto status = ensurePhysicalDirectory(
                    directories[index], physicalProjectRoot, labels[index]);
                !status) {
                return Tina::Core::failure(std::move(status.error()));
            }
        }
        return paths;
    } catch (const std::bad_alloc&) {
        return Tina::Core::failure(Tina::Core::CoreErrorCode::OutOfMemory,
                                   "Editor source-import cache path allocation failed");
    } catch (const std::filesystem::filesystem_error& exception) {
        Tina::Core::Error error{Tina::Core::CoreErrorCode::Io,
                                "Editor source-import cache filesystem operation failed"};
        error.setNativeCode(exception.code().value());
        return Tina::Core::failure(std::move(error));
    }
}
[[nodiscard]] inline Tina::Core::Result<EditorSourceImportStagePaths>
createSourceImportStagePaths(const Tina::Editor::EditorProjectWorkspace& workspace)
{
    auto cache = ensureSourceImportCache(workspace);
    if (!cache) {
        return Tina::Core::failure(std::move(cache.error()));
    }
    const auto seed = std::chrono::steady_clock::now().time_since_epoch().count();
    constexpr u32 MaximumAttempts = 256;
    for (u32 attempt = 0; attempt < MaximumAttempts; ++attempt) {
        try {
            const auto parent = cache->stages /
                                ("stage_" + std::to_string(seed) + "_" +
                                 std::to_string(attempt));
            std::error_code createError;
            if (!std::filesystem::create_directory(parent, createError)) {
                if (!createError) {
                    continue;
                }
                Tina::Core::Error error{Tina::Core::CoreErrorCode::Io,
                                        "Editor could not reserve a source-import stage path"};
                error.setNativeCode(createError.value());
                error.addContext("stageRoot", pathToUtf8(parent));
                return Tina::Core::failure(std::move(error));
            }

            auto rollback = Tina::Core::makeScopeExit([&parent]() noexcept {
                std::error_code cleanupError;
                (void)std::filesystem::remove(parent, cleanupError);
            });
            if (auto status = validatePhysicalProjectDirectory(parent, "sourceImportStage");
                !status) {
                return Tina::Core::failure(std::move(status.error()));
            }
            std::error_code canonicalError;
            const auto physicalStages =
                std::filesystem::weakly_canonical(cache->stages, canonicalError);
            if (canonicalError) {
                return Tina::Core::failure(
                    Tina::Core::CoreErrorCode::Io,
                    "Editor could not resolve the source-import stages root");
            }
            const auto physicalParent =
                std::filesystem::weakly_canonical(parent, canonicalError);
            if (canonicalError || physicalParent.parent_path() != physicalStages) {
                return Tina::Core::failure(
                    Tina::Core::CoreErrorCode::PermissionDenied,
                    "Editor source-import stage escaped the stages root");
            }

            EditorSourceImportStagePaths result{
                .catalogRootUtf8 = pathToUtf8(parent / "catalog"),
                .statePathUtf8 = pathToUtf8(parent / "import-state.tmeta"),
            };
            rollback.release();
            return result;
        } catch (const std::bad_alloc&) {
            return Tina::Core::failure(
                Tina::Core::CoreErrorCode::OutOfMemory,
                "Editor source-import stage path allocation failed");
        }
    }
    return Tina::Core::failure(Tina::Core::CoreErrorCode::AlreadyExists,
                               "Editor exhausted source-import stage path attempts");
}
[[nodiscard]] inline Tina::Core::Result<std::filesystem::path>
createAuthoringStageRoot(const Tina::Editor::EditorProjectWorkspace& workspace)
{
    try {
        const auto paths = authoringCachePaths(workspace);
        const auto projectRoot = std::filesystem::u8path(
            workspace.projectRootUtf8().begin(), workspace.projectRootUtf8().end());
        std::error_code canonicalError;
        const auto physicalProject = std::filesystem::weakly_canonical(projectRoot, canonicalError);
        if (canonicalError) {
            return Tina::Core::failure(Tina::Core::CoreErrorCode::Io,
                                       "Editor could not resolve the authoring project root");
        }
        const std::array directories{
            projectRoot / ".tina", projectRoot / ".tina" / "cache", paths.root, paths.stages,
        };
        constexpr std::array<std::string_view, directories.size()> labels{
            "toolRoot", "cacheRoot", "authoringRoot", "authoringStages",
        };
        for (u32 index = 0; index < directories.size(); ++index) {
            if (auto status = ensurePhysicalDirectory(directories[index], physicalProject, labels[index]);
                !status) {
                return Tina::Core::failure(std::move(status.error()));
            }
        }

        const auto seed = std::chrono::steady_clock::now().time_since_epoch().count();
        constexpr u32 MaximumAttempts = 256;
        for (u32 attempt = 0; attempt < MaximumAttempts; ++attempt) {
            const auto candidate = paths.stages /
                                   ("stage_" + std::to_string(seed) + "_" +
                                    std::to_string(attempt));
            std::error_code createError;
            if (!std::filesystem::create_directory(candidate, createError)) {
                if (!createError) {
                    continue;
                }
                Tina::Core::Error error{Tina::Core::CoreErrorCode::Io,
                                        "Editor could not reserve an authoring stage path"};
                error.setNativeCode(createError.value());
                return Tina::Core::failure(std::move(error));
            }
            std::error_code physicalError;
            const auto physicalStages = std::filesystem::weakly_canonical(paths.stages, physicalError);
            const auto physicalCandidate = std::filesystem::weakly_canonical(candidate, physicalError);
            if (physicalError || physicalCandidate.parent_path() != physicalStages) {
                std::error_code cleanupError;
                std::filesystem::remove(candidate, cleanupError);
                return Tina::Core::failure(Tina::Core::CoreErrorCode::PermissionDenied,
                                           "Editor authoring stage escaped its project cache");
            }
            return candidate;
        }
        return Tina::Core::failure(Tina::Core::CoreErrorCode::AlreadyExists,
                                   "Editor exhausted authoring stage path attempts");
    } catch (const std::bad_alloc&) {
        return Tina::Core::failure(Tina::Core::CoreErrorCode::OutOfMemory,
                                   "Editor authoring stage path allocation failed");
    } catch (const std::filesystem::filesystem_error& exception) {
        Tina::Core::Error error{Tina::Core::CoreErrorCode::Io,
                                "Editor authoring stage filesystem operation failed"};
        error.setNativeCode(exception.code().value());
        return Tina::Core::failure(std::move(error));
    }
}
[[nodiscard]] inline Tina::Core::Result<std::vector<Tina::EditorApp::Detail::EditorSourceImportUnit>>
restoreSourceImportUnits(
    const Tina::Editor::EditorProjectWorkspace& workspace,
    const Tina::AssetFormat::SourceImportMetadataView& metadata,
    const Tina::Asset::CatalogSnapshot& catalog)
{
    std::vector<Tina::EditorApp::Detail::EditorSourceImportUnit> units;
    units.reserve(metadata.header().unitCount);
    const auto sourceRoot = std::filesystem::u8path(
        workspace.sourceRootUtf8().begin(), workspace.sourceRootUtf8().end())
                                .lexically_normal();
    for (u32 unitIndex = 0; unitIndex < metadata.header().unitCount; ++unitIndex) {
        const auto metadataUnit = metadata.unit(unitIndex);
        if (!metadataUnit) {
            return Tina::Core::failure(
                Tina::Core::CoreErrorCode::Internal,
                "Editor source-import metadata unit disappeared after validation");
        }

        Tina::EditorApp::Detail::EditorSourceImportUnitKind kind{};
        if (metadataUnit->importerKind ==
            static_cast<u32>(Tina::Asset::SourceImporterKind::CatalogRecipe)) {
            kind = Tina::EditorApp::Detail::EditorSourceImportUnitKind::CatalogRecipe;
        } else if (metadataUnit->importerKind ==
                   static_cast<u32>(Tina::Asset::SourceImporterKind::Gltf)) {
            kind = Tina::EditorApp::Detail::EditorSourceImportUnitKind::Gltf;
        } else if (metadataUnit->importerKind ==
                   static_cast<u32>(Tina::Asset::SourceImporterKind::Texture)) {
            kind = Tina::EditorApp::Detail::EditorSourceImportUnitKind::Texture;
        } else if (metadataUnit->importerKind ==
                   static_cast<u32>(Tina::Asset::SourceImporterKind::Audio)) {
            kind = Tina::EditorApp::Detail::EditorSourceImportUnitKind::Audio;
        } else {
            return Tina::Core::failure(
                Tina::Core::CoreErrorCode::InvalidArgument,
                "Editor source-import metadata contains an unsupported importer kind");
        }

        std::optional<std::string_view> primaryPath{};
        for (u32 inputIndex = 0; inputIndex < metadataUnit->inputCount; ++inputIndex) {
            const auto input = metadata.unitInputForUnit(unitIndex, inputIndex);
            if (!input) {
                return Tina::Core::failure(
                    Tina::Core::CoreErrorCode::Internal,
                    "Editor source-import metadata input disappeared after validation");
            }
            if (!Tina::AssetFormat::hasSourceImportInputFlag(
                    input->flags, Tina::AssetFormat::SourceImportInputFlags::Primary)) {
                continue;
            }
            if (primaryPath.has_value()) {
                return Tina::Core::failure(
                    Tina::Core::CoreErrorCode::InvalidArgument,
                    "Editor source-import metadata unit has multiple primary inputs");
            }
            primaryPath = metadata.sourcePath(input->sourceIndex);
        }
        if (!primaryPath.has_value()) {
            return Tina::Core::failure(
                Tina::Core::CoreErrorCode::InvalidArgument,
                "Editor source-import metadata unit has no primary input");
        }

        const auto relativePath = std::filesystem::u8path(
            primaryPath->begin(), primaryPath->end());
        if (relativePath.is_absolute()) {
            return Tina::Core::failure(
                Tina::Core::CoreErrorCode::PermissionDenied,
                "Editor source-import metadata primary path must be source-root relative");
        }
        const auto absolutePath = (sourceRoot / relativePath).lexically_normal();
        if (absolutePath == sourceRoot ||
            !pathIsSameOrDescendant(absolutePath, sourceRoot)) {
            return Tina::Core::failure(
                Tina::Core::CoreErrorCode::PermissionDenied,
                "Editor source-import metadata primary path escaped the Source root");
        }
        Tina::Core::AssetId mediaAssetId{};
        Tina::Asset::TextureImportSettings textureSettings{};
        using Storage = Tina::AssetFormat::AudioClipStorage;
        auto audioStorage = Storage::MemoryPcm;
        if (kind == Tina::EditorApp::Detail::EditorSourceImportUnitKind::Texture ||
            kind == Tina::EditorApp::Detail::EditorSourceImportUnitKind::Audio) {
            const auto expectedKind =
                kind == Tina::EditorApp::Detail::EditorSourceImportUnitKind::Texture
                    ? Tina::AssetFormat::AssetKind::Texture2D
                    : Tina::AssetFormat::AssetKind::AudioClip;
            std::optional<AssetFormat::SourceImportOutput> output;
            Core::AssetId cell{};
            for (u32 i = 0; i < metadataUnit->outputCount; ++i) {
                const auto item = metadata.outputForUnit(unitIndex, i);
                if (item && item->assetKind == expectedKind && !output) output = item;
                else if (item && expectedKind == AssetFormat::AssetKind::Texture2D &&
                         item->assetKind == AssetFormat::AssetKind::Sprite) cell = item->assetId;
                else return Core::failure(Core::CoreErrorCode::InvalidArgument, "Unexpected media output");
            }
            if (!output) {
                return Tina::Core::failure(
                    Tina::Core::CoreErrorCode::InvalidArgument,
                    "Editor media source-import metadata has an incompatible output");
            }
            auto derivedId =
                kind == Tina::EditorApp::Detail::EditorSourceImportUnitKind::Texture
                    ? Tina::Asset::deriveTextureMediaAssetId(*primaryPath)
                    : Tina::Asset::deriveAudioMediaAssetId(*primaryPath);
            if (!derivedId) {
                return Tina::Core::failure(std::move(derivedId.error()));
            }
            if (output->assetId != *derivedId) {
                mediaAssetId = output->assetId;
            }
            // Renaming back to the original path can leave an explicit stable
            // ID equal to the derived ID. Only the saved settings distinguish them.
            const bool audio = expectedKind == Tina::AssetFormat::AssetKind::AudioClip;
            bool matched = false;
            // The validated metadata already identifies the common presets.
            // Only custom samplers and sheets need a payload read on reopen.
            if (!audio && !cell) {
                for (const auto compression : {Asset::TextureImportCompression::Automatic,
                                               Asset::TextureImportCompression::Rgba8,
                                               Asset::TextureImportCompression::Bc3}) {
                    auto preset = Asset::TextureImportSettings{.compression = compression};
                    auto contract = Asset::currentTextureSourceImportContract(*primaryPath, mediaAssetId, preset);
                    if (!contract) return Core::failure(std::move(contract.error()));
                    if (contract->settingsHash == metadataUnit->settingsHash) {
                        textureSettings = preset;
                        matched = true;
                        break;
                    }
                }
            }
            if (!audio && !matched) {
                auto settings = Detail::readTextureImportSettings(catalog, output->assetId, cell,
                                                                   metadataUnit->outputCount - 1U);
                if (!settings) return Core::failure(std::move(settings.error()));
                textureSettings = *settings;
            }
            for (const auto id : {mediaAssetId, output->assetId}) {
                if (matched) break;
                // A 1px image encodes one level for either mipmap preference.
                for (int attempt = 0; attempt < (audio ? 2 : 4); ++attempt) {
                    const auto storage = audio && attempt == 1 ? Storage::EncodedStream : Storage::MemoryPcm;
                    auto candidate = textureSettings;
                    if (!audio && attempt % 2 == 0) candidate.compression = Asset::TextureImportCompression::Automatic;
                    if (!audio && attempt >= 2) {
                        if (candidate.mipmaps || candidate.sheet()) break;
                        candidate.mipmaps = true;
                    }
                    auto contract = audio
                        ? Tina::Asset::currentAudioSourceImportContract(*primaryPath, id, storage)
                        : Tina::Asset::currentTextureSourceImportContract(*primaryPath, id, candidate);
                    if (!contract) return Tina::Core::failure(std::move(contract.error()));
                    if (contract->settingsHash == metadataUnit->settingsHash) {
                        mediaAssetId = id;
                        audioStorage = storage;
                        textureSettings = candidate;
                        matched = true;
                        break;
                    }
                }
                if (matched || mediaAssetId) break;
            }
            if (!matched) {
                return Tina::Core::failure(Tina::Core::CoreErrorCode::InvalidArgument,
                                           "Unrecognized media import settings in project metadata");
            }
        }
        units.push_back({
            .kind = kind,
            .sourcePathUtf8 = pathToUtf8(absolutePath),
            .mediaAssetId = mediaAssetId,
            .audioStorage = audioStorage,
            .texture = textureSettings,
        });
    }
    return units;
}
[[nodiscard]] inline Tina::Core::Result<std::vector<Tina::Asset::SourceImportPipelineUnitOutput>>
restoreSourceImportUnitOutputs(
    std::span<const Tina::EditorApp::Detail::EditorSourceImportUnit> units,
    const Tina::AssetFormat::SourceImportMetadataView& metadata)
{
    try {
        if (units.size() != metadata.header().unitCount) {
            return Tina::Core::failure(Tina::Core::CoreErrorCode::Internal,
                                       "Restored import units do not match project metadata");
        }
        std::vector<Tina::Asset::SourceImportPipelineUnitOutput> outputs;
        outputs.reserve(units.size());
        for (u32 unitIndex = 0; unitIndex < metadata.header().unitCount; ++unitIndex) {
            const auto metadataUnit = metadata.unit(unitIndex);
            if (!metadataUnit) {
                return Tina::Core::failure(
                    Tina::Core::CoreErrorCode::Internal,
                    "Editor source-import output unit disappeared after validation");
            }
            Tina::Asset::SourceImportPipelineUnitOutput mapping{
                .unitId = metadataUnit->unitId,
                .sourceUtf8Path = units[unitIndex].sourcePathUtf8,
            };
            mapping.outputs.reserve(metadataUnit->outputCount);
            for (u32 outputIndex = 0; outputIndex < metadataUnit->outputCount; ++outputIndex) {
                const auto output = metadata.outputForUnit(unitIndex, outputIndex);
                if (!output) {
                    return Tina::Core::failure(
                        Tina::Core::CoreErrorCode::Internal,
                        "Editor source-import output disappeared after validation");
                }
                mapping.outputs.push_back({
                    .assetId = output->assetId,
                    .assetKind = output->assetKind,
                });
            }
            outputs.push_back(std::move(mapping));
        }
        return outputs;
    } catch (const std::bad_alloc&) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::OutOfMemory,
            "Editor source-import output mapping allocation failed");
    }
}
[[nodiscard]] inline Tina::Core::Result<Tina::Asset::CatalogSnapshot> openEditorProjectCatalogManifest(
    std::string_view root, std::pmr::memory_resource& snapshotMemory)
{
    Tina::Asset::CatalogPackageOpenConfig config{};
    Tina::EditorApp::Detail::applyEditorCatalogLimits(config.manifest.catalog);
    config.manifest.catalog.memoryResource = &snapshotMemory;
    config.objectValidation = Tina::Asset::CatalogObjectValidation::OnDemand;
    return Tina::Asset::openCatalogPackage(root, config);
}

[[nodiscard]] inline Tina::Core::Result<ResolvedEditorProjectCatalog> resolveSourceImportCatalog(
    const Tina::Editor::EditorProjectWorkspace& workspace, std::pmr::memory_resource& snapshotMemory)
{
    try {
        const auto cache = sourceImportCachePaths(workspace);
        std::error_code existsError;
        const auto pointerStatus =
            std::filesystem::symlink_status(cache.activeCatalogPointer, existsError);
        if (existsError == std::errc::no_such_file_or_directory ||
            (!existsError && !std::filesystem::exists(pointerStatus))) {
            auto metadata = loadEditorAssetMetadata(workspace);
            if (!metadata) return Tina::Core::failure(std::move(metadata.error()));
            return ResolvedEditorProjectCatalog{
                .catalogRootUtf8 = std::string{workspace.cookedCatalogRootUtf8()},
                .sourceImportCatalogRootUtf8 = std::string{workspace.cookedCatalogRootUtf8()},
                .sourceImportStatePathUtf8 = pathToUtf8(cache.baselineState),
                .assetMetadata = std::move(*metadata),
            };
        }
        if (existsError) {
            return Tina::Core::failure(
                Tina::Core::CoreErrorCode::Io,
                "Editor could not inspect the active import Catalog pointer");
        }
        if (!Tina::EditorApp::Detail::isPhysicalImportFile(cache.activeCatalogPointer, pointerStatus)) {
            return Tina::Core::failure(
                Tina::Core::CoreErrorCode::InvalidArgument,
                "Editor active import Catalog pointer must be a physical regular file");
        }

        std::pmr::unsynchronized_pool_resource validationMemory;
        auto pointerBytes = Tina::Core::readFile(
            pathToUtf8(cache.activeCatalogPointer),
            {.maxBytes = 4096, .memoryResource = &validationMemory});
        if (!pointerBytes) {
            return Tina::Core::failure(std::move(pointerBytes.error()));
        }
        const std::string_view pointerText{
            reinterpret_cast<const char*>(pointerBytes->data()), pointerBytes->size()};
        if (pointerText.empty() || !Tina::Core::isStrictUtf8WithoutNul(pointerText)) {
            return Tina::Core::failure(
                Tina::Core::CoreErrorCode::InvalidArgument,
                "Editor active import Catalog pointer is not strict UTF-8");
        }
        const auto catalogRoot = std::filesystem::u8path(pointerText.begin(), pointerText.end());
        if (!catalogRoot.is_absolute()) {
            return Tina::Core::failure(
                Tina::Core::CoreErrorCode::InvalidArgument,
                "Editor active import Catalog pointer must be absolute");
        }
        if (auto status = validatePhysicalProjectDirectory(catalogRoot, "activeImportCatalog");
            !status) {
            return Tina::Core::failure(std::move(status.error()));
        }
        const auto stageRoot = catalogRoot.parent_path().lexically_normal();
        if (stageRoot.empty() || catalogRoot.filename() != "catalog") {
            return Tina::Core::failure(
                Tina::Core::CoreErrorCode::PermissionDenied,
                "Editor active import Catalog is not owned by a direct stage directory");
        }
        if (auto status = validatePhysicalProjectDirectory(stageRoot, "activeImportStage");
            !status) {
            return Tina::Core::failure(std::move(status.error()));
        }
        const auto statePath = stageRoot / "import-state.tmeta";
        const bool hasState = Tina::EditorApp::Detail::isPhysicalImportFile(
            statePath, std::filesystem::symlink_status(statePath, existsError));
        if (existsError || !hasState) {
            return Tina::Core::failure(
                Tina::Core::CoreErrorCode::NotFound,
                "Editor active import Catalog has no committed stage state");
        }

        const std::array cacheDirectories{
            cache.root.parent_path().parent_path(),
            cache.root.parent_path(),
            cache.root,
            cache.stages,
        };
        constexpr std::array<std::string_view, cacheDirectories.size()> cacheLabels{
            "toolRoot", "cacheRoot", "sourceImportRoot", "sourceImportStages",
        };
        for (u32 index = 0; index < cacheDirectories.size(); ++index) {
            if (auto status = validatePhysicalProjectDirectory(
                    cacheDirectories[index], cacheLabels[index]);
                !status) {
                return Tina::Core::failure(std::move(status.error()));
            }
        }

        std::error_code canonicalError;
        const auto physicalCatalog =
            std::filesystem::weakly_canonical(catalogRoot, canonicalError);
        if (canonicalError) {
            return Tina::Core::failure(
                Tina::Core::CoreErrorCode::Io,
                "Editor could not resolve the active import Catalog");
        }
        const auto physicalStages =
            std::filesystem::weakly_canonical(cache.stages, canonicalError);
        if (canonicalError) {
            return Tina::Core::failure(
                Tina::Core::CoreErrorCode::Io,
                "Editor could not resolve the source-import stage root");
        }
        const auto physicalStage =
            std::filesystem::weakly_canonical(stageRoot, canonicalError);
        if (canonicalError ||
            !pathsReferToSameLocation(physicalStage.parent_path(), physicalStages)) {
            return Tina::Core::failure(
                Tina::Core::CoreErrorCode::PermissionDenied,
                "Editor active import stage escaped the source-import stages root");
        }
        const auto projectRoot = std::filesystem::u8path(
            workspace.projectRootUtf8().begin(), workspace.projectRootUtf8().end());
        const auto physicalProject =
            std::filesystem::weakly_canonical(projectRoot, canonicalError);
        if (canonicalError ||
            !pathIsSameOrDescendant(physicalStages, physicalProject) ||
            !pathsReferToSameLocation(physicalCatalog.parent_path(), physicalStage)) {
            return Tina::Core::failure(
                Tina::Core::CoreErrorCode::PermissionDenied,
                "Editor active import Catalog escaped the project tool cache");
        }

        auto stateBytes = Tina::Core::readFile(
            pathToUtf8(statePath),
            {.maxBytes = Tina::Core::MaxReadFileBytes,
             .memoryResource = &validationMemory});
        if (!stateBytes) {
            return Tina::Core::failure(std::move(stateBytes.error()));
        }
        auto metadata = Tina::AssetFormat::parseSourceImportMetadataView(*stateBytes);
        if (!metadata) {
            return Tina::Core::failure(std::move(metadata.error()));
        }
        auto catalog = openEditorProjectCatalogManifest(pathToUtf8(catalogRoot), snapshotMemory);
        if (!catalog) {
            return Tina::Core::failure(std::move(catalog.error()));
        }
        auto revision = Tina::Asset::captureCatalogSnapshotRevision(*catalog);
        if (!revision) {
            return Tina::Core::failure(std::move(revision.error()));
        }
        const Tina::AssetFormat::SourceImportManifestRevision importRevision{
            .manifestDigest = revision->manifestDigest,
            .manifestBytes = revision->manifestBytes,
        };
        if (auto status = Tina::Asset::validateSourceImportCatalogBinding(
                *metadata, importRevision);
            !status) {
            return Tina::Core::failure(std::move(status.error()));
        }
        if (auto status = Tina::Asset::validateSourceImportCatalogOutputs(
                *metadata, *catalog);
            !status) {
            return Tina::Core::failure(std::move(status.error()));
        }
        auto units = restoreSourceImportUnits(workspace, *metadata, *catalog);
        if (!units) {
            return Tina::Core::failure(std::move(units.error()));
        }
        auto unitOutputs = restoreSourceImportUnitOutputs(*units, *metadata);
        if (!unitOutputs) {
            return Tina::Core::failure(std::move(unitOutputs.error()));
        }
        auto assetMetadata = loadEditorAssetMetadata(workspace);
        if (!assetMetadata) {
            return Tina::Core::failure(std::move(assetMetadata.error()));
        }
        return ResolvedEditorProjectCatalog{
            .catalogRootUtf8 = pathToUtf8(catalogRoot.lexically_normal()),
            .sourceImportCatalogRootUtf8 = pathToUtf8(catalogRoot.lexically_normal()),
            .sourceImportStatePathUtf8 = pathToUtf8(statePath.lexically_normal()),
            .sourceImportUnits = std::move(*units),
            .sourceImportUnitOutputs = std::move(*unitOutputs),
            .assetMetadata = std::move(*assetMetadata),
            .snapshot = std::move(*catalog),
        };
    } catch (const std::bad_alloc&) {
        return Tina::Core::failure(Tina::Core::CoreErrorCode::OutOfMemory,
                                   "Editor active import Catalog path allocation failed");
    } catch (const std::filesystem::filesystem_error& exception) {
        Tina::Core::Error error{Tina::Core::CoreErrorCode::Io,
                                "Editor active import Catalog resolution failed"};
        error.setNativeCode(exception.code().value());
        return Tina::Core::failure(std::move(error));
    }
}
[[nodiscard]] inline Tina::Core::Result<ResolvedEditorProjectCatalog> resolveProjectCatalogSnapshots(
    const Tina::Editor::EditorProjectWorkspace& workspace, std::pmr::memory_resource& snapshotMemory)
{
    auto resolved = resolveSourceImportCatalog(workspace, snapshotMemory);
    if (!resolved) {
        return Tina::Core::failure(std::move(resolved.error()));
    }
    try {
        const auto cache = authoringCachePaths(workspace);
        const auto pointer = authoringCatalogPointer(workspace, resolved->sourceImportCatalogRootUtf8);
        std::error_code pointerError;
        const auto pointerStatus = std::filesystem::symlink_status(
            pointer, pointerError);
        if (pointerError == std::errc::no_such_file_or_directory ||
            (!pointerError && !std::filesystem::exists(pointerStatus))) {
            return resolved;
        }
        if (pointerError || !Tina::EditorApp::Detail::isPhysicalImportFile(pointer, pointerStatus)) {
            return Tina::Core::failure(Tina::Core::CoreErrorCode::InvalidArgument,
                                       "Editor active authoring Catalog pointer is invalid");
        }
        std::pmr::unsynchronized_pool_resource validationMemory;
        auto pointerBytes = Tina::Core::readFile(
            pathToUtf8(pointer),
            {.maxBytes = 4096, .memoryResource = &validationMemory});
        if (!pointerBytes) {
            return Tina::Core::failure(std::move(pointerBytes.error()));
        }
        const std::string_view pointerText{
            reinterpret_cast<const char*>(pointerBytes->data()), pointerBytes->size()};
        if (pointerText.empty() || !Tina::Core::isStrictUtf8WithoutNul(pointerText)) {
            return Tina::Core::failure(Tina::Core::CoreErrorCode::InvalidArgument,
                                       "Editor active authoring Catalog pointer is not strict UTF-8");
        }
        const auto catalogRoot = std::filesystem::u8path(pointerText.begin(), pointerText.end());
        const auto stageRoot = catalogRoot.parent_path().lexically_normal();
        if (!catalogRoot.is_absolute() || stageRoot.empty() || catalogRoot.filename() != "catalog") {
            return Tina::Core::failure(Tina::Core::CoreErrorCode::InvalidArgument,
                                       "Editor active authoring Catalog pointer must be absolute");
        }
        const auto projectRoot = std::filesystem::u8path(
            workspace.projectRootUtf8().begin(), workspace.projectRootUtf8().end());
        for (const auto& directory : {cache.root.parent_path().parent_path(), cache.root.parent_path(),
                                      cache.root, cache.stages, stageRoot, catalogRoot}) {
            if (auto status = validatePhysicalProjectDirectory(directory, "authoringCatalog"); !status) {
                return Tina::Core::failure(std::move(status.error()));
            }
        }
        const auto physicalProject = std::filesystem::weakly_canonical(projectRoot);
        const auto physicalStages = std::filesystem::weakly_canonical(cache.stages);
        const auto physicalStage = std::filesystem::weakly_canonical(stageRoot);
        const auto physicalCatalog = std::filesystem::weakly_canonical(catalogRoot);
        if (!pathIsSameOrDescendant(physicalStages, physicalProject) ||
            !pathsReferToSameLocation(physicalStage.parent_path(), physicalStages) ||
            !pathsReferToSameLocation(physicalCatalog.parent_path(), physicalStage)) {
            return Tina::Core::failure(Tina::Core::CoreErrorCode::PermissionDenied,
                                       "Editor active authoring Catalog escaped its project cache");
        }
        resolved->catalogRootUtf8 = pathToUtf8(catalogRoot.lexically_normal());
        auto catalog = openEditorProjectCatalogManifest(resolved->catalogRootUtf8, snapshotMemory);
        if (!catalog) {
            return Tina::Core::failure(std::move(catalog.error()));
        }
        resolved->authoringCatalogRootUtf8 = resolved->catalogRootUtf8;
        resolved->snapshot = std::move(*catalog);
        return resolved;
    } catch (const std::bad_alloc&) {
        return Tina::Core::failure(Tina::Core::CoreErrorCode::OutOfMemory,
                                   "Editor authoring Catalog resolution allocation failed");
    } catch (const std::filesystem::filesystem_error& exception) {
        Tina::Core::Error error{Tina::Core::CoreErrorCode::Io,
                                "Editor authoring Catalog resolution failed"};
        error.setNativeCode(exception.code().value());
        return Tina::Core::failure(std::move(error));
    }
}

[[nodiscard]] Core::Status prepareSourceOnlyProject(const Editor::EditorProjectWorkspace& workspace);

[[nodiscard]] inline Tina::Core::Result<ResolvedEditorProjectCatalog> resolveProjectCatalog(
    const Tina::Editor::EditorProjectWorkspace& workspace, std::pmr::memory_resource& snapshotMemory)
try {
    const auto saving = Tina::Core::Detail::pathFromUtf8Bytes(workspace.projectRootUtf8()) /
                        ".tina" / PendingProjectSaveFile;
    if (std::filesystem::exists(std::filesystem::symlink_status(saving))) {
        Tina::Core::Error error{Tina::Core::CoreErrorCode::Io,
            "Project save is incomplete. If interrupted, check .tina/pending-save for the original project path"};
        error.addContext("pendingSave", pathToUtf8(saving));
        return Tina::Core::failure(std::move(error));
    }
    if (auto status = prepareSourceOnlyProject(workspace); !status) return Core::failure(std::move(status.error()));
    auto resolved = resolveProjectCatalogSnapshots(workspace, snapshotMemory);
    if (!resolved) return resolved;
    // Recovery may move a media file. Only the verified source manifest and
    // selected editing snapshot can identify the committed side of the move.
    auto recovered = Tina::EditorApp::Detail::EditorSourceImportTransaction::Recover({
        .cacheRoot = sourceImportCachePaths(workspace).root,
        .editingPointer = authoringCatalogPointer(workspace, resolved->sourceImportCatalogRootUtf8),
        .sourceRoot = workspace.sourceRootUtf8(),
        .cookedCatalog = workspace.cookedCatalogRootUtf8(),
        .sourceCatalog = resolved->sourceImportCatalogRootUtf8,
        .editingCatalog = resolved->authoringCatalogRootUtf8,
        .units = resolved->sourceImportUnits,
        .outputs = resolved->sourceImportUnitOutputs,
    });
    if (!recovered) return Tina::Core::failure(std::move(recovered.error()));
    resolved->importRecovered = *recovered;
    if (!resolved->snapshot) {
        auto catalog = openEditorProjectCatalogManifest(resolved->catalogRootUtf8, snapshotMemory);
        if (!catalog) return Core::failure(std::move(catalog.error()));
        resolved->snapshot = std::move(*catalog);
    }
    // Validate the selected package once and publish this same mounted snapshot.
    std::pmr::unsynchronized_pool_resource validationMemory;
    if (auto status = Tina::Asset::validateCatalogPackage(resolved->snapshot, {
            .file = {.memoryResource = &validationMemory},
            .verifyTypedPayload = true,
        }); !status) {
        return Core::failure(std::move(status.error()));
    }
    return resolved;
} catch (const std::bad_alloc&) {
    return Tina::Core::failure(Tina::Core::CoreErrorCode::OutOfMemory, "Project recovery allocation failed");
} catch (const std::system_error&) {
    return Tina::Core::failure(Tina::Core::CoreErrorCode::Io, "Cannot resolve the project recovery path");
}
[[nodiscard]] inline Tina::Core::Result<std::filesystem::path> createUniqueEditorTempDirectory(
    std::string_view directoryPrefix = "tina_editor_catalog_")
{
    std::error_code tempError;
    const std::filesystem::path tempRoot = std::filesystem::temp_directory_path(tempError);
    if (tempError) {
        Tina::Core::Error error{Tina::Core::CoreErrorCode::Io,
                                "Tina Editor could not query the temporary directory"};
        error.setNativeCode(tempError.value());
        error.addContext("temporary_directory_path", tempError.message());
        return Tina::Core::failure(std::move(error));
    }

    const auto seed = std::chrono::steady_clock::now().time_since_epoch().count();
    constexpr u32 MaximumAttempts = 256;
    for (u32 attempt = 0; attempt < MaximumAttempts; ++attempt) {
        const std::filesystem::path candidate =
            tempRoot / (std::string{directoryPrefix} + std::to_string(seed) + "_" +
                        std::to_string(attempt));
        std::error_code createError;
        if (std::filesystem::create_directory(candidate, createError)) {
            return candidate;
        }
        if (!createError) {
            continue;
        }
        std::error_code existsError;
        const bool exists = std::filesystem::exists(candidate, existsError);
        if (existsError || !exists) {
            Tina::Core::Error error{Tina::Core::CoreErrorCode::Io,
                                    "Tina Editor could not create a temporary directory"};
            error.setNativeCode(createError.value());
            error.addContext("candidate", pathToUtf8(candidate));
            return Tina::Core::failure(std::move(error));
        }
    }
    return Tina::Core::failure(Tina::Core::CoreErrorCode::AlreadyExists,
                               "Tina Editor exhausted temporary directory attempts");
}
[[nodiscard]] inline Tina::Core::Result<Tina::Asset::CatalogCookRequest>
createEditorAutoDemoCatalogFixtureRequest()
{
    std::string recipe;
#if defined(_WIN32)
    recipe = "platform WindowsX64\n";
#else
    recipe = "platform LinuxX64\n";
#endif
    const auto appendId = [&recipe](Tina::Core::AssetId id) {
        const auto text = id.canonicalText();
        recipe.append(text.data(), text.size());
    };

    recipe += "spriteanim ";
    appendId(editorAssetId(0x10U));
    recipe += " Loop ";
    appendId(editorAssetId(0x22U));
    recipe += ":0.10 ";
    appendId(editorAssetId(0x23U));
    recipe += ":0.15\n";
    recipe += "texture2d ";
    appendId(editorAssetId(0x21U));
    recipe += " 2 2 3478CFFF 4CB5AEFF F2C14EFF E05D5DFF\n";
    recipe += "sprite ";
    appendId(editorAssetId(0x22U));
    recipe += " ";
    appendId(editorAssetId(0x21U));
    recipe += " 0 0 0.5 0.5 0.5 0.5 16\n";
    recipe += "sprite ";
    appendId(editorAssetId(0x23U));
    recipe += " ";
    appendId(editorAssetId(0x21U));
    recipe += " 0.5 0 1 0.5 0.5 0.5 16\n";
    recipe += "sprite ";
    appendId(editorAssetId(0x24U));
    recipe += " ";
    appendId(editorAssetId(0x21U));
    recipe += " 0 0.5 0.5 1 0.5 0.5 16\n";
    recipe += "sprite ";
    appendId(editorAssetId(0x25U));
    recipe += " ";
    appendId(editorAssetId(0x21U));
    recipe += " 0.5 0.5 1 1 0.5 0.5 16\n";
    recipe += "tileset ";
    appendId(editorAssetId(0x41U));
    recipe += " ";
    appendId(editorAssetId(0x21U));
    recipe += " 16 16\n";
    recipe += "tile 1 0 0 0 0.5 0.5\n";
    recipe += "tile 2 1 0.5 0 1 0.5\n";
    recipe += "tile 3 0 0 0.5 0.5 1\n";
    recipe += "tile 4 0 0.5 0.5 1 1\n";
    recipe += "staticmesh ";
    appendId(editorAssetId(0x31U));
    recipe += " cube\n";
    recipe += "material ";
    appendId(editorAssetId(0x32U));
    recipe += " unlit opaque 0.26 0.68 0.92 1.0\n";
    recipe += "audioclip ";
    appendId(editorAssetId(0x60U));
    recipe += " 48000 1 480 sine 880\n";
    recipe += "fx2d ";
    appendId(editorAssetId(0x70U));
    recipe += " ";
    appendId(editorAssetId(0x22U));
    recipe +=
        " 12 10 1414090305 4294967296 4.0 2.0 -0.55 -0.35 0.55 0.35 -0.02 -0.01"
        " 0.02 0.02 10 10 0.20 0.20 0.12 0.12"
        " 0.352941176,0.862745098,1,0.901960784,0,0,0,0"
        " 0.313725490,0.549019608,1,0.470588235,0,0,0,0"
        " 0.0 2 11 8 10 0.18 0.04 8589934592 0 0 1 1"
        " 0.274509804,0.901960784,0.705882353,0.823529412,0,0,0,0 1 8\n";
    recipe += "tilemap ";
    appendId(editorAssetId(0x42U));
    recipe += " ";
    appendId(editorAssetId(0x41U));
    recipe += " 8 4 1.0\n";
    recipe += "tilelayer 1 1 Ground\n";
    recipe += "row 1 2 1 2 2 1 2 1\n";
    recipe += "row 3 0 0 3 4 0 0 4\n";
    recipe += "row 0 0 0 0 0 0 0 0\n";
    recipe += "row 0 0 0 0 0 0 0 0\n";
    recipe += "endlayer\n";
    recipe += "endtilemap\n";
    recipe += "navigation2d ";
    appendId(editorAssetId(NavigationPreviewAssetMarker));
    recipe += " 8 4 0 0 1";
    for (u32 cell = 0; cell < 32U; ++cell) {
        recipe += " 0:1";
    }
    recipe += "\n";
    return Tina::Asset::parseCatalogCookRecipe(recipe, ".");
}

[[nodiscard]] inline Tina::Core::Status publishEmptyEditorCatalog(
    std::string_view catalogRootUtf8,
    Tina::AssetFormat::TargetPlatform targetPlatform)
{
    auto manifest = Tina::AssetFormat::writeCookedManifestBytes({
        .targetPlatform = targetPlatform,
    });
    if (!manifest) {
        return Tina::Core::failure(std::move(manifest.error()));
    }
    return Tina::Asset::publishCatalogPackage(
        catalogRootUtf8, Tina::Asset::DefaultCatalogPackageRelativePath,
        *manifest, {});
}

struct EditorAssetResources final {
    std::pmr::unsynchronized_pool_resource memory{};
    std::optional<Tina::Asset::AssetSystem> system{};
    std::filesystem::path ownedWorkRoot{};
    std::vector<std::filesystem::path> ownedCatalogStageRoots{};
    std::string catalogRootUtf8{};
    std::string sourceImportCatalogRootUtf8{};
    std::string sourceImportStatePathUtf8{};
    std::string authoringCatalogRootUtf8{};
    std::vector<Tina::EditorApp::Detail::EditorSourceImportUnit> initialSourceImportUnits{};
    std::vector<Tina::Asset::SourceImportPipelineUnitOutput> initialSourceImportUnitOutputs{};
    std::vector<EditorAssetMetadataRecord> initialAssetMetadata{};
    std::optional<Tina::Editor::EditorProjectWorkspace> initialProjectWorkspace{};
    bool initialImportRecovered = false;
    u32 catalogEntryCount = 0;
    bool projectCatalogConfigured = false;
    bool testFixtureCatalog = false;

    EditorAssetResources() = default;
    EditorAssetResources(const EditorAssetResources&) = delete;
    EditorAssetResources& operator=(const EditorAssetResources&) = delete;

    ~EditorAssetResources() noexcept
    {
        system.reset();
        for (const auto& stageRoot : ownedCatalogStageRoots) {
            std::error_code cleanupError;
            std::filesystem::remove_all(stageRoot, cleanupError);
        }
        if (!ownedWorkRoot.empty()) {
            std::error_code cleanupError;
            std::filesystem::remove_all(ownedWorkRoot, cleanupError);
        }
    }
};
[[nodiscard]] inline Tina::Core::Status prepareEditorCatalog(const EditorLaunchOptions& options,
                                                      EditorAssetResources& resources)
{
    Tina::Asset::CatalogSnapshot projectCatalog;
    resources.projectCatalogConfigured =
        !options.catalogRootUtf8.empty() || !options.sourceImport.projectRootUtf8.empty();
    resources.testFixtureCatalog = options.autoDemo && !resources.projectCatalogConfigured;
    if (!options.sourceImport.projectRootUtf8.empty()) {
        auto workspace = openExistingEditorProjectWorkspace(
            options.sourceImport.projectRootUtf8);
        if (!workspace) {
            return Tina::Core::failure(std::move(workspace.error()));
        }
        auto resolvedCatalog = resolveProjectCatalog(*workspace, resources.memory);
        if (!resolvedCatalog) {
            return Tina::Core::failure(std::move(resolvedCatalog.error()));
        }
        resources.catalogRootUtf8 = std::move(resolvedCatalog->catalogRootUtf8);
        resources.sourceImportCatalogRootUtf8 =
            std::move(resolvedCatalog->sourceImportCatalogRootUtf8);
        resources.sourceImportStatePathUtf8 =
            std::move(resolvedCatalog->sourceImportStatePathUtf8);
        resources.authoringCatalogRootUtf8 =
            std::move(resolvedCatalog->authoringCatalogRootUtf8);
        resources.initialSourceImportUnits =
            std::move(resolvedCatalog->sourceImportUnits);
        resources.initialSourceImportUnitOutputs =
            std::move(resolvedCatalog->sourceImportUnitOutputs);
        resources.initialAssetMetadata = std::move(resolvedCatalog->assetMetadata);
        resources.initialImportRecovered = resolvedCatalog->importRecovered;
        resources.initialProjectWorkspace.emplace(std::move(*workspace));
        projectCatalog = std::move(resolvedCatalog->snapshot);
    } else if (resources.projectCatalogConfigured) {
        resources.catalogRootUtf8 = options.catalogRootUtf8;
        resources.sourceImportCatalogRootUtf8 = options.catalogRootUtf8;
    } else {
        auto workRoot = createUniqueEditorTempDirectory();
        if (!workRoot) {
            return Tina::Core::failure(std::move(workRoot.error()));
        }
        resources.ownedWorkRoot = std::move(*workRoot);
        resources.catalogRootUtf8 = pathToUtf8(resources.ownedWorkRoot / "catalog");
        if (resources.testFixtureCatalog) {
            auto request = createEditorAutoDemoCatalogFixtureRequest();
            if (!request) {
                return Tina::Core::failure(std::move(request.error()));
            }
            if (auto status = Tina::Asset::cookAndPublishCatalogPackage(
                    resources.catalogRootUtf8, *request);
                !status) {
                return status;
            }
        } else if (auto status = publishEmptyEditorCatalog(
                       resources.catalogRootUtf8, editorTargetPlatform());
                   !status) {
            return status;
        }
    }

    auto system = Tina::Asset::AssetSystem::Create({
        .initialAssetReserve = 128,
        .memoryResource = &resources.memory,
        .batch = {
            .file = {
                .memoryResource = std::pmr::new_delete_resource(),
            },
            .memoryResource = &resources.memory,
        },
        .requireTypedPayloads = true,
    });
    if (!system) {
        return Tina::Core::failure(std::move(system.error()));
    }
    auto status = resources.initialProjectWorkspace
        ? system->bindCatalog(resources.catalogRootUtf8, std::move(projectCatalog))
        : system->openAndBindCatalog(resources.catalogRootUtf8);
    if (!status) {
        return status;
    }
    resources.catalogEntryCount = system->catalog() != nullptr
                                      ? system->catalog()->entryCount()
                                      : 0U;
    resources.system.emplace(std::move(*system));
    return Tina::Core::success();
}
struct EditorProcessMemorySnapshot final {
    u64 workingSetBytes = 0;
    u64 peakWorkingSetBytes = 0;
    u64 privateBytes = 0;
    bool sampled = false;
};

inline constexpr auto PreviewThumbnailTimeBudget = std::chrono::milliseconds{2};

// Report only the latest plan, so an import can be distinguished from startup.
struct PreviewThumbnailStatistics final {
    u64 queued = 0;
    u64 ready = 0;
    u64 failed = 0;
    u64 promoted = 0;
    u64 frames = 0;
    u64 firstFrame = 0;
    u64 lastFrame = 0;
    u64 maxBatchItems = 0;
    u64 maxBatchBytes = 0;
    u64 yieldsBeforeBind = 0;
    u64 yieldsDuringBind = 0;
    u64 slowestBindBytes = 0;
    EditorFrameTimingStatistics frameTiming{};
    EditorFrameTimingStatistics loadTiming{};
    EditorFrameTimingStatistics bindTiming{};
    EditorFrameTimingStatistics bindItemTiming{};
};

struct LifecycleCounters final {
    u64 frameUpdates = 0;
    bool diagnosticOutputInputConflict = false;
    bool editorSettingsPathConflict = false;
    std::optional<Tina::Render::RenderStatistics> renderStatisticsAtExit{};
    double lastFrameSeconds = 0.0;
    // Profile-only CPU timing for the Editor UI orchestration and the layout
    // debugger refresh. These are intentionally separate from Runtime phase
    // timings so a Tracy capture can be correlated with the JSON report without
    // claiming that they cover UI commit or Render submit.
    EditorFrameTimingStatistics updateUiTiming{};
    EditorFrameTimingStatistics layoutDebuggerUiTiming{};
    EditorFrameIntervalStatistics layoutDebuggerDragFrameTiming{};
    u64 layoutDebugSnapshotChangedFrames = 0;
    u64 layoutDebugProjectionChangedFrames = 0;
    u64 layoutDebugDragFrames = 0;
    u64 layoutDebugAllBoundsSuppressedFrames = 0;
    u64 layoutDebugProfileMutationFrames = 0;
    u64 layoutDebugProfileCommittedSamples = 0;
    u64 layoutDebugProfileLayoutRebuildFrames = 0;
    u64 layoutDebugProfileLayoutMeasuredNodes = 0;
    u64 layoutDebugProfileLayoutArrangedNodes = 0;
    u64 layoutDebugProfileHitRebuildFrames = 0;
    u64 layoutDebugProfilePaintSnapshotRebuildFrames = 0;
    bool layoutDebugProfileCompleted = false;
    u64 uiStatisticsSamples = 0;
    UI::UIContextStatistics uiStatisticsFirst{};
    UI::UIContextStatistics uiStatisticsLast{};
    Tina::Core::usize uiStatisticsPeakPmrBytes = 0;
    u64 processWorkingSetBytes = 0;
    u64 processPrivateBytes = 0;
    u64 processPeakWorkingSetBytes = 0;
    u64 processPeakPrivateBytes = 0;
    EditorProcessMemorySnapshot processAfterOptions{};
    EditorProcessMemorySnapshot processAfterCatalog{};
    EditorProcessMemorySnapshot processAfterEngineCreate{};
    EditorProcessMemorySnapshot processFirstUiFrame{};
    EditorProcessMemorySnapshot processLastUiFrame{};
    EditorProcessMemorySnapshot processAfterRun{};
    EditorProcessMemorySnapshot processAfterEngineDestroy{};
    u64 stateEnters = 0;
    u64 stateExits = 0;
    u64 applicationShutdowns = 0;
    u64 uiRootsCreated = 0;
    u64 uiRootsReleased = 0;
    u64 hierarchySelectionChanges = 0;
    UI::UITreeViewItemKey finalSelectionKey = UI::InvalidUITreeViewItemKey;
    u64 finalSelectionIndex = 0;
    u64 hierarchyLogicalItems = 0;
    u32 automaticTransformStableId = 0;
    u32 automaticFinalSelectionStableId = 0;
    u64 projectAssetSelectionChanges = 0;
    u64 projectAssetOpenCount = 0;
    u64 projectAssetVisibleItems = 0;
    u64 documentTabCount = 0;
    u64 documentTabSwitches = 0;
    u64 tabOwnedDocumentLoads = 0;
    u64 tabOwnedDocumentSwaps = 0;
    u64 previewAssetBindingRefreshes = 0;
    u64 previewTextureUploads = 0;
    u64 previewTextureMigrationUploads = 0;
    u64 previewTextureBindingHits = 0;
    u64 previewOptionalCookedBytes = 0;
    PreviewThumbnailStatistics previewThumbnails{};
    u64 sourceImportCatalogCommitFrame = 0;
    EditorFrameTimingStatistics sourceImportCatalogCommitTiming{};
    u64 renderExtractions = 0;
    u64 gpuViewportLayoutSkips = 0;
    u64 gpuViewportSprites = 0;
    u64 gpuViewportMeshes = 0;
    u64 gpuViewportDocumentRevision = 0;
    u64 catalogAssetsLoaded = 0;
    u64 catalogGpuTextures = 0;
    u64 catalogGpuMeshes = 0;
    u64 catalogSpriteBindings = 0;
    u64 catalogMeshBindings = 0;
    u64 catalogMaterialBindings = 0;
    u64 catalogShaderBindings = 0;
    u64 catalogUnresolvedReferences = 0;
    u64 catalogResolved2DSprites = 0;
    u64 catalogResolved3DMeshes = 0;
    u64 tileMapDocumentRevision = 0;
    u64 tileMapLayerCount = 0;
    u64 tileMapChunkCount = 0;
    u64 tileMapAuthoredCells = 0;
    u64 tileMapCookArtifacts = 0;
    u64 tileMapCookPreviewBytes = 0;
    u64 tileMapEmittedSprites = 0;
    u64 tileMapEdits = 0;
    u64 tileMapUndos = 0;
    u64 tileMapRedos = 0;
    u64 tileMapGameplayGenerations = 0;
    u64 tileMapGameplaySpawnRecords = 0;
    u64 tileMapGameplayBytes = 0;
    u64 tileMapGameplaySourceRevision = 0;
    u64 navigationBakeRevision = 0;
    u64 navigationSourceTileMapRevision = 0;
    u64 navigationPayloadBytes = 0;
    u64 navigationCatalogPublishes = 0;
    u64 animationDocumentRevision = 0;
    u64 animationFrameCount = 0;
    u64 animationCookPreviewBytes = 0;
    u64 animationPreviewFrameIndex = 0;
    u64 animationEventCount = 0;
    u64 animationSelectedEventIndex = 0;
    u64 animationEventEdits = 0;
    u64 animationEventRejectedEdits = 0;
    u64 animationEdits = 0;
    u64 animationUndos = 0;
    u64 animationRedos = 0;
    u64 animationPlaybackTransitions = 0;
    u64 catalogEntryCount = 0;
    u64 workspaceSwitches = 0;
    bool editorActionsReady = false;
    u64 authoringEdits = 0;
    u64 authoringUndos = 0;
    u64 authoringRedos = 0;
    u64 authoringSaves = 0;
    u64 inspectorTransactions = 0;
    u64 inspectorRejectedTransactions = 0;
    u64 viewportGizmoBegins = 0;
    u64 viewportGizmoPreviews = 0;
    u64 viewportGizmoCommits = 0;
    u64 viewportTranslateGizmoCommits = 0;
    u64 viewportRotateGizmoCommits = 0;
    u64 viewportScaleGizmoCommits = 0;
    u64 viewportGroupGizmoCommits = 0;
    u64 viewportGroupRotateGizmoCommits = 0;
    u64 viewportGroupScaleGizmoCommits = 0;
    u64 viewportMaximumGizmoTargets = 0;
    u64 viewportGizmoCancels = 0;
    u64 viewportGizmoRejects = 0;
    u64 viewportNavigationBatches = 0;
    u64 viewportPan2DInputs = 0;
    u64 viewportZoom2DInputs = 0;
    u64 viewportOrbit3DInputs = 0;
    u64 viewportPan3DInputs = 0;
    u64 viewportDolly3DInputs = 0;
    u64 viewportMarqueeCommits = 0;
    u64 viewportMarqueeReplaceCommits = 0;
    u64 viewportMarqueeAddCommits = 0;
    u64 viewportMarqueeToggleCommits = 0;
    u64 viewportMarqueeSelectionChanges = 0;
    u64 viewportMarqueeAddedItems = 0;
    u64 viewportMarqueeRemovedItems = 0;
    u64 viewportMarqueeMaximumSelection = 0;
    u64 viewportMarqueeCancels = 0;
    u64 viewportMarqueeRejects = 0;
    u64 sceneAddCommands = 0;
    u64 sceneDuplicateCommands = 0;
    u64 sceneReparentRootCommands = 0;
    u64 sceneReparentCommands = 0;
    u64 sceneDeleteCommands = 0;
    u32 rgbaCaptureWidth = 0;
    u32 rgbaCaptureHeight = 0;
    u64 rgbaCaptureBytes = 0;
    bool rgbaCaptureAttempted = false;
    bool rgbaCaptureOk = false;
    bool rgbaCaptureOutputWritten = false;
    u32 automaticAddedStableId = 0;
    u32 automaticDuplicatedStableId = 0;
    u32 automaticAuthoringStage = 0;
    u64 playStarts = 0;
    u64 playPauses = 0;
    u64 playStepRequests = 0;
    u64 playResumes = 0;
    u64 playStops = 0;
    u64 playSimulationSteps = 0;
    u64 playMaximumSimulationTick = 0;
    // Animators built for the current play session, and how many times one
    // advanced onto a new frame. Both are zero while editing.
    Tina::Core::usize playAnimatorCount = 0;
    u64 playAnimatorFrameChanges = 0;
    u64 viewportGridRevision = 0;
    u64 viewportGridSegments = 0;
    u64 viewportGridMinorLines = 0;
    u64 viewportGridMajorLines = 0;
    u64 viewportGridAxisLines = 0;
    u64 savedSnapshotBytes = 0;
    u64 world2DSavedSnapshotBytes = 0;
    u64 world3DSavedSnapshotBytes = 0;
    u64 runtimePreviewInstantiations = 0;
    u64 documentRevision = 0;
    u64 documentEntityCount = 0;
    u64 documentUndoDepth = 0;
    u64 documentRedoDepth = 0;
    u64 cookPreviewBytes = 0;
    float selectedTransformPositionX = 0.0F;
    float selectedTransformPositionY = 0.0F;
    float selectedTransformPositionZ = 0.0F;
    float selectedTransformRotationXDegrees = 0.0F;
    float selectedTransformRotationYDegrees = 0.0F;
    float selectedTransformRotationZDegrees = 0.0F;
    float selectedTransformScaleX = 1.0F;
    float selectedTransformScaleY = 1.0F;
    float selectedTransformScaleZ = 1.0F;
    float viewportLogicalX = 0.0F;
    float viewportLogicalY = 0.0F;
    float viewportLogicalWidth = 0.0F;
    float viewportLogicalHeight = 0.0F;
    float viewportNormalizedX = 0.0F;
    float viewportNormalizedY = 0.0F;
    float viewportNormalizedWidth = 0.0F;
    float viewportNormalizedHeight = 0.0F;
    float viewportGizmoWorldDeltaX = 0.0F;
    float viewportGizmoWorldDeltaY = 0.0F;
    float viewportGizmoWorldDeltaZ = 0.0F;
    float viewportGizmoRotationDegrees = 0.0F;
    float viewportGizmoScaleFactorX = 1.0F;
    float viewportGizmoScaleFactorY = 1.0F;
    float viewportGizmoScaleFactorZ = 1.0F;
    float viewportZoomPercent = 100.0F;
    u64 editorLayoutRegions = 0;
    bool selectionVerified = false;
    bool runtimePreviewValid = false;
    bool gpuViewportReady = false;
    bool viewportGridReady = false;
    bool viewportGrid2DObserved = false;
    bool viewportGrid3DObserved = false;
    bool viewportLayoutReady = false;
    bool inspectorScrollConfigured = false;
    bool documentPathConfigured = false;
    bool documentLoaded = false;
    bool documentSaved = false;
    bool documentDirty = true;
    bool finalWorkspaceWorld2D = true;
    bool world2DDocumentPathConfigured = false;
    bool world3DDocumentPathConfigured = false;
    bool world2DDocumentLoaded = false;
    bool world3DDocumentLoaded = false;
    bool world2DDocumentDirty = true;
    bool world3DDocumentDirty = true;
    bool world2DWorkspaceReady = false;
    bool world3DWorkspaceReady = false;
    bool catalogReady = false;
    bool projectCatalogConfigured = false;
    bool testFixtureCatalog = false;
    bool projectAssetBrowserReady = false;
    bool documentTabsReady = false;
    u32 projectSwitches = 0;
    u64 sourceImportIntendedUnits = 0;
    u64 sourceImportStarts = 0;
    u64 sourceImportCompletions = 0;
    u64 sourceImportFailures = 0;
    u64 sourceImportBusyRetries = 0;
    u64 sourceImportCatalogReloads = 0;
    u64 sourceImportUnitsTotal = 0;
    u64 sourceImportUnitsRecooked = 0;
    u64 sourceImportUnitsRemoved = 0;
    u64 sourceImportObjectsReused = 0;
    u64 sourceImportAuthoredObjectsPreserved = 0;
    u64 sourceImportObjectsCooked = 0;
    u64 sourceImportCookedPayloadBytes = 0;
    u64 sourceImportTransientMemoryPeakBytes = 0;
    u64 sourceImportTransientMemoryBytesAfterRelease = 0;
    u64 sourceImportResidentCookedFileBytesBefore = 0;
    u64 sourceImportResidentCookedFileBytesAfterCommit = 0;
    EditorProcessMemorySnapshot sourceImportProcessBefore{};
    EditorProcessMemorySnapshot sourceImportProcessAfterWorker{};
    EditorProcessMemorySnapshot sourceImportProcessAfterCommit{};
    EditorProcessMemorySnapshot sourceImportProcessPeak{};
    EditorFrameWork frameWork{};
    EditorFrameIntervalStatistics frameTimingOverall{};
    EditorFrameIntervalStatistics frameTimingBeforeSourceImport{};
    EditorFrameIntervalStatistics frameTimingDuringSourceImport{};
    EditorFrameIntervalStatistics frameTimingAfterSourceImport{};
    bool sourceImportRunning = false;
    bool sourceImportReady = false;
    bool sourceImportStateCommitted = false;
    bool sourceImportPublishAborted = false;
    u64 sourceImportRecoveries = 0;
    u64 sourceImportCleanupFailures = 0;
    bool sourceImportRollbackFailed = false;
    bool sourceRenameRollbackFailed = false;
    u64 sourceImportPublishFailures = 0;
    std::string temporaryProjectRecoveryRootUtf8{};
    bool navigationBakeReady = false;
    bool navigationBakeDirty = true;
};

[[nodiscard]] inline EditorProcessMemorySnapshot queryEditorProcessMemory() noexcept
{
    EditorProcessMemorySnapshot snapshot{};
#if defined(_WIN32)
    PROCESS_MEMORY_COUNTERS_EX processMemory{};
    processMemory.cb = static_cast<DWORD>(sizeof(processMemory));
    if (::GetProcessMemoryInfo(::GetCurrentProcess(),
                               reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&processMemory),
                               static_cast<DWORD>(sizeof(processMemory))) != FALSE) {
        snapshot.workingSetBytes = static_cast<u64>(processMemory.WorkingSetSize);
        snapshot.peakWorkingSetBytes =
            static_cast<u64>(processMemory.PeakWorkingSetSize);
        snapshot.privateBytes = static_cast<u64>(processMemory.PrivateUsage);
        snapshot.sampled = true;
    }
#endif
    return snapshot;
}

inline void recordEditorProcessMemory(
    LifecycleCounters& counters,
    const EditorProcessMemorySnapshot& snapshot) noexcept
{
    if (!snapshot.sampled) {
        return;
    }
    counters.processWorkingSetBytes = snapshot.workingSetBytes;
    counters.processPrivateBytes = snapshot.privateBytes;
    counters.processPeakWorkingSetBytes =
        (std::max)(counters.processPeakWorkingSetBytes,
                   snapshot.peakWorkingSetBytes);
    counters.processPeakPrivateBytes =
        (std::max)(counters.processPeakPrivateBytes, snapshot.privateBytes);
}

inline void recordEditorProcessMemoryMaximum(
    EditorProcessMemorySnapshot& maximum,
    const EditorProcessMemorySnapshot& snapshot) noexcept
{
    if (!snapshot.sampled) {
        return;
    }
    maximum.sampled = true;
    maximum.workingSetBytes =
        (std::max)(maximum.workingSetBytes, snapshot.workingSetBytes);
    maximum.peakWorkingSetBytes =
        (std::max)(maximum.peakWorkingSetBytes,
                   snapshot.peakWorkingSetBytes);
    maximum.privateBytes =
        (std::max)(maximum.privateBytes, snapshot.privateBytes);
}

enum class EditorCommand : u32 {
    SwitchToWorld2D,
    SwitchToWorld3D,
    MoveSelectedPositiveX,
    ApplyTransform,
    ResetTransform,
    NodeApplySprite,
    NodeApplyCamera,
    NodeApplyPointLight,
    NodeApplyShadowOccluder,
    NodeApplyAnimationProperties,
    NodeApplyPhysicsBody,
    NodeApplyPhysicsShape,
    NodeToggleSpriteVisible,
    NodeToggleSpriteFlipX,
    NodeToggleSpriteFlipY,
    NodeSpriteBlendPremultiplied,
    NodeSpriteBlendAdditive,
    NodeToggleCameraActive,
    NodeTogglePointLightActive,
    NodeToggleShadowOccluderActive,
    NodeToggleSpriteAnimationAutoPlay,
    NodeTogglePhysicsBodyEnabled,
    NodeTogglePhysicsShapeEnabled,
    NodeTogglePhysicsShapeSensor,
    NodeTogglePhysicsShapeSensorEvents,
    NodeTogglePhysicsShapeContactEvents,
    NodeTogglePhysicsShapeHitEvents,
    NodeToggleMeshVisible,
    NodeTogglePhysics3D,
    NodeApplyPhysics3D,
    NodePhysics3DStatic,
    NodePhysics3DKinematic,
    NodePhysics3DDynamic,
    NodePhysics3DCharacter,
    NodePhysics3DBox,
    NodePhysics3DSphere,
    NodePhysics3DCapsule,
    NodeTogglePhysics3DSensor,
    NodeTogglePlayer3D,
    NodeToggleAnimation3D,
    NodeApplyAnimation3D,
    NodeToggleAnimation3DAutoPlay,
    NodePickAnimation3D,
    NodeAssignAnimation3D,
    NodeToggleCamera3D,
    NodeApplyCamera3D,
    NodeAssignSprite,
    NodePickSpriteAsset,
    SpriteAssetPickerConfirm,
    SpriteAssetPickerCancel,
    NodeAssignResource,
    NodePickResourceAsset,
    NodeToggleResourceActive,
    NodeToggleAudioLoop,
    FxApplyProperties,
    FxPickSprite,
    FxAssignSprite,
    FxPreviewPlay,
    FxPreviewRestart,
    Undo,
    Redo,
    HistoryJump,
    Save,
    SaveAs,
    SceneAdd,
    SceneAddConfirm,
    SceneAddCancel,
    ViewportCreateNode,
    ViewportPaste,
    SceneDuplicate,
    SceneCopy,
    ScenePaste,
    SceneSaveSubtreeTemplate,
    ScenePasteSubtreeTemplate,
    SceneDelete,
    SceneDeleteConfirm,
    SceneDeleteCancel,
    SceneRenameContext,
    SceneMoveUpContext,
    SceneMoveDownContext,
    SceneMoveToRootContext,
    SceneCopyContext,
    ScenePasteContext,
    SceneSaveSubtreeTemplateContext,
    ScenePasteSubtreeTemplateContext,
    SceneDeleteContext,
    SceneReparentRoot,
    SceneReparent,
    SceneFocus,
    PlayStartOrResume,
    PlayPause,
    PlayStep,
    PlayStop,
    PaintTile,
    EraseTile,
    BindTileset,
    EditTileSolids,
    ToggleTileSolid,
    ApplyTileSolids,
    CancelTileSolids,
    ToggleTileLayer,
    ToggleTileLayerLock,
    RenameTileLayer,
    RaiseTileLayer,
    LowerTileLayer,
    PlaceTilePoint,
    PlaceTileRectangle,
    RenameTileObject,
    SetTileObjectArchetype,
    ToggleTileObjectBlocker,
    ToggleTileObject,
    DeleteTileObject,
    AddTileLayer,
    AddObjectLayer,
    CookTileMapPreview,
    BakeNavigation2D,
    GenerateTileMapGameplay,
    AnimationTogglePlayback,
    AnimationPreviousFrame,
    AnimationNextFrame,
    AnimationAddFrame,
    AnimationDuplicateFrame,
    AnimationDeleteFrame,
    AnimationMoveFrameLeft,
    AnimationMoveFrameRight,
    AnimationCycleSprite,
    AnimationDecreaseDuration,
    AnimationIncreaseDuration,
    AnimationPreviousEvent,
    AnimationNextEvent,
    AnimationAddEvent,
    AnimationApplyEvent,
    AnimationRemoveEvent,
    AnimationCycleMode,
    AnimationCookPreview,
    ProjectTypeFilterAll,
    ProjectTypeFilterImages,
    ProjectTypeFilterModels,
    ProjectTypeFilterScenes,
    ProjectTypeFilterAudio,
    ProjectTypeFilterAnimation,
    ProjectTypeFilterOther,
    ViewportCyclePreset,
    ViewportPresetTop,
    ViewportPresetFront,
    ViewportPresetRight,
    ViewportResetView,
    RefreshProjectCatalog,
    CreateProject,
    OpenProject,
    ImportSource,
    ToggleAutoImport,
    ScanSource,
    PublishCatalog,
    ImportStreamAudio,
    RemoveSelectedSourceImport,
    OpenSelectedProjectAsset,
    InspectSelectedProjectAsset,
    ReimportSelectedProjectAsset,
    LocateProjectAssetSource,
    CopyProjectAssetId,
    CopyProjectAssetSourcePath,
    RevealProjectAssetDependencies,
    RenameSelectedProjectAsset,
    NewProjectAssetFolder,
    ProjectAssetNameConfirm,
    ProjectAssetNameCancel,
    RemoveSelectedProjectAsset,
    ProjectAssetRemoveConfirm,
    ProjectAssetRemoveCancel,
    CloseActiveDocument,
    DirtyCloseSave,
    DirtyCloseDiscard,
    DirtyCloseCancel,
    AutosaveRestore,
    AutosaveDiscard,
    AutosaveKeepBackup,
    ShowPreferences,
    ApplyPreferences,
    HidePreferences,
    ShowAbout,
    HideAbout,
    ToggleCameraPreview,
    ShowCommandPalette,
    HideCommandPalette,
    CommandPaletteExecute,
    AudioPreviewPlay,
    AudioPreviewStop,
};

[[nodiscard]] constexpr bool targetsProjectAsset(EditorCommand command) noexcept
{
    switch (command) {
    case EditorCommand::BindTileset:
    case EditorCommand::OpenSelectedProjectAsset:
    case EditorCommand::InspectSelectedProjectAsset:
    case EditorCommand::ReimportSelectedProjectAsset:
    case EditorCommand::LocateProjectAssetSource:
    case EditorCommand::CopyProjectAssetId:
    case EditorCommand::CopyProjectAssetSourcePath:
    case EditorCommand::RevealProjectAssetDependencies:
    case EditorCommand::RenameSelectedProjectAsset:
    case EditorCommand::RemoveSelectedProjectAsset:
        return true;
    default:
        return false;
    }
}

struct QueuedEditorCommand final {
    EditorCommand command;
    Core::AssetId assetId{};
    // Only the Snackbar action targets a particular edit. Toolbar and shortcut
    // Undo continue to operate on the current document at dispatch time.
    u64 snackbarUndoToken = 0;
};

// Keep 3D property routing explicit. These commands are intentionally adjacent
// for Inspector presentation, but dispatch must not turn a future enum insertion
// into an unintended document mutation.
[[nodiscard]] constexpr bool isGameplay3DNodePropertyCommand(
    EditorCommand command) noexcept
{
    switch (command) {
    case EditorCommand::NodeTogglePhysics3D:
    case EditorCommand::NodeApplyPhysics3D:
    case EditorCommand::NodePhysics3DStatic:
    case EditorCommand::NodePhysics3DKinematic:
    case EditorCommand::NodePhysics3DDynamic:
    case EditorCommand::NodePhysics3DCharacter:
    case EditorCommand::NodePhysics3DBox:
    case EditorCommand::NodePhysics3DSphere:
    case EditorCommand::NodePhysics3DCapsule:
    case EditorCommand::NodeTogglePhysics3DSensor:
    case EditorCommand::NodeTogglePlayer3D:
    case EditorCommand::NodeToggleAnimation3D:
    case EditorCommand::NodeApplyAnimation3D:
    case EditorCommand::NodeToggleAnimation3DAutoPlay:
    case EditorCommand::NodeAssignAnimation3D:
    case EditorCommand::NodeToggleCamera3D:
    case EditorCommand::NodeApplyCamera3D:
        return true;
    default:
        return false;
    }
}

[[nodiscard]] inline bool editorShortcutStarted(
    const Tina::FrameActionSnapshot& snapshot,
    Tina::InputActionId action) noexcept
{
    for (const Tina::FrameActionTransition& transition : snapshot.transitions) {
        const auto* input = std::get_if<Tina::InputActionTransition>(&transition);
        if (input != nullptr && input->action == action &&
            input->kind == Tina::InputActionTransitionKind::Started) {
            return true;
        }
    }
    return false;
}
[[nodiscard]] inline bool parseFiniteFloat(std::string_view text, float& value) noexcept
{
    const auto parsed = Tina::Core::parseStrictFloat(text);
    if (!parsed) return false;
    value = *parsed;
    return true;
}
struct EulerDegrees final {
    float x = 0.0F;
    float y = 0.0F;
    float z = 0.0F;
};
struct InspectorTransformInput final {
    std::optional<float> positionX{};
    std::optional<float> positionY{};
    std::optional<float> positionZ{};
    std::optional<float> rotationX{};
    std::optional<float> rotationY{};
    std::optional<float> rotationZ{};
    std::optional<float> scaleX{};
    std::optional<float> scaleY{};
    std::optional<float> scaleZ{};
};
using InspectorMixedTransformFlags = std::array<bool, 9>;
enum class InspectorTransformField : u8 {
    PositionX = 0,
    PositionY = 1,
    PositionZ = 2,
    RotationX = 3,
    RotationY = 4,
    RotationZ = 5,
    ScaleX = 6,
    ScaleY = 7,
    ScaleZ = 8,
};
[[nodiscard]] constexpr Tina::Core::usize inspectorTransformFieldIndex(
    InspectorTransformField field) noexcept
{
    return static_cast<Tina::Core::usize>(field);
}
[[nodiscard]] constexpr bool inspectorTransformFieldRequires3D(
    InspectorTransformField field) noexcept
{
    return field == InspectorTransformField::PositionZ ||
           field == InspectorTransformField::RotationX ||
           field == InspectorTransformField::RotationY ||
           field == InspectorTransformField::ScaleZ;
}
[[nodiscard]] inline Tina::Core::Result<std::optional<float>>
parseInspectorTransformValue(std::string_view text, std::string_view fieldName)
{
    if (text == "Mixed") {
        return std::optional<float>{};
    }
    float value = 0.0F;
    if (parseFiniteFloat(text, value)) {
        return value;
    }
    try {
        std::string message{fieldName};
        message += " must be a finite decimal or Mixed";
        return Tina::Core::failure(
            Tina::Editor::EditorErrorCode::InvalidAuthoringOperation, message);
    } catch (const std::bad_alloc&) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::OutOfMemory,
            "Inspector transform validation message allocation failed");
    }
}
[[nodiscard]] inline std::array<float, 4> quaternionFromEulerDegrees(EulerDegrees degrees) noexcept
{
    const float halfX = degrees.x * DegreesToRadians * 0.5F;
    const float halfY = degrees.y * DegreesToRadians * 0.5F;
    const float halfZ = degrees.z * DegreesToRadians * 0.5F;
    const float sinX = std::sin(halfX);
    const float cosX = std::cos(halfX);
    const float sinY = std::sin(halfY);
    const float cosY = std::cos(halfY);
    const float sinZ = std::sin(halfZ);
    const float cosZ = std::cos(halfZ);
    return {
        sinX * cosY * cosZ - cosX * sinY * sinZ,
        cosX * sinY * cosZ + sinX * cosY * sinZ,
        cosX * cosY * sinZ - sinX * sinY * cosZ,
        cosX * cosY * cosZ + sinX * sinY * sinZ,
    };
}
[[nodiscard]] inline EulerDegrees eulerDegreesFromQuaternion(float rotationX, float rotationY,
                                                       float rotationZ, float rotationW) noexcept
{
    const double lengthSquared = static_cast<double>(rotationX) * rotationX +
                                 static_cast<double>(rotationY) * rotationY +
                                 static_cast<double>(rotationZ) * rotationZ +
                                 static_cast<double>(rotationW) * rotationW;
    if (!std::isfinite(lengthSquared) || lengthSquared <= 1.0e-12) {
        return {};
    }
    const float inverseLength = static_cast<float>(1.0 / std::sqrt(lengthSquared));
    rotationX *= inverseLength;
    rotationY *= inverseLength;
    rotationZ *= inverseLength;
    rotationW *= inverseLength;

    const float sinPitch = std::clamp(2.0F * (rotationW * rotationY - rotationZ * rotationX), -1.0F, 1.0F);
    const float roll = std::atan2(2.0F * (rotationW * rotationX + rotationY * rotationZ),
                                  1.0F - 2.0F * (rotationX * rotationX + rotationY * rotationY));
    const float pitch = std::asin(sinPitch);
    const float yaw = std::atan2(2.0F * (rotationW * rotationZ + rotationX * rotationY),
                                 1.0F - 2.0F * (rotationY * rotationY + rotationZ * rotationZ));
    return EulerDegrees{
        .x = roll * RadiansToDegrees,
        .y = pitch * RadiansToDegrees,
        .z = yaw * RadiansToDegrees,
    };
}
[[nodiscard]] inline Tina::Core::Result<EditorLaunchOptions> parseOptions(int argumentCount, char** arguments)
{
    EditorLaunchOptions options{};
    bool hasFrames = false;
    bool hasDelay = false;
    bool hasWorld2DPath = false;
    bool hasWorld3DPath = false;
    bool hasCatalogRoot = false;
    bool hasRgbaOutput = false;
    bool hasRgbaStage = false;
    bool hasWorkspace = false;
    bool hasAutoDemo = false;
    bool hasProfileUi = false;
    bool hasProfileUiLayoutDrag = false;
    Tina::Core::ArgScanner scanner(argumentCount, arguments);
    while (scanner.next()) {
        auto sourceImportOption =
            Tina::EditorApp::Detail::parseEditorSourceImportLaunchOption(scanner,
                                                                        options.sourceImport);
        if (!sourceImportOption) {
            return Tina::Core::failure(std::move(sourceImportOption.error()));
        }
        if (*sourceImportOption) {
            continue;
        }
        if (const auto value = scanner.value("--frames")) {
            if (hasFrames) {
                return Tina::Core::failure(Tina::Core::CoreErrorCode::InvalidArgument,
                                           "Duplicate --frames argument");
            }
            if (!Tina::Core::parseUnsigned(*value, options.targetFrameCount)
                || options.targetFrameCount == 0) {
                return Tina::Core::failure(Tina::Core::CoreErrorCode::InvalidArgument,
                                           "--frames must be an unsigned integer greater than zero");
            }
            hasFrames = true;
            continue;
        }
        if (const auto value = scanner.value("--frame-delay-ms")) {
            if (hasDelay) {
                return Tina::Core::failure(Tina::Core::CoreErrorCode::InvalidArgument,
                                           "Duplicate --frame-delay-ms argument");
            }
            if (!Tina::Core::parseUnsigned(*value, options.frameDelayMilliseconds)) {
                return Tina::Core::failure(Tina::Core::CoreErrorCode::InvalidArgument,
                                           "--frame-delay-ms must be an unsigned integer");
            }
            hasDelay = true;
            continue;
        }
        if (const auto value = scanner.value("--world2d-path")) {
            if (hasWorld2DPath) {
                return Tina::Core::failure(Tina::Core::CoreErrorCode::InvalidArgument,
                                           "Duplicate --world2d-path argument");
            }
            if (value->empty()) {
                return Tina::Core::failure(Tina::Core::CoreErrorCode::InvalidArgument,
                                           "--world2d-path must not be empty");
            }
            try {
                options.world2DDocumentPathUtf8.assign(*value);
            } catch (const std::bad_alloc&) {
                return Tina::Core::failure(Tina::Core::CoreErrorCode::OutOfMemory,
                                           "Could not retain --world2d-path");
            }
            hasWorld2DPath = true;
            continue;
        }
        if (const auto value = scanner.value("--world3d-path")) {
            if (hasWorld3DPath) {
                return Tina::Core::failure(Tina::Core::CoreErrorCode::InvalidArgument,
                                           "Duplicate --world3d-path argument");
            }
            if (value->empty()) {
                return Tina::Core::failure(Tina::Core::CoreErrorCode::InvalidArgument,
                                           "--world3d-path must not be empty");
            }
            try {
                options.world3DDocumentPathUtf8.assign(*value);
            } catch (const std::bad_alloc&) {
                return Tina::Core::failure(Tina::Core::CoreErrorCode::OutOfMemory,
                                           "Could not retain --world3d-path");
            }
            hasWorld3DPath = true;
            continue;
        }
        if (const auto value = scanner.value("--catalog-root")) {
            if (hasCatalogRoot) {
                return Tina::Core::failure(Tina::Core::CoreErrorCode::InvalidArgument,
                                           "Duplicate --catalog-root argument");
            }
            if (value->empty()) {
                return Tina::Core::failure(Tina::Core::CoreErrorCode::InvalidArgument,
                                           "--catalog-root must not be empty");
            }
            try {
                options.catalogRootUtf8.assign(*value);
            } catch (const std::bad_alloc&) {
                return Tina::Core::failure(Tina::Core::CoreErrorCode::OutOfMemory,
                                           "Could not retain --catalog-root");
            }
            hasCatalogRoot = true;
            continue;
        }
        if (const auto value = scanner.value("--rgba-output")) {
            if (hasRgbaOutput) {
                return Tina::Core::failure(
                    Tina::Core::CoreErrorCode::InvalidArgument,
                    "Duplicate --rgba-output argument");
            }
            if (value->empty() || !Tina::Core::isStrictUtf8WithoutNul(*value)) {
                return Tina::Core::failure(
                    Tina::Core::CoreErrorCode::InvalidArgument,
                    "--rgba-output must be a non-empty strict UTF-8 path");
            }
            try {
                options.rgbaOutputUtf8.assign(*value);
            } catch (const std::bad_alloc&) {
                return Tina::Core::failure(
                    Tina::Core::CoreErrorCode::OutOfMemory,
                    "Could not retain --rgba-output");
            }
            hasRgbaOutput = true;
            continue;
        }
        if (const auto value = scanner.value("--rgba-stage")) {
            if (hasRgbaStage) {
                return Tina::Core::failure(
                    Tina::Core::CoreErrorCode::InvalidArgument,
                    "Duplicate --rgba-stage argument");
            }
            if (*value == "workspace") {
                options.rgbaStage = RgbaCaptureStage::Workspace;
            } else if (*value == "color-picker") {
                options.rgbaStage = RgbaCaptureStage::ColorPicker;
            } else if (*value == "delete-dialog") {
                options.rgbaStage = RgbaCaptureStage::DeleteDialog;
            } else {
                return Tina::Core::failure(
                    Tina::Core::CoreErrorCode::InvalidArgument,
                    "--rgba-stage must be workspace, color-picker, or delete-dialog");
            }
            hasRgbaStage = true;
            continue;
        }
        if (const auto value = scanner.value("--report-output")) {
            if (!options.reportOutputUtf8.empty()) {
                return Tina::Core::failure(
                    Tina::Core::CoreErrorCode::InvalidArgument,
                    "Duplicate --report-output argument");
            }
            if (value->empty() || !Tina::Core::isStrictUtf8WithoutNul(*value)) {
                return Tina::Core::failure(
                    Tina::Core::CoreErrorCode::InvalidArgument,
                    "--report-output must be a non-empty strict UTF-8 path");
            }
            try {
                options.reportOutputUtf8.assign(*value);
            } catch (const std::bad_alloc&) {
                return Tina::Core::failure(
                    Tina::Core::CoreErrorCode::OutOfMemory,
                    "Could not retain --report-output");
            }
            continue;
        }
        if (const auto value = scanner.value("--workspace")) {
            if (hasWorkspace) {
                return Tina::Core::failure(Tina::Core::CoreErrorCode::InvalidArgument,
                                           "Duplicate --workspace argument");
            }
            if (*value == "2d") {
                options.initialWorkspace = WorkspaceMode::World2D;
            } else if (*value == "3d") {
                options.initialWorkspace = WorkspaceMode::World3D;
            } else {
                return Tina::Core::failure(Tina::Core::CoreErrorCode::InvalidArgument,
                                           "--workspace must be 2d or 3d");
            }
            hasWorkspace = true;
            continue;
        }
        if (scanner.flag("--auto-demo")) {
            if (hasAutoDemo) {
                return Tina::Core::failure(
                    Tina::Core::CoreErrorCode::InvalidArgument,
                    "Duplicate --auto-demo argument");
            }
            options.autoDemo = true;
            hasAutoDemo = true;
            continue;
        }
        if (scanner.flag("--profile-ui")) {
            if (hasProfileUi) {
                return Tina::Core::failure(
                    Tina::Core::CoreErrorCode::InvalidArgument,
                    "Duplicate --profile-ui argument");
            }
            options.profileUi = true;
            hasProfileUi = true;
            continue;
        }
        if (scanner.flag("--profile-ui-layout-drag")) {
            if (hasProfileUiLayoutDrag) {
                return Tina::Core::failure(
                    Tina::Core::CoreErrorCode::InvalidArgument,
                    "Duplicate --profile-ui-layout-drag argument");
            }
            options.profileUi = true;
            options.profileUiLayoutDrag = true;
            hasProfileUiLayoutDrag = true;
            continue;
        }
        // An option that appeared without its value also reaches here, so it has to be told apart
        // from a genuinely unknown one before the generic message is returned.
        if (scanner.failed()) {
            return Tina::Core::failure(Tina::Core::CoreErrorCode::InvalidArgument,
                                       "Command-line option is missing its value");
        }
        return Tina::Core::failure(Tina::Core::CoreErrorCode::InvalidArgument,
                                   "Unsupported command-line argument");
    }
    if (auto status = Tina::EditorApp::Detail::validateEditorSourceImportLaunchOptions(
            options.sourceImport);
        !status) {
        return Tina::Core::failure(std::move(status.error()));
    }
    if (!options.sourceImport.projectRootUtf8.empty() && hasCatalogRoot) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::InvalidArgument,
            "--project-root and --catalog-root are mutually exclusive");
    }
    if (options.autoDemo && options.targetFrameCount == 0) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::InvalidArgument,
            "--auto-demo requires an explicit --frames value");
    }
    if (hasRgbaOutput && !options.autoDemo) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::InvalidArgument,
            "--rgba-output requires --auto-demo");
    }
    if (hasRgbaStage && !hasRgbaOutput) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::InvalidArgument,
            "--rgba-stage requires --rgba-output");
    }
    if (options.autoDemo &&
        options.targetFrameCount < AutomaticAuthoringMinimumFrameCount) {
        std::string message = "--auto-demo requires --frames of at least ";
        message += std::to_string(AutomaticAuthoringMinimumFrameCount);
        return Tina::Core::failure(Tina::Core::CoreErrorCode::InvalidArgument,
                                   std::move(message));
    }
    if (options.profileUiLayoutDrag && options.autoDemo) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::InvalidArgument,
            "--profile-ui-layout-drag cannot be combined with --auto-demo");
    }
    if (options.profileUiLayoutDrag && options.sourceImport.importOnStart) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::InvalidArgument,
            "--profile-ui-layout-drag cannot be combined with startup source import");
    }
    if (options.profileUiLayoutDrag &&
        (!hasFrames || options.targetFrameCount < LayoutDebugProfileMinimumFrameCount)) {
        std::string message =
            "--profile-ui-layout-drag requires --frames of at least ";
        message += std::to_string(LayoutDebugProfileMinimumFrameCount);
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::InvalidArgument, std::move(message));
    }
    return options;
}
[[nodiscard]] inline UI::UILayoutStyle percentSize(float widthPercent, float heightPercent) noexcept
{
    UI::UILayoutStyle style{};
    style.size.width = UI::UILayoutLength::Percent(widthPercent);
    style.size.height = UI::UILayoutLength::Percent(heightPercent);
    return style;
}
[[nodiscard]] inline UI::UILayoutStyle fixedSize(float width, float height) noexcept
{
    UI::UILayoutStyle style{};
    style.size.width = UI::UILayoutLength::Px(width);
    style.size.height = UI::UILayoutLength::Px(height);
    return style;
}
[[nodiscard]] inline UI::UILayoutStyle fillWidth(float height) noexcept
{
    UI::UILayoutStyle style{};
    style.size.width = UI::UILayoutLength::Percent(100.0F);
    style.size.height = UI::UILayoutLength::Px(height);
    return style;
}
[[nodiscard]] inline UI::UILayoutStyle growingRegion() noexcept
{
    UI::UILayoutStyle style = percentSize(100.0F, 100.0F);
    style.flexItem.grow = 1.0F;
    style.flexItem.shrink = 1.0F;
    style.flexItem.basis = UI::UILayoutLength::Px(0.0F);
    return style;
}
[[nodiscard]] inline UI::UILayoutStyle hierarchyRenameLayout(
    UI::UIVisibility visibility, float offsetX = 0.0F, float offsetY = 0.0F,
    float width = 0.0F, float height = 0.0F) noexcept
{
    UI::UILayoutStyle style = fixedSize(width, height);
    style.placement = UI::UILayoutPlacement::Overlay;
    style.visibility = visibility;
    style.overlay.horizontal = UI::UIAxisAlignment::Start;
    style.overlay.vertical = UI::UIAxisAlignment::Start;
    style.overlay.offset.x = UI::UILayoutLength::Px(offsetX);
    style.overlay.offset.y = UI::UILayoutLength::Px(offsetY);
    return style;
}
[[nodiscard]] inline UI::UILayoutStyle editorDialogOverlayLayout() noexcept
{
    UI::UILayoutStyle style = percentSize(100.0F, 100.0F);
    style.placement = UI::UILayoutPlacement::Overlay;
    style.overlay.horizontal = UI::UIAxisAlignment::Stretch;
    style.overlay.vertical = UI::UIAxisAlignment::Stretch;
    style.overlay.anchorToBorderBox = true;
    return style;
}
inline constexpr u32 DirtyCloseSaveActionIndex = 0U;
inline constexpr u32 DirtyCloseDiscardActionIndex = 1U;
inline constexpr u32 DirtyCloseCancelActionIndex = 2U;
inline constexpr u32 AutosaveRestoreActionIndex = 0U;
inline constexpr u32 AutosaveDiscardActionIndex = 1U;
inline constexpr u32 AutosaveKeepBackupActionIndex = 2U;
inline constexpr u32 SceneDeleteCancelActionIndex = 0U;
inline constexpr u32 SceneDeleteConfirmActionIndex = 1U;
inline constexpr u32 AboutCloseActionIndex = 0U;
inline constexpr u32 PreferencesCancelActionIndex = 0U;
inline constexpr u32 PreferencesApplyActionIndex = 1U;
inline constexpr u32 ProjectAssetDialogCancelActionIndex = 0U;
inline constexpr u32 ProjectAssetDialogConfirmActionIndex = 1U;
inline constexpr std::string_view ProjectAssetRenameHint =
    "Keep the file extension. Renaming rebuilds the asset with the same ID.";
inline constexpr std::string_view ProjectAssetFolderHint =
    "Create a folder inside the project Source directory.";
inline constexpr u32 HelpMainMenuIndex = 3U;
inline constexpr u32 CommandPaletteCloseActionIndex = 0U;
inline constexpr u32 CommandPaletteRunActionIndex = 1U;
[[nodiscard]] inline u32 stableEntityIdForHierarchyItem(UI::UITreeViewItemKey key) noexcept
{
    return key <= (std::numeric_limits<u32>::max)()
               ? static_cast<u32>(key)
               : 0;
}
struct EditorHierarchyRow final {
    UI::UITreeViewItemKey key = UI::InvalidUITreeViewItemKey;
    u32 stableId = 0;
    u32 parentStableId = 0;
    u32 level = 0;
    bool expandable = false;
    bool collapsed = false;
    bool filterVisible = false;
    EditorIcon icon = EditorIcon::Scene;
    u32 parentRow = 0;
    std::optional<u32> visibleIndex{};
    std::string label{};
    // Node template display name, shared with the creation picker so the
    // hierarchy and the Inspector report the same kind vocabulary.
    std::string_view kindName{};
};
struct HierarchyRenameEdit final {
    // Both scrolling a virtual row into view and showing its sibling TextEdit
    // take effect on the next layout publication.
    enum class Phase { Requested, Revealing, Focusing, Editing, Dismissed };
    enum class Key { None, Submit, Cancel };
    InspectorTarget owner{};
    u32 stableId = 0;
    Phase phase = Phase::Requested;
    Key key = Key::None;
    bool composing = false;
};
struct InspectorNavigation final {
    Tina::Editor::EditorDocumentKey documentKey{};
    u32 sourceStableId = 0;
    u32 targetStableId = 0;
};
struct SceneDeleteConfirmation final {
    Tina::Editor::EditorDocumentKey documentKey{};
    WorkspaceMode workspace = WorkspaceMode::World2D;
    u32 stableId = 0;
    u64 documentRevision = 0;
    bool confirming = false;
};
// Pending "create node" choice. Captured when the picker opens so a document
// that changes underneath it is detected before anything is published.
struct SceneAddRequest final {
    Tina::Editor::EditorDocumentKey documentKey{};
    WorkspaceMode workspace = WorkspaceMode::World2D;
    u32 parentStableId = 0;
    u64 documentRevision = 0;
    bool creating = false;
};

enum class ProjectAssetViewMode : u8 {
    Grid = 0,
    List = 1,
};

// The asset browser shares the left dock with Hierarchy. Bound its viewport
// even when the splitter is dragged across a very large desktop.
inline constexpr float ProjectAssetMaxViewportHeight = 1080.0F;

[[nodiscard]] constexpr UI::UIVirtualGridViewStyle projectAssetViewStyle(
    ProjectAssetViewMode mode) noexcept
{
    const bool grid = mode == ProjectAssetViewMode::Grid;
    const float height = grid ? 84.0F : 48.0F;
    const float gap = grid ? 6.0F : 4.0F;
    return {
        .minimumItemWidth = grid ? 92.0F : 320.0F,
        .itemHeight = height,
        .columnGap = gap,
        .rowGap = gap,
        .maximumColumnCount = grid ? 12U : 1U,
        .stretchLastRow = !grid,
        .overscanRows = 1U,
        .wheelStep = height + gap,
        .itemTextOverflow = UI::UITextOverflow::Ellipsis,
    };
}

[[nodiscard]] inline u32 projectAssetMaterializedCapacity() noexcept
{
    // One fixed pool serves both presentations. A fractional scroll can show
    // part of one extra row, in addition to the rows prefetched on both ends.
    const auto capacity = [](ProjectAssetViewMode mode) {
        const auto style = projectAssetViewStyle(mode);
        const float stride = style.itemHeight + style.rowGap;
        const auto rows = static_cast<u32>(std::ceil(ProjectAssetMaxViewportHeight / stride));
        return style.maximumColumnCount * (rows + 1U + 2U * style.overscanRows);
    };
    return (std::max)(capacity(ProjectAssetViewMode::Grid), capacity(ProjectAssetViewMode::List));
}

enum class HierarchyDropIntent : u8 {
    Reparent,
    ReorderBefore,
    ReorderAfter,
};
struct HierarchyDropRequest final {
    u32 sourceStableId = 0;
    u32 targetStableId = 0;
    HierarchyDropIntent intent = HierarchyDropIntent::Reparent;
};
enum class ProjectAssetDropTarget : u8 {
    Invalid,
    HierarchyNode,
    InspectorResourceSlot,
    Viewport,
};
struct ProjectAssetDropRequest final {
    Tina::Core::AssetId assetId{};
    ProjectAssetDropTarget target = ProjectAssetDropTarget::Invalid;
    u32 targetStableId = 0;
    UI::UILogicalPoint viewportPosition{};
    // OS file drops finish asynchronously. A world point keeps the original
    // placement even if the user pans or zooms while the import runs.
    std::optional<Tina::Math::Vec3> worldPoint{};
};

inline constexpr std::string_view RemoveImportTitle = "Remove this import?";
inline constexpr std::string_view RemoveImportBody =
    "All assets from this import will leave the project.\nThe source file will stay on disk.";

struct TileSolidsDraft final {
    Core::AssetId tileset{};
    Core::ContentHash hash{};
    u64 catalog = 0;
    u32 selected = 0;
    bool focusPending = true;
    std::bitset<AssetFormat::TilesetWire::MaxTiles> changes{};
    // Grid labels are borrowed until the data source is detached. Keep the
    // alternate caption even when a second toggle restores the original.
    std::map<u32, std::string> alternateLabels{};
};

struct ProjectAssetRemoveConfirmation final {
    // The grid can also remove an intended unit with no Catalog output.
    Tina::Core::AssetId assetId{};
    // A local grid has no import row. Pin its Catalog generation instead.
    std::optional<u64> tilesetCatalog{};
    UI::UIDataGridRowKey rowKey{};
    std::string sourcePathUtf8{};
    bool confirming = false;
};

struct ProjectAssetNameEdit final {
    enum class Feedback { Hint, Error, RestoreHint };
    // Rename pins the original media path. New Folder pins the Source root.
    Tina::Core::AssetId assetId{};
    std::string sourcePathUtf8{};
    UI::UINodeId input{};
    std::optional<EditorCommand> keyboardCommand{};
    Feedback feedback = Feedback::Hint;
    bool focusPending = true;
    bool composing = false;
};

enum class FileDropFeedbackState : u8 {
    Hidden,
    Accepted,
    Processing,
    Committed,
    Rejected,
    Failed,
};

// The owner projects the current batch phase onto active AssetIds only.
enum class EditorAssetImportStatus : u8 {
    Ready = 0,
    Preparing,
    Copying,
    Cooking,
    Cancelling,
    ReadyToCommit,
    Committed,
    Error,
};

struct ViewportImagePlacement final {
    InspectorTarget target{};
    Tina::Math::Vec3 point{};
    Core::AssetId texture{};
    u64 catalog{};
};

struct PendingFileDrop final {
    std::vector<std::string> pathsUtf8{};
    Tina::Core::usize pathBytes = 0;
    std::optional<ViewportImagePlacement> placement{};
};

struct SavedTileMapChunkBaseline final {
    Tina::Core::AssetId assetId{};
    std::vector<std::byte> payloadBytes{};
};
struct SavedDocumentBaseline final {
    Tina::Core::AssetId assetId{};
    Tina::Core::AssetId tileMapTilesetId{};
    std::vector<std::byte> primaryBytes{};
    std::vector<SavedTileMapChunkBaseline> tileMapChunks{};
    std::vector<Tina::Core::AssetId> animationFrameSprites{};
    bool captured = false;

    [[nodiscard]] Tina::Core::usize byteCount() const noexcept
    {
        Tina::Core::usize total = primaryBytes.size();
        for (const SavedTileMapChunkBaseline& chunk : tileMapChunks) {
            total += chunk.payloadBytes.size();
        }
        return total;
    }
};
[[nodiscard]] inline Tina::Core::Result<SavedDocumentBaseline>
captureSavedBaseline(const Tina::Editor::World2DAuthoringDocument& document)
{
    try {
        SavedDocumentBaseline baseline{};
        const std::span<const std::byte> bytes = document.snapshotBytes();
        baseline.primaryBytes.assign(bytes.begin(), bytes.end());
        baseline.captured = true;
        return baseline;
    } catch (const std::bad_alloc&) {
        return Tina::Core::failure(Tina::Core::CoreErrorCode::OutOfMemory,
                                   "World2D saved baseline allocation failed");
    }
}
[[nodiscard]] inline Tina::Core::Result<SavedDocumentBaseline>
captureSavedBaseline(const Tina::Editor::World3DAuthoringDocument& document)
{
    try {
        SavedDocumentBaseline baseline{};
        const std::span<const std::byte> bytes = document.payloadBytes();
        baseline.primaryBytes.assign(bytes.begin(), bytes.end());
        baseline.captured = true;
        return baseline;
    } catch (const std::bad_alloc&) {
        return Tina::Core::failure(Tina::Core::CoreErrorCode::OutOfMemory,
                                   "World3D saved baseline allocation failed");
    }
}
[[nodiscard]] inline Tina::Core::Result<SavedDocumentBaseline>
captureSavedBaseline(const Tina::Editor::TileMapAuthoringDocument& document)
{
    try {
        SavedDocumentBaseline baseline{};
        baseline.assetId = document.tileMapId();
        baseline.tileMapTilesetId = document.tilesetId();
        const std::span<const std::byte> rootBytes = document.rootPayloadBytes();
        baseline.primaryBytes.assign(rootBytes.begin(), rootBytes.end());
        baseline.tileMapChunks.reserve(document.chunkCount());
        for (Tina::Core::usize index = 0; index < document.chunkCount(); ++index) {
            const auto chunk = document.chunkPayloadAt(index);
            if (!chunk) {
                return Tina::Core::failure(
                    Tina::Core::CoreErrorCode::Internal,
                    "TileMap chunk disappeared while capturing the saved baseline");
            }
            SavedTileMapChunkBaseline savedChunk{.assetId = chunk->assetId};
            savedChunk.payloadBytes.assign(chunk->payloadBytes.begin(),
                                           chunk->payloadBytes.end());
            baseline.tileMapChunks.push_back(std::move(savedChunk));
        }
        baseline.captured = true;
        return baseline;
    } catch (const std::bad_alloc&) {
        return Tina::Core::failure(Tina::Core::CoreErrorCode::OutOfMemory,
                                   "TileMap saved baseline allocation failed");
    }
}
[[nodiscard]] inline Tina::Core::Result<SavedDocumentBaseline>
captureSavedBaseline(const Tina::Editor::SpriteAnimationAuthoringDocument& document)
{
    try {
        SavedDocumentBaseline baseline{};
        baseline.assetId = document.clipId();
        const std::span<const std::byte> bytes = document.payloadBytes();
        baseline.primaryBytes.assign(bytes.begin(), bytes.end());
        // The payload stores dependency indices, so replacing a Sprite can leave
        // the payload unchanged when the new dependency has the same index.
        baseline.animationFrameSprites.reserve(document.frameCount());
        for (Tina::Core::usize index = 0; index < document.frameCount(); ++index) {
            baseline.animationFrameSprites.push_back(document.frameAt(index)->spriteId);
        }
        baseline.captured = true;
        return baseline;
    } catch (const std::bad_alloc&) {
        return Tina::Core::failure(Tina::Core::CoreErrorCode::OutOfMemory,
                                   "SpriteAnimation saved baseline allocation failed");
    }
}
[[nodiscard]] inline Tina::Core::Result<SavedDocumentBaseline>
captureSavedBaseline(const Tina::Editor::Fx2DAuthoringDocument& document)
{
    try {
        SavedDocumentBaseline baseline{};
        const std::span<const std::byte> bytes = document.payloadBytes();
        baseline.primaryBytes.assign(bytes.begin(), bytes.end());
        baseline.captured = true;
        return baseline;
    } catch (const std::bad_alloc&) {
        return Tina::Core::failure(Tina::Core::CoreErrorCode::OutOfMemory,
                                   "Fx2D saved baseline allocation failed");
    }
}
[[nodiscard]] inline bool baselineBytesMatch(const std::vector<std::byte>& baseline,
                                      std::span<const std::byte> current) noexcept
{
    return baseline.size() == current.size() &&
           std::equal(baseline.begin(), baseline.end(), current.begin());
}
[[nodiscard]] inline bool savedBaselineMatches(
    const SavedDocumentBaseline& baseline,
    const Tina::Editor::World2DAuthoringDocument& document) noexcept
{
    return baseline.captured &&
           baselineBytesMatch(baseline.primaryBytes, document.snapshotBytes());
}
[[nodiscard]] inline bool savedBaselineMatches(
    const SavedDocumentBaseline& baseline,
    const Tina::Editor::World3DAuthoringDocument& document) noexcept
{
    return baseline.captured &&
           baselineBytesMatch(baseline.primaryBytes, document.payloadBytes());
}
[[nodiscard]] inline bool savedBaselineMatches(
    const SavedDocumentBaseline& baseline,
    const Tina::Editor::TileMapAuthoringDocument& document) noexcept
{
    if (!baseline.captured || baseline.assetId != document.tileMapId() ||
        baseline.tileMapTilesetId != document.tilesetId() ||
        !baselineBytesMatch(baseline.primaryBytes, document.rootPayloadBytes()) ||
        baseline.tileMapChunks.size() != document.chunkCount()) {
        return false;
    }
    for (Tina::Core::usize index = 0; index < baseline.tileMapChunks.size(); ++index) {
        const auto current = document.chunkPayloadAt(index);
        if (!current || current->assetId != baseline.tileMapChunks[index].assetId ||
            !baselineBytesMatch(baseline.tileMapChunks[index].payloadBytes,
                                current->payloadBytes)) {
            return false;
        }
    }
    return true;
}
[[nodiscard]] inline bool savedBaselineMatches(
    const SavedDocumentBaseline& baseline,
    const Tina::Editor::SpriteAnimationAuthoringDocument& document) noexcept
{
    if (!baseline.captured || baseline.assetId != document.clipId() ||
        baseline.animationFrameSprites.size() != document.frameCount() ||
        !baselineBytesMatch(baseline.primaryBytes, document.payloadBytes())) {
        return false;
    }
    for (Tina::Core::usize index = 0; index < document.frameCount(); ++index) {
        if (baseline.animationFrameSprites[index] != document.frameAt(index)->spriteId) {
            return false;
        }
    }
    return true;
}
[[nodiscard]] inline bool savedBaselineMatches(
    const SavedDocumentBaseline& baseline,
    const Tina::Editor::Fx2DAuthoringDocument& document) noexcept
{
    return baseline.captured &&
           baselineBytesMatch(baseline.primaryBytes, document.payloadBytes());
}
struct WorkspaceSessionState final {
    Tina::Editor::EditorDocumentKey key{};
    std::string documentPathUtf8{};
    SavedDocumentBaseline savedBaseline{};
    Tina::AssetFormat::TargetPlatform targetPlatform =
        Tina::AssetFormat::TargetPlatform::WindowsX64;
    bool loadedFromPath = false;
    bool autosaveRestoreChecked = false;
    Tina::Core::MonotonicTimePoint autosaveLastWrite{};
    Tina::Core::MonotonicTimePoint autosaveLastFailure{};
    std::optional<Tina::Core::MonotonicTimePoint> autosaveCleanupLastFailure{};
    // The last revision verified clean, published as a backup, or restored.
    std::optional<Tina::Core::u64> autosaveProcessedRevision{};

    [[nodiscard]] bool hasDocumentPath() const noexcept
    {
        return !documentPathUtf8.empty();
    }
};
struct InitialAuthoringDocuments final {
    Tina::Editor::World2DAuthoringDocument world2D;
    Tina::Editor::World3DAuthoringDocument world3D;
    Tina::Editor::TileMapAuthoringDocument tileMap;
    Tina::Editor::SpriteAnimationAuthoringDocument spriteAnimation;
    Tina::Editor::Fx2DAuthoringDocument fx2D;
    WorkspaceSessionState world2DSession;
    WorkspaceSessionState world3DSession;
};
// A Catalog-backed authoring tab keeps its own document while another tab of
// the same kind is active. The active document of each kind remains in the
// existing members so the established preview/editor code can use one owner.
using TabAuthoringDocument =
    std::variant<Tina::Editor::World2DAuthoringDocument,
                 Tina::Editor::World3DAuthoringDocument,
                 Tina::Editor::TileMapAuthoringDocument,
                 Tina::Editor::SpriteAnimationAuthoringDocument,
                 Tina::Editor::Fx2DAuthoringDocument>;
struct LoadedProjectAssetDocument final {
    std::optional<TabAuthoringDocument> document{};
    Tina::AssetFormat::TargetPlatform targetPlatform =
        Tina::AssetFormat::TargetPlatform::WindowsX64;
};
struct TileNavigationLayers final {
    AssetFormat::TileMapLayerId solid = 0;
    AssetFormat::TileMapLayerId blockers = 0;
    bool operator==(const TileNavigationLayers&) const noexcept = default;
};

// Editing preferences travel with the tab, outside cooked content and undo.
struct TileLayerSession final {
    AssetFormat::TileMapLayerId active = 0;
    AssetFormat::TileMapObjectId selectedObject = 0;
    std::vector<AssetFormat::TileMapLayerId> locked{};
    TileNavigationLayers navigation{};
    // A single published grid is shared by all tabs. Equal map revisions
    // across tabs (or reopening a map) must not make another grid current.
    u64 navigationPublication = 0;
};

struct SuspendedTabAuthoringDocument final {
    Tina::Editor::EditorDocumentKey key{};
    TabAuthoringDocument document;
    // Catalog tabs start with authored references. A suspended blank document
    // must recover its unassigned binding when it becomes the owner again.
    bool usesPlaceholderBinding = false;
    TileLayerSession tileLayers{};
};

// Owner of every document save session (the two pinned workspace sessions plus
// the bounded per-tab sessions) and of the suspended per-tab authoring
// documents. Sessions are found by document key; the two workspace sessions
// are fixed and can only be replaced through workspaceSession() references.
class EditorDocumentSessionStore final {
  public:
    EditorDocumentSessionStore(WorkspaceSessionState world2DSession,
                               WorkspaceSessionState world3DSession) noexcept
        : world2DSession_(std::move(world2DSession)),
          world3DSession_(std::move(world3DSession))
    {
    }

    [[nodiscard]] WorkspaceSessionState& workspaceSession(WorkspaceMode mode) noexcept
    {
        return mode == WorkspaceMode::World2D ? world2DSession_ : world3DSession_;
    }
    [[nodiscard]] const WorkspaceSessionState& workspaceSession(WorkspaceMode mode) const noexcept
    {
        return mode == WorkspaceMode::World2D ? world2DSession_ : world3DSession_;
    }

    [[nodiscard]] WorkspaceSessionState* find(Tina::Editor::EditorDocumentKey key) noexcept
    {
        if (key == world2DSession_.key) {
            return &world2DSession_;
        }
        if (key == world3DSession_.key) {
            return &world3DSession_;
        }
        for (auto& slot : tabSessions_) {
            if (slot.has_value() && slot->key == key) {
                return &*slot;
            }
        }
        return nullptr;
    }
    [[nodiscard]] const WorkspaceSessionState* find(Tina::Editor::EditorDocumentKey key) const noexcept
    {
        return const_cast<EditorDocumentSessionStore*>(this)->find(key);
    }

    [[nodiscard]] Tina::Core::Status install(WorkspaceSessionState session)
    {
        if (find(session.key) != nullptr) {
            return Tina::Core::failure(
                Tina::Editor::EditorErrorCode::InvalidAuthoringOperation,
                "Editor document already owns a save session");
        }
        for (auto& slot : tabSessions_) {
            if (!slot.has_value()) {
                slot.emplace(std::move(session));
                return Tina::Core::success();
            }
        }
        return Tina::Core::failure(
            Tina::Editor::EditorErrorCode::DocumentTabCapacityExceeded,
            "Editor document save session capacity is exhausted");
    }

    void discard(Tina::Editor::EditorDocumentKey key) noexcept
    {
        for (auto& slot : tabSessions_) {
            if (slot.has_value() && slot->key == key) {
                slot.reset();
                return;
            }
        }
    }

    [[nodiscard]] bool pathOwnedByOtherSession(
        std::string_view path, Tina::Editor::EditorDocumentKey activeKey) const noexcept
    {
        const auto ownsPath = [path, activeKey](const WorkspaceSessionState& session) {
            return session.key != activeKey && session.documentPathUtf8 == path;
        };
        if (ownsPath(world2DSession_) || ownsPath(world3DSession_)) {
            return true;
        }
        return std::any_of(tabSessions_.begin(), tabSessions_.end(),
                           [&](const auto& slot) {
                               return slot.has_value() && ownsPath(*slot);
                           });
    }

    [[nodiscard]] SuspendedTabAuthoringDocument* findSuspended(
        Tina::Editor::EditorDocumentKey key) noexcept
    {
        for (auto& slot : suspendedDocuments_) {
            if (slot.has_value() && slot->key == key) {
                return &*slot;
            }
        }
        return nullptr;
    }
    [[nodiscard]] const SuspendedTabAuthoringDocument* findSuspended(
        Tina::Editor::EditorDocumentKey key) const noexcept
    {
        return const_cast<EditorDocumentSessionStore*>(this)->findSuspended(key);
    }

    [[nodiscard]] Tina::Core::Status storeSuspended(SuspendedTabAuthoringDocument suspended)
    {
        for (auto& slot : suspendedDocuments_) {
            if (!slot.has_value()) {
                try {
                    slot.emplace(std::move(suspended));
                } catch (const std::bad_alloc&) {
                    return Tina::Core::failure(
                        Tina::Core::CoreErrorCode::OutOfMemory,
                        "Editor authoring tab state allocation failed");
                }
                return Tina::Core::success();
            }
        }
        return Tina::Core::failure(
            Tina::Editor::EditorErrorCode::DocumentTabCapacityExceeded,
            "Editor authoring document state capacity is exhausted");
    }

    void discardSuspended(Tina::Editor::EditorDocumentKey key) noexcept
    {
        for (auto& slot : suspendedDocuments_) {
            if (slot.has_value() && slot->key == key) {
                slot.reset();
                return;
            }
        }
    }

    // All surviving owners are live again. TileMap and Animation also own
    // per-tab sessions, so discard only sessions whose tabs were closed.
    void retainLiveTabs(const Tina::Editor::EditorDocumentTabs& tabs) noexcept
    {
        for (auto& slot : suspendedDocuments_) {
            slot.reset();
        }
        for (auto& slot : tabSessions_) {
            if (slot && !tabs.find(slot->key)) {
                slot.reset();
            }
        }
    }

  private:
    WorkspaceSessionState world2DSession_{};
    WorkspaceSessionState world3DSession_{};
    std::array<std::optional<WorkspaceSessionState>, DocumentTabSlots> tabSessions_{};
    std::array<std::optional<SuspendedTabAuthoringDocument>, DocumentTabSlots>
        suspendedDocuments_{};
};
struct World3DPreviewBinding final {
    u32 stableNodeId = 0;
    Tina::Scene::EntityId entity{};
};
// Pose owner for one previewed SkinnedMesh3D node. A Prefab authors no clip, so the
// Editor holds the skeleton's own bind pose and composes it once at build time: the
// palette is then a constant this outlives every frame that borrows it.
struct World3DPreviewSkinnedPose final {
    Tina::Scene::EntityId entity{};
    std::vector<float> palette{};
};
struct PreviewAssetReference final {
    Tina::Core::AssetId assetId{};
    Tina::AssetFormat::AssetKind kind = Tina::AssetFormat::AssetKind::Invalid;

    friend bool operator==(const PreviewAssetReference&, const PreviewAssetReference&) = default;
};
[[nodiscard]] inline Tina::Core::Result<Tina::Editor::TileMapAuthoringDocument>
createInitialTileMap(bool useAutoDemoFixtures);
[[nodiscard]] inline Tina::Core::Result<Tina::Editor::SpriteAnimationAuthoringDocument>
createInitialSpriteAnimation(bool useAutoDemoFixtures);
[[nodiscard]] inline Tina::Core::Result<InitialAuthoringDocuments>
createAuthoringDocuments(const EditorLaunchOptions& options)
{
    const bool useAutoDemoFixtures = options.autoDemo;
    auto document = Tina::Editor::World2DAuthoringDocument::Create();
    if (!document) {
        return Tina::Core::failure(std::move(document.error()));
    }

    WorkspaceSessionState world2DSession{};
    WorkspaceSessionState world3DSession{};
    world2DSession.key = {
        .kind = Tina::Editor::EditorDocumentKind::World2D,
    };
    world3DSession.key = {
        .kind = Tina::Editor::EditorDocumentKind::World3D,
    };
    try {
        world2DSession.documentPathUtf8 = options.world2DDocumentPathUtf8;
        world3DSession.documentPathUtf8 = options.world3DDocumentPathUtf8;
    } catch (const std::bad_alloc&) {
        return Tina::Core::failure(Tina::Core::CoreErrorCode::OutOfMemory,
                                   "Tina Editor could not retain workspace document paths");
    }
    if (world2DSession.hasDocumentPath() && world3DSession.hasDocumentPath() &&
        world2DSession.documentPathUtf8 == world3DSession.documentPathUtf8) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::InvalidArgument,
            "World2D and World3D workspace paths must reference different files");
    }

    if (world2DSession.hasDocumentPath()) {
        auto status = Tina::Editor::loadWorld2DAuthoringDocument(
            world2DSession.documentPathUtf8, *document);
        if (status) {
            world2DSession.loadedFromPath = true;
            auto baseline = captureSavedBaseline(*document);
            if (!baseline) {
                return Tina::Core::failure(std::move(baseline.error()));
            }
            world2DSession.savedBaseline = std::move(*baseline);
        } else if (status.error().code != Tina::Core::CoreErrorCode::NotFound) {
            return Tina::Core::failure(std::move(status.error()));
        }
    }

    const std::array entities{
        Tina::AssetFormat::World2DEntityDesc{.stableEntityId = 1},
        Tina::AssetFormat::World2DEntityDesc{
            .stableEntityId = 2,
            .parentStableEntityId = 1,
            .nodeKind = Tina::AssetFormat::World2DNodeKind::Camera2D,
            .positionY = 4.0F,
            .camera = Tina::AssetFormat::World2DCameraDesc{
                .isometricViewHeightMeters = PreviewWorldHeight,
            },
        },
        Tina::AssetFormat::World2DEntityDesc{
            .stableEntityId = 3,
            .parentStableEntityId = 1,
            .nodeKind = Tina::AssetFormat::World2DNodeKind::Sprite2D,
            .sprite = Tina::AssetFormat::World2DSpriteDesc{
                .spriteId = editorAssetId(0x22U),
                .overrides = Tina::AssetFormat::World2DSpriteOverrideFlags::Size,
                .sizeX = 1.0F,
                .sizeY = 1.4F,
                .colorTransform = {.multiply = Tina::Core::ColorRgba::fromBytes(231, 182, 90)},
            },
        },
        Tina::AssetFormat::World2DEntityDesc{
            .stableEntityId = 6,
            .parentStableEntityId = 1,
            .nodeKind = Tina::AssetFormat::World2DNodeKind::PointLight2D,
            .positionX = 2.0F,
            .positionY = 2.0F,
            .pointLight = Tina::AssetFormat::World2DPointLightDesc{},
        },
        Tina::AssetFormat::World2DEntityDesc{
            .stableEntityId = 7,
            .parentStableEntityId = 1,
        },
        Tina::AssetFormat::World2DEntityDesc{
            .stableEntityId = 8,
            .parentStableEntityId = 1,
            .nodeKind = Tina::AssetFormat::World2DNodeKind::Marker2D,
            .positionX = -2.0F,
            .positionY = 1.0F,
        },
        Tina::AssetFormat::World2DEntityDesc{
            .stableEntityId = 9,
            .parentStableEntityId = 1,
            .nodeKind = Tina::AssetFormat::World2DNodeKind::ShadowOccluder2D,
            .positionY = -1.5F,
            .shadowOccluder = Tina::AssetFormat::World2DShadowOccluderDesc{},
        },
        Tina::AssetFormat::World2DEntityDesc{
            .stableEntityId = 10,
            .parentStableEntityId = 1,
            .nodeKind = Tina::AssetFormat::World2DNodeKind::AudioPlayer2D,
            .positionX = 2.5F,
            .resource = Tina::AssetFormat::World2DResourceNodeDesc{
                .assetId = editorAssetId(0x60U),
                .audioLoopMode = 1,
            },
        },
        Tina::AssetFormat::World2DEntityDesc{
            .stableEntityId = 11,
            .parentStableEntityId = 1,
            .nodeKind = Tina::AssetFormat::World2DNodeKind::AnimatedSprite2D,
            .positionX = -1.2F,
            .sprite = Tina::AssetFormat::World2DSpriteDesc{
                .spriteId = editorAssetId(0x22U),
                .overrides = Tina::AssetFormat::World2DSpriteOverrideFlags::Size,
                .sizeX = 1.0F,
                .sizeY = 1.0F,
            },
            .spriteAnimation = Tina::AssetFormat::World2DSpriteAnimationDesc{
                .clipId = editorAssetId(0x10U),
            },
        },
        Tina::AssetFormat::World2DEntityDesc{
            .stableEntityId = 12,
            .parentStableEntityId = 1,
            .nodeKind = Tina::AssetFormat::World2DNodeKind::TileMap2D,
            .positionX = -3.0F,
            .positionY = -2.0F,
            .resource = Tina::AssetFormat::World2DResourceNodeDesc{
                .assetId = editorAssetId(0x42U),
            },
        },
        Tina::AssetFormat::World2DEntityDesc{
            .stableEntityId = 13,
            .parentStableEntityId = 1,
            .nodeKind = Tina::AssetFormat::World2DNodeKind::FxEmitter2D,
            .positionX = 3.0F,
            .positionY = 1.0F,
            .resource = Tina::AssetFormat::World2DResourceNodeDesc{
                .assetId = editorAssetId(0x70U),
            },
        },
        Tina::AssetFormat::World2DEntityDesc{
            .stableEntityId = 14,
            .parentStableEntityId = 1,
            .nodeKind = Tina::AssetFormat::World2DNodeKind::StaticBody2D,
            .positionX = -2.5F,
            .positionY = -1.0F,
            .physicsBody = Tina::AssetFormat::World2DPhysicsBodyDesc{},
        },
        Tina::AssetFormat::World2DEntityDesc{
            .stableEntityId = 15,
            .parentStableEntityId = 14,
            .nodeKind = Tina::AssetFormat::World2DNodeKind::CollisionShape2D,
            .physicsShape = Tina::AssetFormat::World2DPhysicsShapeDesc{},
        },
        Tina::AssetFormat::World2DEntityDesc{
            .stableEntityId = 16,
            .parentStableEntityId = 1,
            .nodeKind = Tina::AssetFormat::World2DNodeKind::RigidBody2D,
            .positionX = 1.5F,
            .positionY = -1.0F,
            .physicsBody = Tina::AssetFormat::World2DPhysicsBodyDesc{},
        },
        Tina::AssetFormat::World2DEntityDesc{
            .stableEntityId = 17,
            .parentStableEntityId = 1,
            .nodeKind = Tina::AssetFormat::World2DNodeKind::CharacterBody2D,
            .positionY = -2.0F,
            .physicsBody = Tina::AssetFormat::World2DPhysicsBodyDesc{},
        },
        Tina::AssetFormat::World2DEntityDesc{
            .stableEntityId = 18,
            .parentStableEntityId = 1,
            .nodeKind = Tina::AssetFormat::World2DNodeKind::Area2D,
            .positionX = 3.0F,
            .positionY = -1.0F,
            .physicsBody = Tina::AssetFormat::World2DPhysicsBodyDesc{},
        },
        Tina::AssetFormat::World2DEntityDesc{
            .stableEntityId = 19,
            .parentStableEntityId = 1,
            .nodeKind = Tina::AssetFormat::World2DNodeKind::NavigationRegion2D,
            .positionX = -3.0F,
            .positionY = 1.0F,
            .resource = Tina::AssetFormat::World2DResourceNodeDesc{
                .assetId = editorAssetId(NavigationPreviewAssetMarker),
            },
        },
    };
    static_assert(entities.size() == InitialWorld2DAuthoringEntityCount);
    if (!world2DSession.loadedFromPath && useAutoDemoFixtures) {
        auto bytes = Tina::AssetFormat::writeWorld2DSnapshotBytes(
            Tina::AssetFormat::World2DSnapshotDesc{.entities = entities});
        if (!bytes) {
            return Tina::Core::failure(std::move(bytes.error()));
        }
        if (auto status = document->loadSnapshot(*bytes); !status) {
            return Tina::Core::failure(std::move(status.error()));
        }
    }

    auto world3D = Tina::Editor::World3DAuthoringDocument::Create();
    if (!world3D) {
        return Tina::Core::failure(std::move(world3D.error()));
    }
    if (world3DSession.hasDocumentPath()) {
        auto status = Tina::Editor::loadWorld3DAuthoringDocument(
            world3DSession.documentPathUtf8, *world3D);
        if (status) {
            world3DSession.loadedFromPath = true;
            auto baseline = captureSavedBaseline(*world3D);
            if (!baseline) {
                return Tina::Core::failure(std::move(baseline.error()));
            }
            world3DSession.savedBaseline = std::move(*baseline);
        } else if (status.error().code != Tina::Core::CoreErrorCode::NotFound) {
            return Tina::Core::failure(std::move(status.error()));
        }
    }
    const Tina::Core::AssetId meshId = editorAssetId(0x31U);
    const Tina::Core::AssetId materialId = editorAssetId(0x32U);
    const std::array nodes{
        Tina::AssetFormat::PrefabNodeDesc{.stableNodeId = 1},
        Tina::AssetFormat::PrefabNodeDesc{
            .stableNodeId = 2,
            .parentIndex = 0,
            .nodeKind = Tina::AssetFormat::PrefabNodeKind::Camera3D,
            .positionY = 2.25F,
            .positionZ = 8.0F,
            .rotationX = -0.130526192F,
            .rotationW = 0.991444861F,
            .camera = Tina::AssetFormat::PrefabCamera3DDesc{},
        },
        Tina::AssetFormat::PrefabNodeDesc{
            .stableNodeId = 3,
            .parentIndex = 0,
            .nodeKind = Tina::AssetFormat::PrefabNodeKind::Mesh3D,
            .positionZ = -1.0F,
            .scaleX = 1.15F,
            .scaleY = 1.15F,
            .scaleZ = 1.15F,
            .meshId = meshId,
            .materialId = materialId,
        },
        Tina::AssetFormat::PrefabNodeDesc{
            .stableNodeId = 6,
            .parentIndex = 0,
            .nodeKind = Tina::AssetFormat::PrefabNodeKind::Mesh3D,
            .positionX = -2.3F,
            .positionZ = -0.4F,
            .scaleX = 0.9F,
            .scaleY = 0.9F,
            .scaleZ = 0.9F,
            .meshId = meshId,
            .materialId = materialId,
        },
        Tina::AssetFormat::PrefabNodeDesc{
            .stableNodeId = 7,
            .parentIndex = 0,
            .nodeKind = Tina::AssetFormat::PrefabNodeKind::Mesh3D,
            .positionX = 2.3F,
            .positionZ = -1.6F,
            .scaleX = 0.8F,
            .scaleY = 0.8F,
            .scaleZ = 0.8F,
            .meshId = meshId,
            .materialId = materialId,
        },
    };
    if (!world3DSession.loadedFromPath && useAutoDemoFixtures) {
        auto prefabBytes = Tina::AssetFormat::writePrefabPayloadBytes({.nodes = nodes});
        if (!prefabBytes) {
            return Tina::Core::failure(std::move(prefabBytes.error()));
        }
        if (auto status = world3D->loadPayload(*prefabBytes); !status) {
            return Tina::Core::failure(std::move(status.error()));
        }
    }
    auto tileMap = createInitialTileMap(useAutoDemoFixtures);
    if (!tileMap) {
        return Tina::Core::failure(std::move(tileMap.error()));
    }
    auto spriteAnimation = createInitialSpriteAnimation(useAutoDemoFixtures);
    if (!spriteAnimation) {
        return Tina::Core::failure(std::move(spriteAnimation.error()));
    }
    Tina::AssetFormat::Fx2DPayloadDesc initialFx{};
    initialFx.spriteAssetId = editorAssetId(useAutoDemoFixtures ? 0x22U : 0x01U);
    initialFx.particle.capacity = 32;
    initialFx.particle.count = 8;
    initialFx.particle.positionOffsetMinX = -0.25F;
    initialFx.particle.positionOffsetMaxX = 0.25F;
    initialFx.particle.velocityMinY = 0.6F;
    initialFx.particle.velocityMaxY = 2.2F;
    initialFx.particle.lifetimeMinSeconds = 0.45F;
    initialFx.particle.lifetimeMaxSeconds = 0.9F;
    initialFx.trail.segmentCapacity = 16;
    initialFx.trail.segmentLifetimeSeconds = 0.35F;
    auto fx2D = Tina::Editor::Fx2DAuthoringDocument::Create(initialFx);
    if (!fx2D) {
        return Tina::Core::failure(std::move(fx2D.error()));
    }
    return InitialAuthoringDocuments{
        .world2D = std::move(*document),
        .world3D = std::move(*world3D),
        .tileMap = std::move(*tileMap),
        .spriteAnimation = std::move(*spriteAnimation),
        .fx2D = std::move(*fx2D),
        .world2DSession = std::move(world2DSession),
        .world3DSession = std::move(world3DSession),
    };
}
[[nodiscard]] inline Tina::Core::Result<Tina::Editor::TileMapAuthoringDocument>
createInitialTileMap(bool useAutoDemoFixtures)
try {
    std::vector<Tina::Editor::TileMapAuthoringLayer> initialTileMapLayers;
    if (useAutoDemoFixtures) {
        std::vector<Tina::Core::u16> leftChunkCells(16, 0U);
        leftChunkCells[0] = 1U;
        leftChunkCells[1] = 2U;
        leftChunkCells[2] = 1U;
        leftChunkCells[3] = 2U;
        leftChunkCells[4] = 3U;
        leftChunkCells[7] = 3U;
        std::vector<Tina::Core::u16> rightChunkCells(16, 0U);
        rightChunkCells[0] = 2U;
        rightChunkCells[1] = 1U;
        rightChunkCells[2] = 2U;
        rightChunkCells[3] = 1U;
        rightChunkCells[4] = 4U;
        rightChunkCells[7] = 4U;
        initialTileMapLayers = {
            Tina::Editor::TileMapAuthoringLayer{
                .stableLayerId = InitialTileMapLayerId,
                .kind = Tina::AssetFormat::TileMapLayerKind::Tile,
                .name = "Ground",
                .chunks = {
                    Tina::Editor::TileMapAuthoringChunk{
                        .chunkX = 0,
                        .chunkY = 0,
                        .cells = std::move(leftChunkCells),
                    },
                    Tina::Editor::TileMapAuthoringChunk{
                        .chunkX = 1,
                        .chunkY = 0,
                        .cells = std::move(rightChunkCells),
                    },
                },
            },
            Tina::Editor::TileMapAuthoringLayer{
                .stableLayerId = 2,
                .kind = Tina::AssetFormat::TileMapLayerKind::Object,
                .name = "Gameplay",
                .objects = {
                    Tina::Editor::TileMapAuthoringObject{
                        .stableObjectId = 1,
                        .kind = Tina::AssetFormat::TileMapObjectKind::Point,
                        .name = "Player Spawn",
                        .x = 1.5F,
                        .y = 1.5F,
                        .properties = {{.key = "archetype", .value = "player"}},
                    },
                    Tina::Editor::TileMapAuthoringObject{
                        .stableObjectId = 2,
                        .kind = Tina::AssetFormat::TileMapObjectKind::Rectangle,
                        .name = "Crate Spawn",
                        .x = 4.0F,
                        .y = 1.0F,
                        .width = 1.0F,
                        .height = 1.0F,
                        .properties = {{.key = "archetype", .value = "crate"}},
                    },
                },
            },
        };
    } else {
        initialTileMapLayers = {
            Tina::Editor::TileMapAuthoringLayer{
                .stableLayerId = InitialTileMapLayerId,
                .kind = Tina::AssetFormat::TileMapLayerKind::Tile,
                .name = "Ground",
            },
        };
    }
    return Tina::Editor::TileMapAuthoringDocument::Create(
        Tina::Editor::TileMapAuthoringDesc{
            .tileMapId = editorAssetId(0x42U),
            .tilesetId = useAutoDemoFixtures ? editorAssetId(0x41U) : UnassignedTilesetId,
            .widthCells = InitialTileMapWidthCells,
            .heightCells = InitialTileMapHeightCells,
            .cellSizeMeters = 1.0F,
            .chunkSizeCells = 4,
            .layers = std::move(initialTileMapLayers),
        },
        Tina::Editor::TileMapAuthoringDocumentConfig{
            .layerCapacity = TileMapAuthoringLayerCapacity,
            .objectCapacity = TileMapAuthoringObjectCapacity,
            .chunkCapacity = 128,
            .historyEntryCapacity = 16,
            .historyByteCapacity = 4U * 1024U * 1024U,
        });
} catch (const std::bad_alloc&) {
    return Tina::Core::failure(Tina::Core::CoreErrorCode::OutOfMemory,
                               "Initial TileMap allocation failed");
}
[[nodiscard]] inline Tina::Core::Result<Tina::Editor::SpriteAnimationAuthoringDocument>
createInitialSpriteAnimation(bool useAutoDemoFixtures)
try {
    std::vector<Tina::AssetFormat::SpriteAnimationFrameDesc> initialAnimationFrames;
    if (useAutoDemoFixtures) {
        initialAnimationFrames = {
            {.spriteId = editorAssetId(0x22U), .durationSeconds = 0.12F},
            {.spriteId = editorAssetId(0x23U), .durationSeconds = 0.12F},
            {.spriteId = editorAssetId(0x24U), .durationSeconds = 0.12F},
            {.spriteId = editorAssetId(0x25U), .durationSeconds = 0.18F},
        };
    } else {
        initialAnimationFrames = {
            {.spriteId = editorAssetId(0x01U), .durationSeconds = 0.1F},
        };
    }
    return Tina::Editor::SpriteAnimationAuthoringDocument::Create(
        Tina::Editor::SpriteAnimationAuthoringDesc{
            .clipId = editorAssetId(0x50U),
            .playbackMode = Tina::AssetFormat::SpriteAnimationPlaybackMode::Loop,
            .frames = std::move(initialAnimationFrames),
        },
        Tina::Editor::SpriteAnimationAuthoringDocumentConfig{
            .frameCapacity = 256,
            .historyEntryCapacity = 32,
            .historyByteCapacity = 512U * 1024U,
        });
} catch (const std::bad_alloc&) {
    return Tina::Core::failure(Tina::Core::CoreErrorCode::OutOfMemory,
                               "Initial SpriteAnimation allocation failed");
}
[[nodiscard]] std::string tilesetDisplayName(const Asset::CatalogSnapshot& catalog,
                                             Core::AssetId tileset, std::string_view atlasName);

[[nodiscard]] inline Tina::Core::Result<Tina::Editor::ProjectAssetBrowserModel>
createProjectAssetBrowser(
    const Tina::Asset::CatalogSnapshot& catalog,
    std::span<const Tina::Asset::SourceImportPipelineUnitOutput> sourceMappings = {},
    std::span<const EditorAssetMetadataRecord> metadata = {},
    std::string_view sourceRootUtf8 = {}, std::stop_token stop = {})
{
    try {
        if (stop.stop_requested()) return Core::failure(Asset::AssetErrorCode::SourceImportCancelled);
        std::optional<std::filesystem::path> physicalSourceRoot;
        if (!sourceRootUtf8.empty()) {
            const auto sourceRoot = std::filesystem::u8path(
                sourceRootUtf8.begin(), sourceRootUtf8.end());
            std::error_code canonicalError;
            auto resolvedSourceRoot = std::filesystem::weakly_canonical(
                sourceRoot, canonicalError);
            if (canonicalError) {
                Tina::Core::Error failure{
                    Tina::Core::CoreErrorCode::Io,
                    "Tina Editor could not resolve the Project Source root"};
                failure.setNativeCode(canonicalError.value());
                return Tina::Core::failure(std::move(failure));
            }
            physicalSourceRoot.emplace(std::move(resolvedSourceRoot));
        }

        struct SourcePresentation final {
            std::string_view pathUtf8;
            std::string name;
            std::string folder;
        };
        const u32 noSource = catalog.entryCount();
        std::vector<u32> sourceByEntry(sourceMappings.empty() ? 0U : catalog.entryCount(), noSource);
        std::vector<SourcePresentation> sources;
        for (const auto& mapping : sourceMappings) {
            if (stop.stop_requested()) return Core::failure(Asset::AssetErrorCode::SourceImportCancelled);
            u32 sourceIndex = noSource;
            for (const auto& output : mapping.outputs) {
                const auto index = catalog.find(output.assetId);
                if (!index || sourceByEntry[*index] != noSource) continue;
                if (sourceIndex == noSource) {
                    SourcePresentation source{.pathUtf8 = mapping.sourceUtf8Path};
                    const auto absolute = std::filesystem::u8path(
                        source.pathUtf8.begin(), source.pathUtf8.end());
                    source.name = pathToUtf8(absolute.filename());
                    if (physicalSourceRoot) {
                        // Resolve Windows aliases before deriving the Source-relative folder.
                        std::error_code canonicalError;
                        const auto physicalSource = std::filesystem::weakly_canonical(absolute, canonicalError);
                        if (canonicalError) {
                            Tina::Core::Error failure{Tina::Core::CoreErrorCode::Io,
                                "Tina Editor could not resolve an imported source path"};
                            failure.setNativeCode(canonicalError.value());
                            failure.addContext("source", source.pathUtf8);
                            return Tina::Core::failure(std::move(failure));
                        }
                        const auto relative = physicalSource.lexically_relative(*physicalSourceRoot);
                        if (!relative.empty() && relative != "." &&
                            !relative.has_root_path() && relative.parent_path() != ".") {
                            source.folder = pathToUtf8(relative.parent_path());
                        }
                    }
                    sourceIndex = static_cast<u32>(sources.size());
                    sources.push_back(std::move(source));
                }
                sourceByEntry[*index] = sourceIndex;
            }
        }
        std::vector<const EditorAssetMetadataRecord*> metadataByEntry(
            metadata.empty() ? 0U : catalog.entryCount(), nullptr);
        for (const auto& record : metadata) {
            if (const auto index = catalog.find(record.assetId); index && !metadataByEntry[*index]) {
                metadataByEntry[*index] = &record;
            }
        }

        std::vector<Tina::Editor::ProjectAssetDescriptor> assets;
        assets.reserve(catalog.entryCount());
        for (u32 index = 0; index < catalog.entryCount(); ++index) {
            if (stop.stop_requested()) return Core::failure(Asset::AssetErrorCode::SourceImportCancelled);
            const auto entry = catalog.entry(index);
            if (!entry) {
                return Tina::Core::failure(Tina::Core::CoreErrorCode::Internal,
                                           "Tina Editor Catalog entry disappeared");
            }
            std::string displayName{Tina::Editor::projectAssetKindLabel(entry->assetKind)};
            std::string sourcePathUtf8;
            std::string folderPathUtf8;
            if (!sourceByEntry.empty() && sourceByEntry[index] != noSource) {
                const auto& source = sources[sourceByEntry[index]];
                sourcePathUtf8 = source.pathUtf8;
                folderPathUtf8 = source.folder;
                if (!source.name.empty()) displayName = source.name;
                if (entry->assetKind == AssetFormat::AssetKind::Sprite &&
                    Detail::editorSourceImportUnitKindForPath(sourcePathUtf8).value_or(
                        Detail::EditorSourceImportUnitKind::CatalogRecipe) == Detail::EditorSourceImportUnitKind::Texture) {
                    displayName += Detail::sheetCellLabel(catalog, entry->assetId);
                }
            }
            const auto* assetMetadata = metadataByEntry.empty() ? nullptr : metadataByEntry[index];
            if (sourcePathUtf8.empty() && assetMetadata) {
                const auto& record = *assetMetadata;
                if (!record.displayName.empty()) displayName = record.displayName;
                folderPathUtf8 = record.folderPathUtf8;
            }
            std::vector<Tina::AssetFormat::AssetDependency> dependencies;
            dependencies.reserve(entry->dependencyCount);
            for (u32 dependencyIndex = 0;
                 dependencyIndex < entry->dependencyCount;
                 ++dependencyIndex) {
                const auto dependency = catalog.dependency(index, dependencyIndex);
                if (!dependency) {
                    return Tina::Core::failure(
                        Tina::Core::CoreErrorCode::Internal,
                        "Tina Editor Catalog dependency disappeared");
                }
                // A generated Tileset references the atlas but does not own its
                // source file. Borrow only its name, never its import actions.
                if (entry->assetKind == AssetFormat::AssetKind::Tileset && entry->dependencyCount == 1U &&
                    dependency->expectedKind == AssetFormat::AssetKind::Texture2D && sourcePathUtf8.empty() &&
                    (!assetMetadata || assetMetadata->displayName.empty())) {
                    const auto atlas = dependency->targetEntryIndex;
                    std::string_view atlasName;
                    if (!sourceByEntry.empty() && sourceByEntry[atlas] != noSource) {
                        atlasName = sources[sourceByEntry[atlas]].name;
                    } else if (!metadataByEntry.empty() && metadataByEntry[atlas]) {
                        atlasName = metadataByEntry[atlas]->displayName;
                    }
                    displayName = tilesetDisplayName(catalog, entry->assetId, atlasName);
                }
                dependencies.push_back(Tina::AssetFormat::AssetDependency{
                    .assetId = dependency->assetId,
                    .expectedKind = dependency->expectedKind,
                    .flags = dependency->flags,
                });
            }
            assets.push_back(Tina::Editor::ProjectAssetDescriptor{
                .assetId = entry->assetId,
                .assetKind = entry->assetKind,
                .assetTypeVersion = entry->assetTypeVersion,
                .dependencyCount = entry->dependencyCount,
                .cookedFileBytes = entry->cookedFileBytes,
                .displayName = std::move(displayName),
                .sourcePathUtf8 = std::move(sourcePathUtf8),
                .folderPathUtf8 = std::move(folderPathUtf8),
                .dependencies = std::move(dependencies),
            });
        }
        if (stop.stop_requested()) return Core::failure(Asset::AssetErrorCode::SourceImportCancelled);
        auto browser = Tina::Editor::ProjectAssetBrowserModel::Create(
            assets, Tina::Editor::ProjectAssetBrowserConfig{
                        .itemCapacity = (std::max)(Tina::Core::usize{4096},
                                                  assets.size()),
                        .dependencyCapacity = (std::max)(
                            Tina::Core::usize{16384},
                            static_cast<Tina::Core::usize>(catalog.dependencyCount())),
                    });
        if (!browser) {
            return Tina::Core::failure(std::move(browser.error()));
        }
        return std::move(*browser);
    } catch (const std::bad_alloc&) {
        return Tina::Core::failure(Tina::Core::CoreErrorCode::OutOfMemory,
                                   "Tina Editor Project browser allocation failed");
    }
}
[[nodiscard]] inline Tina::Core::Result<Tina::Editor::ProjectAssetBrowserModel>
createProjectAssetBrowser(const EditorAssetResources& resources)
{
    if (!resources.system.has_value() || resources.system->catalog() == nullptr) {
        return Tina::Core::failure(Tina::Core::CoreErrorCode::Internal,
                                   "Tina Editor Project browser requires an open Catalog");
    }
    return createProjectAssetBrowser(
        *resources.system->catalog(), resources.initialSourceImportUnitOutputs,
        resources.initialAssetMetadata,
        resources.initialProjectWorkspace.has_value()
            ? resources.initialProjectWorkspace->sourceRootUtf8()
            : std::string_view{});
}
[[nodiscard]] inline Tina::Core::Result<Tina::Editor::EditorDocumentTabs>
createEditorDocumentTabs(WorkspaceMode initialWorkspace)
{
    const std::array initialTabs{
        Tina::Editor::EditorDocumentTabDesc{
            .key = {.kind = Tina::Editor::EditorDocumentKind::World2D},
            .title = "World2D",
            .pinned = true,
        },
        Tina::Editor::EditorDocumentTabDesc{
            .key = {.kind = Tina::Editor::EditorDocumentKind::World3D},
            .title = "World3D",
            .pinned = true,
        },
        Tina::Editor::EditorDocumentTabDesc{
            .key = {.kind = Tina::Editor::EditorDocumentKind::TileMap2D,
                    .assetId = editorAssetId(0x42U)},
            .title = "TileMap",
            .pinned = true,
        },
        Tina::Editor::EditorDocumentTabDesc{
            .key = {.kind = Tina::Editor::EditorDocumentKind::SpriteAnimation2D,
                    .assetId = editorAssetId(0x50U)},
            .title = "Animation",
            .pinned = true,
        },
    };
    auto tabs = Tina::Editor::EditorDocumentTabs::Create(
        initialTabs, Tina::Editor::EditorDocumentTabsConfig{
                         .tabCapacity = DocumentTabSlots,
                         .titleByteCapacity = 96,
                     });
    if (!tabs) {
        return Tina::Core::failure(std::move(tabs.error()));
    }
    if (auto status = tabs->activate(initialWorkspace == WorkspaceMode::World2D ? 0U : 1U);
        !status) {
        return Tina::Core::failure(std::move(status.error()));
    }
    return tabs;
}
class EditorWorkspaceState final : public Tina::IGameState {
  public:
    EditorWorkspaceState(EditorLaunchOptions options, LifecycleCounters& counters,
                         Tina::Editor::World2DAuthoringDocument world2D,
                         Tina::Editor::World3DAuthoringDocument world3D,
                         Tina::Editor::TileMapAuthoringDocument tileMap,
                         Tina::Editor::SpriteAnimationAuthoringDocument spriteAnimation,
                         Tina::Editor::Fx2DAuthoringDocument fx2D,
                         WorkspaceSessionState world2DSession,
                         WorkspaceSessionState world3DSession,
                         Tina::Editor::ProjectAssetBrowserModel projectAssets,
                         Tina::Editor::EditorDocumentTabs documentTabs,
                         EditorAssetResources& assetResources)
        : options_(std::move(options)), counters_(counters), document_(std::move(world2D)),
          document3D_(std::move(world3D)), tileMapDocument_(std::move(tileMap)),
          spriteAnimationDocument_(std::move(spriteAnimation)),
          fx2DDocument_(std::move(fx2D)),
          workspaceMode_(options_.initialWorkspace),
          documentSessions_(std::move(world2DSession), std::move(world3DSession)),
          projectAssets_(std::move(projectAssets)),
          documentTabs_(std::move(documentTabs)), assetResources_(assetResources),
          sourceImportService_(makeWorkspaceSourceImportWorker())
    {
        activeProjectWorkspace_ = std::move(assetResources_.initialProjectWorkspace);
        assetMetadata_ = std::move(assetResources_.initialAssetMetadata);
        if (assetResources_.initialImportRecovered) ++counters_.sourceImportRecoveries;
        sourceImportUnitOutputs_ = std::move(assetResources_.initialSourceImportUnitOutputs);
        assetImportHistory_ = buildAssetImportHistory(sourceImportUnitOutputs_);
        sourceImportStartPending_ = options_.sourceImport.importOnStart;
        if (options_.sourceImport.intendedUnits.empty()) {
            sourceImportUnits_ = std::move(assetResources_.initialSourceImportUnits);
        } else {
            sourceImportUnits_.reserve(options_.sourceImport.intendedUnits.size());
            for (const auto& unit : options_.sourceImport.intendedUnits) {
                auto kind = Tina::EditorApp::Detail::EditorSourceImportUnitKind::CatalogRecipe;
                switch (unit.kind) {
                case Tina::EditorApp::Detail::EditorSourceImportLaunchUnitKind::CatalogRecipe:
                    kind = Tina::EditorApp::Detail::EditorSourceImportUnitKind::CatalogRecipe;
                    break;
                case Tina::EditorApp::Detail::EditorSourceImportLaunchUnitKind::Gltf:
                    kind = Tina::EditorApp::Detail::EditorSourceImportUnitKind::Gltf;
                    break;
                case Tina::EditorApp::Detail::EditorSourceImportLaunchUnitKind::Texture:
                    kind = Tina::EditorApp::Detail::EditorSourceImportUnitKind::Texture;
                    break;
                case Tina::EditorApp::Detail::EditorSourceImportLaunchUnitKind::Audio:
                    kind = Tina::EditorApp::Detail::EditorSourceImportUnitKind::Audio;
                    break;
                }
                sourceImportUnits_.push_back({
                    .kind = kind,
                    .sourcePathUtf8 = unit.pathUtf8,
                    .audioStorage = unit.audioStorage,
                    .texture = {.compression = kind == Detail::EditorSourceImportUnitKind::Texture
                        ? Asset::TextureImportCompression::Automatic : Asset::TextureImportCompression::Rgba8},
                });
            }
        }
        counters_.sourceImportIntendedUnits = sourceImportUnits_.size();
        if (const auto* tab = documentTabs_.tab(0); tab != nullptr) {
            world2DDocumentOwnerKey_ = tab->key;
        }
        if (const auto* tab = documentTabs_.tab(1); tab != nullptr) {
            world3DDocumentOwnerKey_ = tab->key;
        }
        if (const auto* tab = documentTabs_.tab(2); tab != nullptr) {
            tileMapDocumentOwnerKey_ = tab->key;
        }
        if (const auto* tab = documentTabs_.tab(3); tab != nullptr) {
            spriteAnimationDocumentOwnerKey_ = tab->key;
        }
    }
    Tina::Core::Status onEnter(Tina::GameStateEnterContext& context) override;

    // Shared retained-UI build context: one tree updater plus the fixed Editor
    // typography set, threaded through the per-region build methods below.
    struct UiBuildContext final {
        Tina::PrimaryWindowUITreeUpdater& tree;
        UI::UITheme productTheme{};
        UI::UITextStyle titleText{};
        UI::UITextStyle sectionText{};
        UI::UITextStyle bodyText{};
        UI::UITextStyle compactText{};
        UI::UITextStyle secondaryText{};
        UI::UITextStyle accentText{};

        [[nodiscard]] Tina::Core::Result<UI::UINodeId> createSurface(
            UI::UINodeId parent, UI::UILayoutStyle layout,
            UI::UISurfaceVariant variant);
        [[nodiscard]] Tina::Core::Result<UI::UINodeId> createPanel(
            UI::UINodeId parent, UI::UILayoutStyle layout);
        [[nodiscard]] Tina::Core::Result<UI::UINodeId> createLabel(
            UI::UINodeId parent, std::string_view text, UI::UILayoutStyle layout,
            const UI::UITextStyle& style);
        [[nodiscard]] Tina::Core::Result<UI::UINodeId> createBadge(
            UI::UINodeId parent, std::string_view text, UI::UILayoutStyle layout,
            UI::UIBadgeTone tone = UI::UIBadgeTone::Neutral);
        [[nodiscard]] Tina::Core::Result<UI::UINodeId> createButton(
            UI::UINodeId parent, std::string_view text, UI::UILayoutStyle layout,
            bool enabled = true,
            UI::UIStyleRoleId role = UI::UIStyleRoleId::ButtonTonal);
        [[nodiscard]] Tina::Core::Result<UI::UINodeId> createSegmentedButton(
            UI::UINodeId parent, std::string_view text, UI::UILayoutStyle layout,
            bool enabled = true);
        [[nodiscard]] Tina::Core::Result<UI::UINodeId> createIconButton(
            UI::UINodeId parent, EditorIcon icon, std::string_view accessibleName,
            UI::UILayoutStyle layout = {}, bool enabled = true,
            UI::UIButtonVariant variant = UI::UIButtonVariant::Text);
        [[nodiscard]] Tina::Core::Result<UI::UINodeId> createIconToggleButton(
            UI::UINodeId parent, EditorIcon icon, std::string_view accessibleName,
            UI::UILayoutStyle layout = {}, bool enabled = true);
        [[nodiscard]] Tina::Core::Result<UI::UINodeId> createTextEdit(
            UI::UINodeId parent, std::string_view text, UI::UILayoutStyle layout,
            bool enabled);
    };

    [[nodiscard]] Tina::Core::Status buildCommandBarUi(UiBuildContext& ui, UI::UINodeId parent);
    [[nodiscard]] Tina::Core::Status buildDocumentTabsUi(UiBuildContext& ui, UI::UINodeId parent);
    [[nodiscard]] Tina::Core::Status buildMenuOverlaysUi(
        UiBuildContext& ui, UI::UINodeId parent);
    [[nodiscard]] Tina::Core::Status buildWorkspaceUi(UiBuildContext& ui, UI::UINodeId parent);
    [[nodiscard]] Tina::Core::Status buildLeftDockUi(
        UiBuildContext& ui, UI::UINodeId parent, UI::UINodeId& leftDock);
    [[nodiscard]] Tina::Core::Status buildViewportUi(
        UiBuildContext& ui, UI::UINodeId parent, UI::UINodeId& viewport);
    [[nodiscard]] Tina::Core::Status buildInspectorUi(
        UiBuildContext& ui, UI::UINodeId parent, UI::UINodeId& inspector);
    [[nodiscard]] Core::Status buildAssetTools(UiBuildContext& ui, UI::UINodeId parent);
    [[nodiscard]] Core::Status buildSpriteRegion(UiBuildContext& ui, UI::UINodeId parent);
    [[nodiscard]] Core::Status bindInspectorTool(UiBuildContext& ui, UI::UINodeId parent,
        UI::UINodeId& button, std::string_view text, InspectorToolAction action);
    [[nodiscard]] Core::Status bindInspectorDrag(UiBuildContext& ui, UI::UINodeId node, Core::usize index);
    [[nodiscard]] InspectorTarget inspectorTarget() const noexcept;
    [[nodiscard]] InspectorTarget inspectorReferenceTarget() const noexcept;
    [[nodiscard]] Core::Status revealInspectorNode(PrimaryWindowUITreeUpdater& tree, u32 stableId);
    [[nodiscard]] Core::Status reimportProjectAsset(Core::AssetId asset, bool changeStorage);
    void routeInspectorDrag(UI::UIRoutedPointerEvent& event, Core::usize index) noexcept;
    [[nodiscard]] Core::Status processInspectorTools(PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Core::Status refreshAssetTools(PrimaryWindowUITreeUpdater& tree,
        const Editor::ProjectAssetDescriptor* asset);
    [[nodiscard]] Core::Status processAssetTool(PrimaryWindowUITreeUpdater& tree,
        InspectorToolRequest request, std::optional<Core::u64> activatedKey);
    [[nodiscard]] Core::Status revealProjectAsset(PrimaryWindowUITreeUpdater& tree,
        Core::AssetId id, std::string_view feedback);
    [[nodiscard]] Core::Status refreshSpriteRegion(PrimaryWindowUITreeUpdater& tree,
        const AssetFormat::World2DSpriteDesc& sprite, bool single, bool editable);
    [[nodiscard]] Core::Status paintSpriteRegion(PrimaryWindowUITreeUpdater& tree, SpriteRegion region);
    [[nodiscard]] Core::Status processInspectorDrag(PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Core::Status commitSpriteRegion(PrimaryWindowUITreeUpdater& tree,
        SpriteRegion value, bool pivot);
    [[nodiscard]] Tina::Core::Status buildTimelineUi(
        UiBuildContext& ui, UI::UINodeId parent, UI::UINodeId& timeline);
    [[nodiscard]] Tina::Core::Status buildOutputPanelUi(
        UiBuildContext& ui, UI::UINodeId parent, UI::UINodeId& outputPanel);
    [[nodiscard]] Tina::Core::Status buildHistoryPanelUi(
        UiBuildContext& ui, UI::UINodeId parent, UI::UINodeId& historyPanel);
    [[nodiscard]] Tina::Core::Status buildLayoutDebuggerUi(
        UiBuildContext& ui, UI::UINodeId parent, UI::UINodeId& layoutPanel);
    [[nodiscard]] Tina::Core::Status buildStatusBarUi(UiBuildContext& ui, UI::UINodeId parent);
    [[nodiscard]] Tina::Core::Status prepareWorld2DViewport();
    [[nodiscard]] Tina::Core::Status buildPerformancePanelUi(UiBuildContext& ui);
    [[nodiscard]] Tina::Core::Status refreshPerformancePanelUi(
        Tina::UIUpdateContext& context, Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status buildDirtyCloseModalUi(UiBuildContext& ui, UI::UINodeId parent);
    [[nodiscard]] Tina::Core::Status buildAutosaveRestoreModalUi(
        UiBuildContext& ui, UI::UINodeId parent);
    [[nodiscard]] Tina::Core::Status buildSceneAddModalUi(
        UiBuildContext& ui, UI::UINodeId parent);
    [[nodiscard]] Tina::Core::Status buildSpriteAssetPickerUi(
        UiBuildContext& ui, UI::UINodeId parent);
    [[nodiscard]] Tina::Core::Status buildSceneDeleteDialogUi(
        UiBuildContext& ui, UI::UINodeId parent);
    [[nodiscard]] Tina::Core::Status buildProjectAssetRemoveDialogUi(
        UiBuildContext& ui, UI::UINodeId parent);
    [[nodiscard]] Core::Status buildTileSolidsDialogUi(UiBuildContext& ui, UI::UINodeId parent);
    [[nodiscard]] Tina::Core::Status buildProjectAssetRenameDialogUi(
        UiBuildContext& ui, UI::UINodeId parent);
    [[nodiscard]] Tina::Core::Status buildProjectAssetFolderDialogUi(
        UiBuildContext& ui, UI::UINodeId parent);
    [[nodiscard]] Tina::Core::Status buildCommandPaletteUi(
        UiBuildContext& ui, UI::UINodeId parent);
    [[nodiscard]] Tina::Core::Status buildAboutDialogUi(
        UiBuildContext& ui, UI::UINodeId parent);
    [[nodiscard]] Tina::Core::Status buildPreferencesDialogUi(
        UiBuildContext& ui, UI::UINodeId parent);
    [[nodiscard]] Tina::Core::Status buildFileDropFeedbackUi(
        UiBuildContext& ui, UI::UINodeId parent);
    [[nodiscard]] Tina::Core::Status buildSnackbarUi(
        UiBuildContext& ui, UI::UINodeId parent);
    [[nodiscard]] Tina::Core::Status registerUiCallbacks(
        UiBuildContext& ui, UI::UINodeId rootNode);

    void onExit(Tina::GameStateExitContext& context) noexcept override;
    [[nodiscard]] Tina::GameStatePolicy initialPolicy() const noexcept override;
    Tina::Core::Status updateFrame(Tina::FrameUpdateContext& context) override;
    Tina::Core::Status extractRenderScene(Tina::RenderSceneExtractionContext& context) const override;
    Tina::Core::Status updateUI(Tina::UIUpdateContext& context) override;
  private:
    void resetViewportInteractionState() noexcept;
    [[nodiscard]] Tina::Core::Status processEditorShortcuts(
        const Tina::FrameActionSnapshot& actions);
    [[nodiscard]] Tina::Core::Status processPendingInspectorSectionUpdates(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status processPendingSearchClear(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status synchronizeSearchClearButtons(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status updateHierarchySearch(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status selectAndRevealHierarchyItem(
        Tina::PrimaryWindowUITreeUpdater& tree, u64 index);
    [[nodiscard]] Tina::Core::Status updateProjectAssetSearch(
        Tina::PrimaryWindowUITreeUpdater& tree);
    void resetProjectAssetInteraction() noexcept;
    [[nodiscard]] Tina::Core::Status updateSceneAddSearch(
        Tina::PrimaryWindowUITreeUpdater& tree);
    void requestHierarchyRename(u32 stableId) noexcept;
    [[nodiscard]] Tina::Core::Status processPendingHierarchyRename(
        Tina::PrimaryWindowUITreeUpdater& tree, const Tina::UIUpdateContext& context);
    [[nodiscard]] Tina::Core::Status processPendingHierarchyDrop(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status processPendingProjectAssetDrop(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status refreshHierarchyRenameLayout(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status refreshHierarchyContextMenuUi(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status refreshHierarchyDropIndicator(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status hideHierarchyRename(
        Tina::PrimaryWindowUITreeUpdater& tree, bool restoreTreeFocus = false);
    [[nodiscard]] Tina::Core::Status applyHierarchyRename(
        Tina::PrimaryWindowUITreeUpdater& tree, const EditorHierarchyRow& row);
    [[nodiscard]] std::optional<u32> hierarchyStableIdAtPosition(
        UI::UILogicalPoint position) const noexcept;
    [[nodiscard]] std::optional<HierarchyDropRequest>
    hierarchyDropRequestAtPosition(UI::UILogicalPoint position) const noexcept;
    struct ProjectAssetPointerSample final {
        UI::UIPointerInputEvent input{};
        UI::UINodeId pressedItem{};
        Core::MonotonicTimePoint pressedAt{};
        bool dragging = false;
    };
    struct ProjectAssetPointerCapture final {
        Platform::PointerId pointer{};
        UI::UILogicalPoint start{};
        bool dragging = false;
    };
    [[nodiscard]] Core::Result<Core::AssetId> projectAssetAtPosition(
        PrimaryWindowUITreeUpdater& tree, UI::UILogicalPoint position,
        UI::UINodeId pressedItem = {}) const;
    [[nodiscard]] std::optional<u32> viewportStableIdAtPosition(
        UI::UILogicalPoint position) const noexcept;
    void handleHierarchyPointerDown(UI::UIRoutedPointerEvent& event) noexcept;
    void handleHierarchyPointerMove(UI::UIRoutedPointerEvent& event) noexcept;
    void handleHierarchyPointerUp(UI::UIRoutedPointerEvent& event) noexcept;
    void handleHierarchyPointerCancel(UI::UIRoutedPointerEvent& event) noexcept;
    void routeProjectAssetPointer(UI::UIRoutedPointerEvent& event) noexcept;
    [[nodiscard]] Core::Status processProjectAssetPointerInput(PrimaryWindowUITreeUpdater& tree);
    void updateProjectAssetDrag(UI::UILogicalPoint position);
    void finishProjectAssetDrag(UI::UILogicalPoint position);
    void clearProjectAssetDrag() noexcept;
    void setFileDropFeedback(
        FileDropFeedbackState state, std::string_view message) noexcept;
    void enqueueFileDrop(const Tina::Platform::FileDropEvent& drop) noexcept;
    [[nodiscard]] Tina::Core::Status refreshFileDropFeedbackUi(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Core::Status stageUndoableFeedback();
    [[nodiscard]] bool snackbarUndoAvailable(u64 token) const noexcept;
    void requestSnackbarUndo() noexcept;
    [[nodiscard]] Tina::Core::Status updateSnackbarUi(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status processPendingMenuToggle(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status refreshMainMenuUi(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status refreshUndoHistoryUi(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status processHistoryListSelection(
        Tina::PrimaryWindowUITreeUpdater& tree);
    void stageActiveDocumentHistoryLabel(std::string_view label) noexcept;
    void clearPendingHistoryLabels() noexcept;
    [[nodiscard]] Tina::Core::usize activeHistoryEntryCount() const noexcept;
    [[nodiscard]] std::string_view activeHistoryLabelAt(
        Tina::Core::usize index) const noexcept;
    [[nodiscard]] Tina::Core::Status jumpActiveDocumentHistory(
        Tina::Core::usize targetIndex);
    [[nodiscard]] Tina::Core::Status refreshOutputAndStatusUi(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status refreshLayoutDebuggerUi(
        Tina::UIUpdateContext& context,
        Tina::PrimaryWindowUITreeUpdater& tree);
    bool queueEditorCommand(EditorCommand command, std::optional<Core::AssetId> assetId = {}) noexcept;
    [[nodiscard]] bool commandPending(EditorCommand command) const noexcept
    {
        return pendingEditorCommand_ && pendingEditorCommand_->command == command;
    }
    void updateSearchConfirmation(EditorCommand command, EditorPickerUpdate update) noexcept;
    void queueViewportToolMode(ViewportToolMode mode) noexcept;
    [[nodiscard]] bool tileMapEditingContext() const noexcept;
    [[nodiscard]] bool tilesetUnassigned() const noexcept {
        return tileMapFromBlank_ && tileMapDocument_.tilesetId() == UnassignedTilesetId;
    }
    [[nodiscard]] bool tilePaletteReady() const noexcept;
    [[nodiscard]] Core::Status refreshTilesetUi(PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Core::Status bindTileset(PrimaryWindowUITreeUpdater& tree, Core::AssetId source);
    [[nodiscard]] Core::Status checkLocalTileset(Core::AssetId id) const;
    [[nodiscard]] Core::Status showTileSolids(PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Core::Status updateTileSolids(PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Core::Status toggleTileSolid(PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Core::Status refreshTileSolids(PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Core::Status closeTileSolids(PrimaryWindowUITreeUpdater& tree, bool apply);
    [[nodiscard]] Core::Status publishTileSolids();
    [[nodiscard]] bool tileSolidsCurrent() const noexcept;
    [[nodiscard]] std::string_view tilesetRemovalBlocker(Core::AssetId id) const noexcept;
    [[nodiscard]] Core::Status removeSlicedTileset(Core::AssetId id, u64 catalog);
    [[nodiscard]] bool playSessionActive() const noexcept;
    [[nodiscard]] bool authoringEnabled() const noexcept;
    [[nodiscard]] bool workspaceShortcutsBlocked() const noexcept;
    [[nodiscard]] bool playStartReady() const noexcept;
    [[nodiscard]] UI::UIVirtualGridViewDataSource tilePaletteDataSource() const noexcept;
    [[nodiscard]] Tina::Core::Status syncTilePalette(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] std::optional<u32> tilePaletteIndex(Core::u16 localId) const noexcept;
    static u64 tilePaletteItemCount(const void* state) noexcept;
    static bool resolveTilePaletteItem(const void* state, u64 logicalIndex,
                                       UI::UIVirtualGridViewItemDescriptor& output) noexcept;
    [[nodiscard]] bool sceneDocumentActive() const noexcept;
    [[nodiscard]] bool fxEditingContext() const noexcept;
    [[nodiscard]] static std::string_view
    animationModeLabel(Tina::AssetFormat::SpriteAnimationPlaybackMode mode) noexcept;
    [[nodiscard]] Tina::Core::Status applyAnimationPreviewFrame(u32 frameIndex);
    [[nodiscard]] Tina::Core::Status rebuildAnimationAnimator();
    [[nodiscard]] Tina::Core::Result<Tina::AssetFormat::SpriteAnimationEventDesc>
    readAnimationEventInput(Tina::PrimaryWindowUITreeUpdater& tree) const;
    void handleAnimationTimelinePointerMove(
        UI::UIRoutedPointerEvent& event) noexcept;
    [[nodiscard]] Tina::Core::Status processPendingAnimationFrameSelection(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status refreshAnimationTimelineUi(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status
    registerViewportPointerListeners(Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] static Tina::Editor::EditorViewportNavigationConfig
    viewportNavigationConfig() noexcept;
    [[nodiscard]] Tina::Core::Status ensureViewportNavigation();
    [[nodiscard]] static Tina::Math::Quaternion viewportOrbitRotation(
        float yawRadians, float pitchRadians) noexcept;
    void syncViewportZoomFromNavigation() noexcept;
    void persistViewportNavigationState() noexcept;
    [[nodiscard]] Tina::Core::Status applyViewportNavigationToPreview();
    [[nodiscard]] Tina::Core::Status initializeOrApplyViewportNavigation();
    // When Camera Preview is on and a Camera2D is selected, jump the 2D
    // navigation session to that camera's center and view height. Leaving
    // look-through restores the previous editor pan/zoom.
    [[nodiscard]] Tina::Core::Status applyCameraPreviewNavigation();
    [[nodiscard]] u32 cameraPreviewTargetStableId() const noexcept;
    [[nodiscard]] Tina::Core::Status syncCameraPreviewToSelection();
    [[nodiscard]] Tina::Core::Status focusViewportOnSelection();
    [[nodiscard]] bool queueViewportNavigationInput(
        Tina::Editor::EditorViewportNavigationInput input) noexcept;
    [[nodiscard]] Tina::Core::Status frameViewportContents();
    [[nodiscard]] Tina::Core::Status processViewportNavigation();
    [[nodiscard]] bool queueAutomaticViewportNavigation() noexcept;
    [[nodiscard]] bool prepareAutomaticViewportGizmo(
        Tina::Editor::EditorTransformGizmoMode mode) noexcept;
    [[nodiscard]] std::optional<UI::UILogicalPoint>
    automaticViewportGizmoPoint(float fraction) const noexcept;
    [[nodiscard]] bool prepareAutomaticViewportMarquee(
        Tina::Editor::EditorMarqueeSelectionMode mode) noexcept;
    [[nodiscard]] bool beginViewportGizmo(Tina::Platform::PointerId pointer,
                                          UI::UILogicalPoint position) noexcept;
    [[nodiscard]] bool updateViewportGizmo(Tina::Platform::PointerId pointer,
                                           UI::UILogicalPoint position) noexcept;
    [[nodiscard]] bool requestViewportGizmoCommit(Tina::Platform::PointerId pointer,
                                                  UI::UILogicalPoint position) noexcept;
    [[nodiscard]] bool beginViewportNavigation(
        Tina::Platform::PointerId pointer,
        Tina::Platform::PointerButton button) noexcept;
    [[nodiscard]] bool updateViewportNavigation(
        const UI::UIPointerInputEvent& input) noexcept;
    [[nodiscard]] bool beginViewportMarquee(
        Tina::Platform::PointerId pointer,
        UI::UILogicalPoint position) noexcept;
    [[nodiscard]] bool updateViewportMarquee(
        Tina::Platform::PointerId pointer,
        UI::UILogicalPoint position) noexcept;
    // Maps a window-logical point to an authored cell. nullopt when the point is
    // outside the viewport or off the map, which is what stops a drag that leaves
    // the canvas from painting a clamped edge cell.
    [[nodiscard]] std::optional<Tina::Editor::TileMapAuthoringCellEdit>
    viewportTileCellAtPosition(UI::UILogicalPoint position) const noexcept;
    [[nodiscard]] bool beginViewportTileStroke(
        Tina::Platform::PointerId pointer,
        UI::UILogicalPoint position, bool forceSelection) noexcept;
    [[nodiscard]] bool updateViewportTileStroke(
        const UI::UIPointerInputEvent& input,
        const std::optional<Tina::Editor::TileMapAuthoringCellEdit>& cell) noexcept;
    void appendViewportTileStrokeCell(Tina::Core::u32 x, Tina::Core::u32 y) noexcept;
    [[nodiscard]] std::optional<TileRegion> tileRegionTarget() const noexcept;
    [[nodiscard]] Core::Result<std::vector<Core::u16>> readTileRegion(TileRegion region) const;
    [[nodiscard]] Core::Status processTileRegionAction(Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Core::Status commitTileRegion(Tina::PrimaryWindowUITreeUpdater& tree,
                                                TileRegion target, std::span<const Core::u16> cells,
                                                std::optional<TileRegion> source = std::nullopt);
    [[nodiscard]] Tina::Core::Status processViewportTileStroke(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status updateViewportTileCursorVisual(
        Tina::PrimaryWindowUITreeUpdater& tree);
    // An empty cell still consumes Alt+click, leaving the current brush intact.
    [[nodiscard]] bool pickViewportTileUnderCursor(
        UI::UILogicalPoint position) noexcept;
    [[nodiscard]] Tina::Core::u16 authoredTileAt(Tina::Core::u32 x,
                                                 Tina::Core::u32 y) const noexcept;
    void handleViewportPointerDown(UI::UIRoutedPointerEvent& event) noexcept;
    void handleViewportPointerMove(UI::UIRoutedPointerEvent& event) noexcept;
    void handleViewportPointerUp(UI::UIRoutedPointerEvent& event) noexcept;
    void handleViewportPointerCancel(UI::UIRoutedPointerEvent& event) noexcept;
    void handleViewportPointerWheel(UI::UIRoutedPointerEvent& event) noexcept;
    [[nodiscard]] Tina::Scene::EntityId findPreviewEntity(u32 stableEntityId) const noexcept;
    [[nodiscard]] u32 stableIdForPreviewEntity(
        Tina::Scene::EntityId entity) const noexcept;
    [[nodiscard]] bool viewportSelectionContains(u64 stableId) const noexcept;
    [[nodiscard]] bool previewEntityHasAncestorInSelection(
        Tina::Scene::EntityId entity,
        std::span<const u64> selection) const noexcept;
    [[nodiscard]] bool previewEntityHasSelectedAncestor(
        Tina::Scene::EntityId entity) const noexcept;
    [[nodiscard]] Tina::Core::usize viewportTransformTargetCount(
        std::span<const u64> selection) const noexcept;
    [[nodiscard]] Tina::Math::Vec3 viewportSelectionPivot() const noexcept;
    [[nodiscard]] Tina::Core::Status captureViewportTransformTargets(
        ViewportTransformTransaction& transaction);
    [[nodiscard]] static Tina::Core::Result<Tina::Scene::WorldTransform>
    applyViewportWorldTransformDelta(
        const Tina::Scene::WorldTransform& baseline,
        Tina::Math::Vec3 pivot,
        const Tina::Editor::EditorTransformGizmoDelta& delta,
        Tina::Math::Quaternion localBasis) noexcept;
    [[nodiscard]] static bool viewportTransformNearlyEqual(float left,
                                                           float right) noexcept;
    [[nodiscard]] static bool viewportWorldTransformsEquivalent(
        Tina::Scene::WorldTransform left,
        Tina::Scene::WorldTransform right) noexcept;
    [[nodiscard]] Tina::Core::Result<Tina::Scene::LocalTransform>
    localTransformFromWorld(Tina::Scene::EntityId entity,
                            Tina::Scene::WorldTransform world) const;
    [[nodiscard]] bool viewportGizmoContextMatches() const noexcept;
    [[nodiscard]] static bool viewportTransformDeltaIsIdentity(
        const Tina::Editor::EditorTransformGizmoDelta& delta) noexcept;
    [[nodiscard]] Tina::Core::Status
    finishViewportGizmoWithoutCommit(Tina::PrimaryWindowUITreeUpdater& tree, bool rejected,
                                     std::string_view feedback);
    [[nodiscard]] Tina::Core::Status
    commitViewportGizmoTransform(const ViewportTransformTransaction& transaction);
    [[nodiscard]] Tina::Core::Status
    processViewportGizmo(Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status
    refreshViewportToolUi(Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status
    refreshViewportSnapTooltip(Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] const Tina::Scene::World2DEntityBinding*
    findPreviewBinding(UI::UITreeViewItemKey hierarchyKey) const noexcept;
    [[nodiscard]] Tina::Core::Status
    extractWorld3DViewport(Tina::RenderSceneExtractionContext& context) const;
    [[nodiscard]] static Tina::Core::Result<Tina::Render::FrameResourceRef>
    resolvePreviewSprite(void* userData, Tina::Asset::AssetHandle asset,
                         Tina::Render::FrameResourceSink& sink) noexcept;
    [[nodiscard]] static Tina::Core::Result<Tina::Render::FrameResourceRef>
    resolvePreviewTexture(void* userData, Tina::Asset::AssetHandle asset,
                          Tina::Render::FrameResourceSink& sink) noexcept;
    [[nodiscard]] static Tina::Core::Result<Tina::Render::FrameResourceRef>
    resolvePreviewTileset(void* userData, Tina::Asset::AssetHandle asset,
                          Tina::Render::FrameResourceSink& sink) noexcept;
    [[nodiscard]] static Tina::Core::Result<Tina::Render::FrameResourceRef>
    resolvePreviewMesh(void* userData, Tina::Asset::AssetHandle asset,
                       Tina::Render::FrameResourceSink& sink) noexcept;
    [[nodiscard]] static Tina::Core::Result<Tina::Render::FrameResourceRef>
    resolvePreviewSkinnedMesh(void* userData, Tina::Asset::AssetHandle asset,
                               Tina::Render::FrameResourceSink& sink) noexcept;
    [[nodiscard]] static Tina::Core::Result<Tina::Render::FrameResourceRef>
    resolvePreviewMaterial(void* userData, Tina::Asset::AssetHandle asset,
                           Tina::Render::FrameResourceSink& sink) noexcept;
    // Keyed on the Shader handle a component names. Both must be published together:
    // a program without its uniform slot fails closed at submit.
    [[nodiscard]] static Tina::Core::Result<Tina::Render::FrameResourceRef>
    resolvePreviewShader(void* userData, Tina::Asset::AssetHandle asset,
                         Tina::Render::FrameResourceSink& sink) noexcept;
    [[nodiscard]] static Tina::Core::Result<Tina::Render::FrameResourceRef>
    resolvePreviewShaderUniforms(void* userData, Tina::Asset::AssetHandle asset,
                                 Tina::Render::FrameResourceSink& sink) noexcept;
    // Keyed on the *mesh* handle: only the mesh's cooked dependencies name the fragment
    // stage it defaults to. A mesh naming none resolves empty; a mesh naming one that is
    // not bound fails, because two empties would silently mean "engine fragment".
    [[nodiscard]] static Tina::Core::Result<Tina::Render::FrameResourceRef>
    resolvePreviewMeshDefaultShader(void* userData, Tina::Asset::AssetHandle asset,
                                    Tina::Render::FrameResourceSink& sink) noexcept;
    [[nodiscard]] static Tina::Core::Result<Tina::Render::FrameResourceRef>
    resolvePreviewMeshDefaultShaderUniforms(void* userData, Tina::Asset::AssetHandle asset,
                                            Tina::Render::FrameResourceSink& sink) noexcept;
    // Shared by both mesh-default resolvers so the pair cannot disagree on which Shader
    // a cooked mesh names. Returns an empty handle when the mesh names none.
    [[nodiscard]] Tina::Core::Result<Tina::Asset::AssetHandle>
    previewMeshDefaultShaderAsset(Tina::Asset::AssetHandle mesh) const noexcept;
    [[nodiscard]] static std::span<const float> resolvePreviewSkinnedPose(
        void* userData, Tina::Scene::EntityId entity) noexcept;
    [[nodiscard]] ViewportProjectedPoint projectViewportWorldPoint(
        Tina::Math::Vec3 worldPoint) const noexcept;
    [[nodiscard]] static UI::UIStraightSrgba8Color viewportGizmoColor(
        Tina::Editor::EditorTransformGizmoHandle handle,
        bool highlighted) noexcept;
    [[nodiscard]] Tina::Core::Status collapseViewportGizmoVisuals(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status materializeViewportGizmoVisuals(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status updateViewportTransformGizmo(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status updateViewportMarqueeVisual(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status updateViewportPreselectionVisual(
        Tina::PrimaryWindowUITreeUpdater& tree);
    // Draws every CollisionShape2D outline in the active World2D document. The
    // shape payload is not a transform, so the gizmo cannot show it; without an
    // outline a user editing half extents or radius has no feedback at all and
    // reasonably assumes dragging the node already resizes the shape.
    [[nodiscard]] Tina::Core::Status updateViewportCollisionShapeVisuals(
        Tina::PrimaryWindowUITreeUpdater& tree);
    // Physics, effects and animation share the isolated Play clock.
    [[nodiscard]] Tina::Core::Status releasePlayWorld2D() noexcept;
    [[nodiscard]] Tina::Core::Status buildPlayWorld2D(const Tina::Scene::World& world);
    [[nodiscard]] Tina::Core::Status rebuildPlayAnimators();
    [[nodiscard]] Tina::Core::Status advancePlayAnimators(u32 steps);
    [[nodiscard]] Tina::Core::Status releasePlayWorld3D() noexcept;
    void releasePlayAnimators() noexcept;
    [[nodiscard]] Tina::Core::Status updateHierarchyPreselectionVisual(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] std::optional<u32> automaticHierarchyStableId(
        bool preferLast) const noexcept;
    void synchronizeViewportSelectionFromHierarchy() noexcept;
    // Screen-space bounds, used by marquee drag and the preselection highlight
    // rectangle. Marquee stays a 2D operation: the user drags a rectangle on screen
    // and expects to catch what looks enclosed by it.
    [[nodiscard]] Tina::Core::usize collectViewportMarqueeCandidates(
        std::span<Tina::Editor::EditorMarqueeCandidate> output) const noexcept;
    // World-space bounding spheres, used by single-click picking in 3D. Separate
    // from the marquee collector because the two answer different questions:
    // "what is under this pixel, nearest first" versus "what overlaps this
    // rectangle on screen".
    [[nodiscard]] Tina::Core::usize collectViewportPickCandidates(
        std::span<Tina::Editor::EditorViewportPickCandidate> output) const noexcept;
    [[nodiscard]] std::optional<Tina::Math::Ray> viewportPickRay(
        UI::UILogicalPoint position) const noexcept;
    [[nodiscard]] Tina::Core::Status processViewportMarquee(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] float viewportWorldHeight() const noexcept;
    [[nodiscard]] float viewportWorldWidth() const noexcept;
    [[nodiscard]] Tina::Render::Sprite2DProjection viewportProjection2D() const noexcept;
    [[nodiscard]] std::optional<Tina::Math::Vec3> unprojectViewportPoint2D(
        UI::UILogicalPoint point, float elevation = 0.0F) const noexcept;
    [[nodiscard]] ViewportProjectedPoint projectViewportRenderPoint2D(
        Tina::Render::IsometricWorldPoint2D point) const noexcept;
    [[nodiscard]] static UI::UIStraightSrgba8Color viewportGridColor(
        Tina::Editor::EditorViewportGridSegmentKind kind) noexcept;
    [[nodiscard]] static UI::UILayoutStyle viewportGridLayout(
        const Tina::Editor::EditorViewportGridSegment& segment,
        float viewportWidth,
        float viewportHeight,
        UI::UILineGeometry& line) noexcept;
    [[nodiscard]] Tina::Core::Status
    updateViewportGrid(Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status
    updateViewportOrientationCompass(Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status updateGpuViewport(Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status editTileMapBrushCell(bool erase);
    struct TileLayerRow final {
        AssetFormat::TileMapLayerId id{};
        AssetFormat::TileMapLayerKind kind{};
        bool visible{};
        bool locked{};
        std::string name{};
        std::string label{};
    };
    [[nodiscard]] const TileLayerRow* activeTileLayer() const noexcept;
    enum class NavigationProperty { Unset, Blocked, Custom };
    struct TileObjectRow final {
        AssetFormat::TileMapObjectId id{};
        TileObjectShape shape{};
        bool visible = false;
        NavigationProperty navigation{};
        std::string name{}, archetype{}, label{};
    };
    [[nodiscard]] bool objectLayerActive() const noexcept;
    [[nodiscard]] AssetFormat::TileMapLayerId gameplaySourceLayer() const noexcept;
    [[nodiscard]] const TileObjectRow* tileObject(AssetFormat::TileMapObjectId id) const noexcept;
    void selectTileObject(AssetFormat::TileMapObjectId id) noexcept;
    [[nodiscard]] Core::Status rebuildTileObjects(PrimaryWindowUITreeUpdater& tree,
                                                  const AssetFormat::TileMapPayloadView& root);
    [[nodiscard]] Core::Status refreshTileObjectUi(PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Core::Status editTileObject(PrimaryWindowUITreeUpdater& tree, EditorCommand command);
    [[nodiscard]] bool beginTileObjectStroke(Platform::PointerId pointer, UI::UILogicalPoint position) noexcept;
    [[nodiscard]] std::optional<TileObjectShape> tileObjectPreview() const noexcept;
    [[nodiscard]] Core::Status processTileObjectStroke(PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Core::Status updateTileObjectOverlay(PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] bool canReadActiveTiles() const noexcept;
    [[nodiscard]] bool canWriteActiveTiles() const noexcept;
    void selectTileLayer(AssetFormat::TileMapLayerId id) noexcept;
    [[nodiscard]] Core::Status refreshTileLayerUi(Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Core::Status processTileLayerInput(Tina::PrimaryWindowUITreeUpdater& tree,
                                                    const Tina::UIUpdateContext& context);
    [[nodiscard]] Core::Status editTileLayer(Tina::PrimaryWindowUITreeUpdater& tree,
                                            EditorCommand command);
    [[nodiscard]] Tina::Core::Status
    addTileMapLayer(Tina::AssetFormat::TileMapLayerKind kind);
    [[nodiscard]] Tina::Core::Status refreshProjectAssetUi(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status refreshProjectAssetCollection(
        Tina::PrimaryWindowUITreeUpdater& tree, std::string_view feedback);
    [[nodiscard]] Tina::Core::Status refreshRecentProjectsUi(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status processPendingRecentProject();
    void rememberRecentProject(std::string_view projectRootUtf8) noexcept;
    [[nodiscard]] static std::string formatAuthoringFailure(
        std::string_view prefix, const Tina::Core::Error& error);
    [[nodiscard]] Tina::Core::Status reportAuthoringFailure(
        std::string_view prefix, const Tina::Core::Error& error);
    [[nodiscard]] static Core::Status restoreProjectBrowserView(
        Editor::ProjectAssetBrowserModel& browser, Editor::ProjectAssetTypeFilter filter,
        std::optional<Core::AssetId> selectedAsset, std::string_view searchQuery);
    [[nodiscard]] Tina::Core::Result<Tina::Editor::ProjectAssetBrowserModel>
    prepareProjectBrowserForSnapshot(
        const Tina::Asset::CatalogSnapshot& catalog,
        Tina::Editor::ProjectAssetTypeFilter filter,
        std::optional<Tina::Core::AssetId> selectedAsset,
        std::string_view searchQuery = {},
        std::span<const Tina::Asset::SourceImportPipelineUnitOutput> sourceMappings = {},
        std::span<const EditorAssetMetadataRecord> metadata = {},
        std::string_view sourceRootUtf8 = {});
    [[nodiscard]] Tina::Core::Status requireCleanProjectSwitchDocuments();
    [[nodiscard]] Tina::Core::Result<bool> hasDirtyCatalogDocument();
    enum class CatalogDocumentChange { SameProject, NewProject };
    [[nodiscard]] Tina::Core::Result<Tina::Editor::EditorDocumentTabs> stageCleanDocumentTabs(
        CatalogDocumentChange change);
    [[nodiscard]] Tina::Core::Status refreshPinnedCatalogAuthoringDocuments(
        const Tina::Editor::ProjectAssetBrowserModel& browser,
        CatalogDocumentChange change,
        std::optional<std::string> previewFeedback = std::nullopt);
    void commitProjectSwitchDocumentTabs(
        Tina::Editor::EditorDocumentTabs candidateTabs) noexcept;
    [[nodiscard]] Tina::Core::Status rebuildLiveCatalogPreview(
        std::string successFeedback);
    [[nodiscard]] Tina::Core::Result<bool> switchLiveProjectCatalog(
        Tina::Editor::EditorProjectWorkspace& workspace);
    [[nodiscard]] Tina::Core::Status applyCatalogSnapshot(
        std::string_view root, Tina::Asset::CatalogSnapshot* prepared);
    [[nodiscard]] Tina::Core::Status commitAuthoringCatalog(
        const std::filesystem::path& stageParent, std::string catalogRootUtf8,
        Tina::Asset::CatalogSnapshot&& staged);
    [[nodiscard]] bool projectCatalogOperationPending() const noexcept;
    [[nodiscard]] bool catalogPreviewBlocked() const noexcept;
    [[nodiscard]] Tina::Core::Result<Tina::Editor::EditorProjectWorkspace>
    initializeNewProjectAt(std::string_view projectRootUtf8);
    struct SourceImportFiles final {
        std::vector<std::string> pathsUtf8;
        std::vector<Tina::AssetFormat::AudioClipStorage> audioStorage;
        bool fromWatch{};
    };
    struct SourceImportRetry final {
        std::vector<Tina::EditorApp::Detail::EditorSourceImportUnit> units;
        SourceImportFiles files;
        Tina::Core::AssetId renameAssetId{};
        std::string renameName;
    };
    // Only detached, value-owned CPU data. Lifetime is independent of the
    // project lock, ingress, Catalog and preview bindings.
    struct RetiredSourceImport final {
        std::optional<Editor::ProjectAssetBrowserModel> browser;
        std::vector<Asset::SourceImportPipelineUnitOutput> outputs;
        std::vector<Detail::EditorSourceImportUnit> units;
        SourceImportRetry retry;
    };
    // All four inputs stay immutable until the owner collects the marker write.
    struct SourceImportPublication final {
        const Editor::EditorProjectWorkspace& workspace;
        const Detail::EditorSourceImportTransaction& transaction;
        const Detail::EditorSourceImportReadyStage& ready;
        std::string_view authoringRoot;
        [[nodiscard]] Core::Status validateStage() const;
        [[nodiscard]] Core::Status publish(std::chrono::steady_clock::time_point filesCheckedAt = {}) const;
    };
    struct SourceImportCleanup final {
        Core::Status status;
        u32 added;
        u32 copied;
        u32 reused;
        bool retryPublish;
    };
    struct SourceImportPreflight final {
        SourceImportRetry request;
        bool temporaryProject = false;
        EditorSourceImportPathConflicts conflicts{};
        Core::Status status = Core::success();
    };
    [[nodiscard]] static Detail::EditorSourceImportWorker makeWorkspaceSourceImportWorker();
    struct SourceImportStartup final {
        std::optional<Detail::EditorSourceImportTransaction> transaction;
        std::optional<Detail::EditorSourceImportService::PreparedRequest> request;
        std::vector<EditorAssetImportHistoryEntry> history;
        std::string authoringRootUtf8;
        std::string_view failurePrefix = "Source import rejected: ";
        Core::Status status = Core::success();

        [[nodiscard]] Core::Status prepare(
            const Editor::EditorProjectWorkspace& workspace, const SourceImportRetry& retry,
            std::span<const Detail::EditorSourceImportUnit> units,
            std::span<const Asset::SourceImportPipelineUnitOutput> outputs,
            std::span<const EditorAssetMetadataRecord> metadata,
            const Detail::EditorSourceImportService& service, Detail::EditorSourceImportRequest input,
            std::stop_token stop);
    };
    [[nodiscard]] Detail::EditorSourceImportServiceState sourceImportState() const noexcept;
    [[nodiscard]] Detail::EditorSourceImportPhase sourceImportPhase() const noexcept;
    [[nodiscard]] bool sourceImportWorkerActive() const noexcept;
    [[nodiscard]] bool sourceImportPathCheckPending() const noexcept;
    [[nodiscard]] Core::Status startSourceImportPreflight(SourceImportRetry request, bool temporaryProject);
    [[nodiscard]] Core::Status pollSourceImportPreflight();
    [[nodiscard]] SourceImportPreflight collectSourceImportPreflight();
    void protectUnverifiedImportOutputs() noexcept;
    [[nodiscard]] Core::Status startSourceImportTransaction();
    [[nodiscard]] Core::Status pollSourceImportTransaction();
    [[nodiscard]] std::unique_ptr<SourceImportStartup> collectSourceImportTransaction();
    [[nodiscard]] Core::Status recoverSourceImportStartFailure(std::string_view prefix, Core::Error error);
    [[nodiscard]] Core::Status finishSourceImportCancellation(Core::Status rollback);
    [[nodiscard]] Tina::Core::Status scheduleNewProjectAt(
        std::string_view projectRootUtf8, SourceImportFiles files);
    [[nodiscard]] Tina::Core::Status createTemporaryProjectForImport(SourceImportFiles files);
    [[nodiscard]] Tina::Core::Status saveTemporaryProjectFromDialog();
    [[nodiscard]] bool temporaryProjectActive() const noexcept;
    void cleanupOwnedTemporaryProject(std::string& projectRootUtf8) noexcept;
    [[nodiscard]] Tina::Core::Status createNewProjectFromDialog();
    [[nodiscard]] Tina::Core::Status openProjectFromDialog();
    [[nodiscard]] Tina::Core::Status startSourceImport(
        std::span<const Tina::EditorApp::Detail::EditorSourceImportUnit> intendedUnits,
        SourceImportFiles files,
        Tina::EditorApp::Detail::SourceRenameRequest rename = {});
    [[nodiscard]] static bool isFatalSourceImportError(
        const Tina::Core::Error& error) noexcept;
    [[nodiscard]] Tina::Core::Status importSourceFromDialog();
    [[nodiscard]] Tina::Core::Status importStreamAudioFromDialog();
    void swapSourceImportUnits(std::vector<Detail::EditorSourceImportUnit>& next) noexcept;
    [[nodiscard]] const Detail::EditorSourceImportUnit* selectedSourceImportUnit() const noexcept;
    [[nodiscard]] static EditorAssetImportStatus
    assetImportStatusForPhase(
        Tina::EditorApp::Detail::EditorSourceImportPhase phase) noexcept;
    [[nodiscard]] EditorAssetImportStatus
    projectAssetImportStatus(Tina::Core::AssetId assetId) const noexcept;
    [[nodiscard]] const EditorAssetImportHistoryEntry* findImportHistory(Tina::Core::AssetId assetId) const noexcept;
    [[nodiscard]] std::string_view
    projectAssetImportStatusLabel(Tina::Core::AssetId assetId) const noexcept;
    [[nodiscard]] static std::vector<EditorAssetImportHistoryEntry> buildAssetImportHistory(
        std::span<const Asset::SourceImportPipelineUnitOutput> outputs,
        const SourceImportRetry* preparing = nullptr) noexcept;
    void adoptSourceImportOutputs(Detail::EditorSourceImportReadyStage& ready, RetiredSourceImport& retired) noexcept;
    void releaseRetiredSourceImport(RetiredSourceImport&& retired) noexcept;
    void pruneAssetImportHistoryToCatalog() noexcept;
    void clearAssetImportHistory() noexcept;
    void cleanupOwnedAuthoringStage(std::string_view catalogRootUtf8) noexcept;
    void clearSourceImportCandidate() noexcept;
    void finishSourceImportProfile() noexcept;
    [[nodiscard]] Tina::Core::Status prepareSourceImportOverlay(
        const Tina::EditorApp::Detail::EditorSourceImportReadyStage& ready);
    [[nodiscard]] Tina::Core::Status checkProjectCatalogPointers(
        std::string_view sourceRoot, std::string_view authoringRoot) const;
    [[nodiscard]] static Core::Status checkProjectCatalogPointers(
        const Editor::EditorProjectWorkspace& workspace,
        std::string_view sourceRoot, std::string_view authoringRoot);
    [[nodiscard]] Tina::Core::Status finalizeSourceImport(
        Detail::EditorSourceImportReadyStage& ready, RetiredSourceImport& retired, bool exiting);
    void releaseSourceImportTransaction(const Core::Status& status) noexcept;
    [[nodiscard]] Core::Status finishSourceImportCleanup(SourceImportCleanup result, bool exiting);
    [[nodiscard]] SourceImportPublication pendingSourceImport(
        const Detail::EditorSourceImportReadyStage& ready) const noexcept;
    [[nodiscard]] Core::Status finishSourceImportPublication(Core::Status saved, bool exiting);
    void closeSourceImportPublication() noexcept;
    [[nodiscard]] Tina::Core::Result<bool> recheckSourceImportFiles(
        const Tina::EditorApp::Detail::EditorSourceImportReadyStage& ready);
    // Only true permits the caller to publish and consume the Ready stage.
    [[nodiscard]] Tina::Core::Result<bool> commitSourceImportCatalog(
        Tina::EditorApp::Detail::EditorSourceImportReadyStage& ready, RetiredSourceImport& retired);
    void updateSourceImportProgress();
    [[nodiscard]] Tina::Core::Status updateSourceImport();
    [[nodiscard]] Tina::Core::Status updateSourceWatch();
    [[nodiscard]] Core::Status publishProjectCatalog();
    [[nodiscard]] Core::Status pollCatalogExport();
    [[nodiscard]] Tina::Core::Result<bool> hasOpenWorkspaceDialog(
        const Tina::PrimaryWindowUITreeUpdater& tree) const;
    [[nodiscard]] Tina::Core::Status processPendingFileDrops(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status refreshProjectCatalog();
    void resolveNavigationLayers() noexcept;
    [[nodiscard]] bool navigationBakeDirty() const noexcept;
    [[nodiscard]] Tina::Core::Status refreshNavigationUi(PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status bakeAndPublishNavigation2D();
    [[nodiscard]] Tina::Core::Status refreshDocumentTabsUi(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status applyProjectAssetTypeFilter(
        Tina::PrimaryWindowUITreeUpdater& tree,
        Tina::Editor::ProjectAssetTypeFilter filter);
    [[nodiscard]] Tina::Core::Status applyProjectAssetViewMode(
        Tina::PrimaryWindowUITreeUpdater& tree, ProjectAssetViewMode mode);
    [[nodiscard]] Tina::Core::Status synchronizePendingProjectAssetSelection(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] WorkspaceSessionState*
    findDocumentSession(Tina::Editor::EditorDocumentKey key) noexcept;
    [[nodiscard]] const WorkspaceSessionState*
    findDocumentSession(Tina::Editor::EditorDocumentKey key) const noexcept;
    [[nodiscard]] Tina::Core::Status
    installDocumentSession(WorkspaceSessionState session);
    void discardDocumentSession(Tina::Editor::EditorDocumentKey key) noexcept;
    [[nodiscard]] Tina::Core::Status initializePinnedDocumentSessions();
    [[nodiscard]] Tina::Core::Result<WorkspaceSessionState>
    makeProjectAssetSession(Tina::Editor::EditorDocumentKey key,
                            const TabAuthoringDocument& document,
                            Tina::AssetFormat::TargetPlatform targetPlatform) const;
    [[nodiscard]] WorkspaceSessionState* activeDocumentSession() noexcept;
    [[nodiscard]] const WorkspaceSessionState* activeDocumentSession() const noexcept;
    [[nodiscard]] bool documentPathOwnedByOtherSession(
        std::string_view path,
        Tina::Editor::EditorDocumentKey activeKey) const noexcept;
    [[nodiscard]] Tina::Editor::EditorDocumentKey*
    activeAuthoringDocumentOwner(Tina::Editor::EditorDocumentKind kind) noexcept;
    [[nodiscard]] const SuspendedTabAuthoringDocument*
    findSuspendedAuthoringDocument(Tina::Editor::EditorDocumentKey key) const noexcept;
    [[nodiscard]] SuspendedTabAuthoringDocument*
    findSuspendedAuthoringDocument(Tina::Editor::EditorDocumentKey key) noexcept;
    [[nodiscard]] Tina::Core::Status
    switchActiveAuthoringDocument(Tina::Editor::EditorDocumentKey key) noexcept;
    [[nodiscard]] Tina::Core::Status
    installNewAuthoringDocument(Tina::Editor::EditorDocumentKey key,
                                TabAuthoringDocument document);
    void discardSuspendedAuthoringDocument(
        Tina::Editor::EditorDocumentKey key) noexcept;
    [[nodiscard]] Tina::Core::Result<LoadedProjectAssetDocument>
    loadProjectAssetDocument(
        const Tina::Editor::ProjectAssetDescriptor& asset);
    [[nodiscard]] Tina::Core::Status openSelectedProjectAsset(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status showDirtyCloseModal(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status hideDirtyCloseModal(
        Tina::PrimaryWindowUITreeUpdater& tree);
    // Node creation picker. showSceneAddModal captures the target parent and
    // document revision; createNodeFromSceneAddRequest re-validates both before
    // publishing so a stale request is rejected instead of writing the wrong
    // parent.
    [[nodiscard]] Tina::Core::Status showSceneAddModal(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status refreshViewportContextMenuUi(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status hideSceneAddModal(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status refreshSceneAddModalUi(
        Tina::PrimaryWindowUITreeUpdater& tree);
    struct CommandAvailability final {
        bool enabled = false;
        std::string_view reason{};
    };
    // Catalog facts are stable for the lifetime of a menu. Busy state and
    // platform capabilities are checked separately, including on activation.
    struct ProjectAssetCommandTarget final {
        Core::AssetId id{};
        bool hasSourcePath = false;
        bool mapped = false;
        bool renameable = false;
        bool localTileset = false;
    };
    [[nodiscard]] Core::AssetId selectedProjectAssetTarget() const noexcept;
    [[nodiscard]] ProjectAssetCommandTarget projectAssetCommandTarget(Core::AssetId id) const noexcept;
    [[nodiscard]] CommandAvailability projectAssetCommandAvailability(
        EditorCommand command, const ProjectAssetCommandTarget& target) const noexcept;
    [[nodiscard]] Core::Status updateProjectAssetContextMenu(PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] auto projectAssetContextBindings() const noexcept
    {
        return std::array{
            std::pair{projectAssetContextInspectItem_, EditorCommand::InspectSelectedProjectAsset},
            std::pair{projectAssetContextRenameItem_, EditorCommand::RenameSelectedProjectAsset},
            std::pair{projectAssetContextNewFolderItem_, EditorCommand::NewProjectAssetFolder},
            std::pair{projectAssetContextReimportItem_, EditorCommand::ReimportSelectedProjectAsset},
            std::pair{projectAssetContextLocateSourceItem_, EditorCommand::LocateProjectAssetSource},
            std::pair{projectAssetContextCopyAssetIdItem_, EditorCommand::CopyProjectAssetId},
            std::pair{projectAssetContextCopySourcePathItem_, EditorCommand::CopyProjectAssetSourcePath},
            std::pair{projectAssetContextRevealDependenciesItem_, EditorCommand::RevealProjectAssetDependencies},
            std::pair{projectAssetContextRemoveItem_, EditorCommand::RemoveSelectedProjectAsset},
        };
    }
    [[nodiscard]] CommandAvailability commandPaletteAvailability(
        EditorCommand command) const noexcept;
    [[nodiscard]] CommandAvailability tileLayerCommandAvailability(EditorCommand command) const noexcept;
    [[nodiscard]] CommandAvailability tilesetBindingAvailability() const noexcept;
    [[nodiscard]] CommandAvailability tileSolidsAvailability() const noexcept;
    [[nodiscard]] CommandAvailability navigationBakeAvailability() const noexcept;
    [[nodiscard]] auto tileLayerControls() const noexcept {
        return std::array{
            std::pair{paintTileButton_, EditorCommand::PaintTile},
            std::pair{eraseTileButton_, EditorCommand::EraseTile},
            std::pair{tileLayerName_, EditorCommand::RenameTileLayer},
            std::pair{toggleTileLayerButton_, EditorCommand::ToggleTileLayer},
            std::pair{lockTileLayerButton_, EditorCommand::ToggleTileLayerLock},
            std::pair{raiseTileLayerButton_, EditorCommand::RaiseTileLayer},
            std::pair{lowerTileLayerButton_, EditorCommand::LowerTileLayer},
            std::pair{tilePointButton_, EditorCommand::PlaceTilePoint},
            std::pair{tileRectangleButton_, EditorCommand::PlaceTileRectangle},
            std::pair{tileObjectName_, EditorCommand::RenameTileObject},
            std::pair{tileObjectArchetype_, EditorCommand::SetTileObjectArchetype},
            std::pair{tileObjectBlockerButton_, EditorCommand::ToggleTileObjectBlocker},
            std::pair{toggleTileObjectButton_, EditorCommand::ToggleTileObject},
            std::pair{deleteTileObjectButton_, EditorCommand::DeleteTileObject},
            std::pair{addTileLayerButton_, EditorCommand::AddTileLayer},
            std::pair{addObjectLayerButton_, EditorCommand::AddObjectLayer},
        };
    }
    [[nodiscard]] std::string_view commandPaletteRowLabel(
        Tina::Core::usize catalogIndex, std::string_view reason);
    [[nodiscard]] Tina::Core::Status showCommandPalette(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status hideCommandPalette(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status rebuildCommandPaletteResults(
        Tina::PrimaryWindowUITreeUpdater& tree, std::string_view filter);
    [[nodiscard]] Tina::Core::Status updateCommandPaletteUi(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status updateCommandPaletteSummary(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status executeCommandPaletteSelection(
        Tina::PrimaryWindowUITreeUpdater& tree);
    struct AudioPreviewTarget final {
        Tina::Core::AssetId assetId{};
        bool loop = false;
    };
    [[nodiscard]] std::optional<AudioPreviewTarget> resolveAudioPreviewTarget() const noexcept;
    [[nodiscard]] std::string_view audioPreviewBlockReason() const noexcept;
    [[nodiscard]] bool canStopAudioPreview() const noexcept;
    [[nodiscard]] Tina::Core::Status refreshAudioPreviewUi(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status tickAudioPreview(Tina::Audio::AudioEngine* audio);
    [[nodiscard]] Tina::Core::Status stopAudioPreview() noexcept;
    [[nodiscard]] Tina::Core::Status startAudioPreview(
        Tina::Audio::AudioEngine& audio, AudioPreviewTarget target);
    [[nodiscard]] UI::UIListViewDataSource commandPaletteDataSource() const noexcept;
    [[nodiscard]] static u64 commandPaletteItemCount(const void* state) noexcept;
    static bool resolveCommandPaletteItem(
        const void* state, u64 logicalIndex,
        UI::UIListViewItemDescriptor& output) noexcept;
    [[nodiscard]] Tina::Core::usize sceneAddTemplateCount() const noexcept;
    // Sprite resource picker. Only one Dialog may be open per window, so this
    // refuses to open while another modal owns the window.
    [[nodiscard]] Tina::Core::Status showSpriteAssetPicker(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status hideSpriteAssetPicker(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status openSpriteAssetPickerResults(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status refreshSpriteAssetPickerStatus(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status updateSpriteAssetPickerSearch(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status confirmSpriteAssetPicker(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status createNodeFromSceneAddRequest(
        Tina::PrimaryWindowUITreeUpdater& tree,
        std::optional<u32>& hierarchyRefreshStableId,
        bool& requiresPreviewValidation);
    [[nodiscard]] Tina::Core::Status closeActiveDocument(
        Tina::PrimaryWindowUITreeUpdater& tree,
        bool discardDirty = false);
    [[nodiscard]] bool dirtyCloseTargetsActiveDocument() const noexcept;
    [[nodiscard]] Tina::Core::Status confirmDirtyCloseSave(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status confirmDirtyCloseDiscard(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status cancelDirtyClose(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] bool autosaveIdleFrameAvailable() const noexcept;
    [[nodiscard]] bool autosaveRecoveryPending() const noexcept;
    [[nodiscard]] Core::Status checkTilesetBackups(Core::AssetId id) const;
    void tickDocumentAutosave() noexcept;
    [[nodiscard]] std::error_code clearDocumentAutosave(Tina::Editor::EditorDocumentKey key) noexcept;
    [[nodiscard]] bool tryCleanupDocumentAutosave(Tina::Editor::EditorDocumentKey key) noexcept;
    void queueAutosaveRestoreScan() noexcept;
    [[nodiscard]] bool autosaveRestoreTargetDirty(
        const Tina::Editor::EditorDocumentTabDesc& tab) const noexcept;
    [[nodiscard]] Tina::Core::Status processPendingAutosaveRestore(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status showAutosaveRestoreModal(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status hideAutosaveRestoreModal(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status confirmAutosaveRestore(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status confirmAutosaveDiscard(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status keepAutosaveBackup(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status showSceneDeleteConfirmation(
        Tina::PrimaryWindowUITreeUpdater& tree,
        std::optional<u32> requestedStableId = std::nullopt);
    [[nodiscard]] Tina::Core::Status hideSceneDeleteConfirmation(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status showProjectAssetRemoveConfirmation(
        Tina::PrimaryWindowUITreeUpdater& tree, std::optional<Core::AssetId> assetId);
    [[nodiscard]] Tina::Core::Status hideProjectAssetRemoveConfirmation(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status showProjectAssetNameDialog(
        Tina::PrimaryWindowUITreeUpdater& tree, Core::AssetId assetId);
    [[nodiscard]] Tina::Core::Status updateProjectAssetNameDialog(
        Tina::PrimaryWindowUITreeUpdater& tree, const Tina::UIUpdateContext& context);
    [[nodiscard]] Tina::Core::Status hideProjectAssetNameDialog(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status confirmProjectAssetName(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status captureRequestedRgbaFrame(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status processPendingPointLightColorUpdates(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status activateDocumentTab(
        Tina::PrimaryWindowUITreeUpdater& tree, u32 index);
    [[nodiscard]] Tina::Core::Status executeEditorCommand(
        Tina::PrimaryWindowUITreeUpdater& tree, EditorCommand command, Core::AssetId requestedAssetId = {});
    [[nodiscard]] Tina::Core::Status
    activateWorkspace(Tina::PrimaryWindowUITreeUpdater& tree, WorkspaceMode mode);
    [[nodiscard]] Tina::Core::Status
    refreshViewportViewModeUi(Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status
    refreshWorkspaceChrome(Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status
    refreshInspectorGridLayout(Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status
    refreshWorkspacePanelsUi(Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Result<SavedDocumentBaseline>
    captureActiveDocumentSavedBaseline() const;
    struct SaveDialogLocation final {
        std::string initialDirectoryUtf8{};
        std::string suggestedFileNameUtf8{};
    };
    [[nodiscard]] Tina::Core::Result<SaveDialogLocation>
    makeSaveDialogLocation(std::string_view currentPathUtf8,
                           std::string_view fallbackFileNameUtf8,
                           bool directoryTarget) const;
    [[nodiscard]] Tina::Core::Result<std::optional<std::string>>
    requestNativeSaveAsPath(std::string_view currentPathUtf8);
    [[nodiscard]] Tina::Core::Result<std::optional<std::string>>
    requestSubtreeTemplateSavePath();
    [[nodiscard]] Tina::Core::Result<std::optional<std::string>>
    requestSubtreeTemplateOpenPath();
    [[nodiscard]] bool prefab2DEditingContext() const noexcept;
    [[nodiscard]] Core::Status publishAuthoringAsset(Asset::CatalogCookAssetSpec asset);
    [[nodiscard]] Core::Status stageAuthoringChange(Core::AssetId target, const Asset::CatalogCookRequest& changes);
    [[nodiscard]] Tina::Core::Status publishPrefab2DToCatalog(
        Tina::Core::AssetId assetId,
        std::span<const Tina::AssetFormat::World2DEntityDesc> entities);
    [[nodiscard]] Tina::Core::Result<Tina::Core::AssetId> allocateUnusedCatalogAssetId(
        Tina::Core::u8 marker) const;
    [[nodiscard]] Tina::Core::Status saveSceneSubtreeTemplate(u32 stableId);
    [[nodiscard]] Tina::Core::Result<std::optional<u32>>
    pasteSceneSubtreeTemplate(u32 parentStableId);
    [[nodiscard]] Tina::Core::Status saveActiveDocument(
        std::optional<std::string_view> saveAsPath = std::nullopt);
    [[nodiscard]] WorkspaceSessionState& activeWorkspaceSession() noexcept;
    [[nodiscard]] const WorkspaceSessionState& activeWorkspaceSession() const noexcept;
    [[nodiscard]] const WorkspaceSessionState& workspaceSession(WorkspaceMode mode) const noexcept;
    [[nodiscard]] std::span<const std::byte> documentBytes(WorkspaceMode mode) const noexcept;
    [[nodiscard]] std::span<const std::byte>
    workspaceSessionDocumentBytes(WorkspaceMode mode) const noexcept;
    [[nodiscard]] bool isDocumentDirty(WorkspaceMode mode) const noexcept;
    [[nodiscard]] bool activeTabDocumentDirty() const noexcept;
    [[nodiscard]] Tina::Core::Status synchronizeActiveTabDirty(bool documentSaved = false) noexcept;
    void publishWorkspaceSessionCounters() noexcept;
    [[nodiscard]] std::span<const std::byte> activeDocumentBytes() const noexcept;
    [[nodiscard]] u64 activeDocumentCanonicalByteCount() const noexcept;
    [[nodiscard]] u64 activeDocumentRevision() const noexcept;
    [[nodiscard]] u64 activeDocumentItemCount() const noexcept;
    [[nodiscard]] u64 activeUndoDepth() const noexcept;
    [[nodiscard]] u64 activeRedoDepth() const noexcept;
    [[nodiscard]] bool activeCanUndo() const noexcept;
    [[nodiscard]] bool activeCanRedo() const noexcept;
    [[nodiscard]] Tina::Core::Status moveSelectedPositiveX();
    [[nodiscard]] static bool inspectorTransformValueDiffers(float current,
                                                             float requested) noexcept;
    [[nodiscard]] static bool inspectorRotationEquivalent(
        const std::array<float, 4>& requested,
        float currentX, float currentY, float currentZ,
        float currentW) noexcept;
    [[nodiscard]] Tina::Core::Status applySelectedTransform(
        const InspectorTransformInput& input);
    [[nodiscard]] Tina::Core::Result<std::vector<u32>>
    nodePropertySelectionStableIds() const;
    [[nodiscard]] Tina::Core::AssetId
    selectedProjectAssetIdOfKind(Tina::AssetFormat::AssetKind kind) const noexcept;
    [[nodiscard]] Tina::Core::AssetId
    selectedProjectSpriteAssetId() const noexcept;
    // A new node's required asset must exist in the active Catalog, otherwise the
    // node is authored against a dangling AssetId: the preview demotes it to a
    // plain Node2D and the viewport silently draws nothing. Resolution prefers the
    // current Project Assets selection and falls back to a built-in preview asset
    // only when that asset is really present, so a non-empty missingAssetKindName
    // means creation must be refused rather than bound to a missing asset.
    struct NodeTemplateAssetResolution final {
        Tina::Editor::World2DNodeTemplateAssets world2D{};
        Tina::Editor::World3DNodeTemplateAssets world3D{};
        std::string_view missingAssetKindName{};
    };
    [[nodiscard]] bool projectAssetExists(Tina::Core::AssetId assetId) const noexcept;
    [[nodiscard]] Tina::Core::AssetId
    resolvedNodeTemplateSpriteAssetId(u8 fallbackMarker) const noexcept;
    [[nodiscard]] Tina::Core::AssetId
    resolvedNodeTemplateAssetId(Tina::AssetFormat::AssetKind kind,
                                u8 fallbackMarker) const noexcept;
    [[nodiscard]] Tina::Core::Result<NodeTemplateAssetResolution>
    resolveNodeTemplateAssets(Tina::Core::usize slot, bool world2D) const noexcept;
    // The field's group command owns validation and publishes at most one revision.
    // A recoverable rejection keeps the old baseline so the user can correct it.
    struct InspectorFieldCommitState final {
        enum class Phase { Editing, Submitting, Rejected };
        UI::UINodeId field{};
        // Focus and the first user change can arrive in the same input batch.
        // In that case the pre-edit text is unknown, including for an empty edit.
        std::optional<std::string> baselineTextUtf8{};
        EditorCommand command = EditorCommand::ApplyTransform;
        InspectorTarget target{};
        Phase phase = Phase::Editing;
        bool changed = false;
        bool cancelRequested = false;
        bool composing = false;
    };
    [[nodiscard]] InspectorTarget inspectorFieldTarget(EditorCommand command) const noexcept;
    [[nodiscard]] bool inspectorCommandInContext(EditorCommand command) const noexcept;
    void noteInspectorFieldChange(const UI::UITextChangedEvent& event, EditorCommand command) noexcept;
    void recordInspectorRejection() noexcept;
    [[nodiscard]] std::optional<EditorCommand>
    inspectorFieldCommitCommand(UI::UINodeId field) const noexcept;
    // AssetKind a resource node template requires, or Invalid for node kinds that
    // own no resource payload.
    [[nodiscard]] static Tina::AssetFormat::AssetKind requiredResourceAssetKind(
        Tina::Editor::World2DNodeTemplate nodeTemplate) noexcept;
    // True while the user is editing this field. Canonical refreshes must not
    // overwrite it, or a gizmo drag/selection sync would silently discard typing.
    [[nodiscard]] bool inspectorFieldIsBeingEdited(UI::UINodeId field) const noexcept;
    [[nodiscard]] Tina::Core::Status processInspectorFieldCommit(
        Tina::PrimaryWindowUITreeUpdater& tree, const Tina::UIUpdateContext& context);
    // Runs one Inspector property edit against nodes of the matching kind.
    // Rejections (invalid selection, kind mismatch, invalid values) are
    // reported through authoringFeedback_ and return success; `published` is
    // true only when exactly one document revision was published.
    [[nodiscard]] Tina::Core::Status runNodePropertyCommand(
        Tina::PrimaryWindowUITreeUpdater& tree, EditorCommand command,
        bool& published);
    [[nodiscard]] Tina::Core::Status refreshNodePropertySectionsUi(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Asset::AssetHandle
    loadedAsset(Tina::Core::AssetId assetId, Tina::AssetFormat::AssetKind expectedKind) const noexcept;
    [[nodiscard]] static bool containsHandle(std::span<const Tina::Asset::AssetHandle> handles,
                                             Tina::Asset::AssetHandle handle) noexcept;
    [[nodiscard]] Tina::Core::Status preparePreviewAssetBindings();
    [[nodiscard]] Core::Status bindPreviewTexture(Asset::AssetHandle texture);
    [[nodiscard]] Core::Status bindPreviewShader(Asset::AssetHandle shader);
    [[nodiscard]] Core::Status bindPreviewEntry(u32 index);
    [[nodiscard]] Core::Status ensurePreviewAsset(Core::AssetId id, AssetFormat::AssetKind kind);
    [[nodiscard]] Asset::AssetHandle resolvedPreviewSprite(Core::AssetId id) const noexcept;
    [[nodiscard]] Core::Status preparePreviewThumbnails(std::span<const Core::AssetId> scene2D);
    [[nodiscard]] bool thumbnailFailed(Core::AssetId id) const noexcept;
    void clearPreviewThumbnails() noexcept;
    void failPreviewThumbnail(u32 index) noexcept;
    void loadPreviewThumbnailBatch();
    void advancePreviewThumbnails();
    [[nodiscard]] bool previewAssetBindingsHaveActiveFrameBorrows() const noexcept;
    enum class PreviewRelease { All, KeepSpriteTextures };
    [[nodiscard]] Tina::Core::Status releasePreviewAssetBindings(
        PreviewRelease mode = PreviewRelease::All) noexcept;
    // Releases the preview registries, draining GPU retirements and retrying
    // once when the first attempt fails. Retirement is asynchronous, so a
    // single failed release does not mean the bindings are unrecoverable.
    // Returns the first failure only if the registries are still engaged, in
    // which case the next rebuild must not emplace over them.
    [[nodiscard]] Tina::Core::Status releasePreviewAssetBindingsDraining(
        PreviewRelease mode = PreviewRelease::All) noexcept;
    [[nodiscard]] Tina::Core::Status validateRuntimePreview();
    [[nodiscard]] Tina::Core::Status validateWorld3DRuntimePreview();
    [[nodiscard]] Tina::Core::Status publishRuntimePreviewStatus(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status refreshAuthoringUi(Tina::PrimaryWindowUITreeUpdater& tree);
    struct SaveActionAvailability final {
        bool save = false;
        bool saveAs = false;
    };
    [[nodiscard]] SaveActionAvailability saveActionAvailability() const noexcept;
    [[nodiscard]] Tina::Core::Status refreshSaveActions(Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status refreshPlaySessionUi(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] static EditorIcon projectAssetIcon(Tina::AssetFormat::AssetKind kind) noexcept;
    [[nodiscard]] const Tina::Editor::ProjectAssetDescriptor*
    inspectedProjectAsset() const noexcept;
    [[nodiscard]] const Tina::EditorApp::Detail::EditorSourceImportUnit*
    sourceImportUnitForAsset(Tina::Core::AssetId assetId) const noexcept;
    [[nodiscard]] const Tina::Asset::SourceImportPipelineUnitOutput*
    sourceImportMappingForAsset(Tina::Core::AssetId assetId) const noexcept;
    [[nodiscard]] bool projectAssetSupportsSourceRename(
        Tina::Core::AssetId assetId) const noexcept;
    // Writes one line to the system clipboard and reports the outcome through
    // authoringFeedback_. A refused write is ordinary on Windows -- another
    // process can be holding the global clipboard lock -- so it becomes user
    // feedback, not a Status that would fail the whole command dispatch.
    void copyTextToClipboard(std::string_view textUtf8, std::string_view label) noexcept;
    [[nodiscard]] Tina::Core::Status rollbackSourceImportTransaction() noexcept;
    [[nodiscard]] Tina::Core::Result<InspectorMixedTransformFlags>
    inspectorMixedTransformFlags(u32 primaryStableId) const;
    [[nodiscard]] Tina::Core::Status publishInspector(Tina::PrimaryWindowUITreeUpdater& tree,
                                                      UI::UITreeViewItemKey key);
    [[nodiscard]] Tina::Core::Status processInspectorNavigation(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] UI::UIListViewDataSource inspectorDependencyDataSource() const noexcept;
    [[nodiscard]] static u64 inspectorDependencyItemCount(const void* state) noexcept;
    static bool resolveInspectorDependencyItem(
        const void* state, u64 logicalIndex,
        UI::UIListViewItemDescriptor& output) noexcept;
    [[nodiscard]] UI::UIListViewDataSource historyListDataSource() const noexcept;
    [[nodiscard]] static u64 historyListItemCount(const void* state) noexcept;
    static bool resolveHistoryListItem(
        const void* state, u64 logicalIndex,
        UI::UIListViewItemDescriptor& output) noexcept;
    [[nodiscard]] UI::UIDataGridDataSource outputGridDataSource() const noexcept;
    [[nodiscard]] static u64 outputRowCount(const void* state) noexcept;
    [[nodiscard]] static u32 outputColumnCount(const void* state) noexcept;
    static bool resolveOutputRow(
        const void* state, u64 logicalRow,
        UI::UIDataGridRowDescriptor& output) noexcept;
    static bool resolveOutputColumn(
        const void* state, u32 logicalColumn,
        UI::UIDataGridColumnDescriptor& output) noexcept;
    static bool resolveOutputCell(
        const void* state, u64 logicalRow, u32 logicalColumn,
        UI::UIDataGridCellDescriptor& output) noexcept;
    [[nodiscard]] UI::UITreeViewDataSource layoutDebugTreeDataSource() noexcept;
    [[nodiscard]] static u64 layoutDebugTreeItemCount(const void* state) noexcept;
    static bool resolveLayoutDebugTreeItem(
        const void* state, u64 logicalIndex,
        UI::UITreeViewItemDescriptor& output) noexcept;
    static bool setLayoutDebugTreeItemExpanded(
        void* state, UI::UITreeViewItemKey key, bool expanded) noexcept;
    [[nodiscard]] bool rebuildLayoutDebugTreeProjection() noexcept;
    void handleLayoutDebugPickPointerDown(
        UI::UIRoutedPointerEvent& event) noexcept;
    void handleLayoutDebugWindowPointerDown(
        UI::UIRoutedPointerEvent& event) noexcept;
    void handleLayoutDebugWindowPointerMove(
        UI::UIRoutedPointerEvent& event) noexcept;
    void handleLayoutDebugWindowPointerUp(
        UI::UIRoutedPointerEvent& event) noexcept;
    void handleLayoutDebugWindowPointerCancel(
        UI::UIRoutedPointerEvent& event) noexcept;
    [[nodiscard]] Tina::Core::Status refreshOutputGrid(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status refreshOutputDetails(
        Tina::PrimaryWindowUITreeUpdater& tree, const EditorOutputHistoryEntry* selectedEntry);
    [[nodiscard]] Tina::Core::Status refreshStatusBar(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] bool outputTargetAvailable(
        const EditorOutputHistoryEntry& entry) const noexcept;
    void handleOutputPointer(UI::UIRoutedPointerEvent& event) noexcept;
    [[nodiscard]] Tina::Core::Status processPendingOutputLocate(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] UI::UIDataGridDataSource sourceImportGridDataSource() const noexcept;
    [[nodiscard]] static u64 sourceImportRowCount(const void* state) noexcept;
    [[nodiscard]] static u32 sourceImportColumnCount(const void* state) noexcept;
    static bool resolveSourceImportRow(
        const void* state, u64 logicalRow,
        UI::UIDataGridRowDescriptor& output) noexcept;
    static bool resolveSourceImportColumn(
        const void* state, u32 logicalColumn,
        UI::UIDataGridColumnDescriptor& output) noexcept;
    static bool resolveSourceImportCell(
        const void* state, u64 logicalRow, u32 logicalColumn,
        UI::UIDataGridCellDescriptor& output) noexcept;
    [[nodiscard]] UI::UIVirtualGridViewDataSource projectAssetDataSource() const noexcept;
    [[nodiscard]] static u64 projectAssetItemCount(const void* state) noexcept;
    static bool resolveProjectAssetItem(const void* state, u64 logicalIndex,
                                        UI::UIVirtualGridViewItemDescriptor& output) noexcept;
    [[nodiscard]] std::optional<u32> hierarchyRowIndex(u32 stableId) const noexcept;
    void updateHierarchyVisibility() noexcept;
    [[nodiscard]] std::string hierarchyCountText() const;
    [[nodiscard]] const EditorHierarchyRow*
    hierarchyRow(u32 stableId) const noexcept;
    [[nodiscard]] std::string_view hierarchyDisplayLabel(
        UI::UITreeViewItemKey key) const noexcept;
    [[nodiscard]] std::string_view hierarchyDisplayKind(
        UI::UITreeViewItemKey key) const noexcept;
    [[nodiscard]] std::string_view hierarchyDisplayNote(
        UI::UITreeViewItemKey key) const noexcept;
    [[nodiscard]] std::optional<u64>
    visibleHierarchyIndex(u64 stableId) const noexcept;
    [[nodiscard]] static std::string hierarchyEntityLabel(
        std::string_view kindName, u32 stableId);
    [[nodiscard]] std::string hierarchyLabelForStableId(
        std::string_view kindName, u32 stableId,
        std::string_view authoredName) const;
    [[nodiscard]] Tina::Core::Status rebuildHierarchyModel();
    [[nodiscard]] Tina::Core::Status refreshHierarchyTree(
        Tina::PrimaryWindowUITreeUpdater& tree, u32 preferredStableId);
    [[nodiscard]] UI::UITreeViewDataSource hierarchyDataSource() noexcept;
    [[nodiscard]] static u64 hierarchyItemCount(const void* state) noexcept;
    static bool resolveHierarchyItem(const void* state, u64 logicalIndex,
                                     UI::UITreeViewItemDescriptor& output) noexcept;
    static bool setHierarchyExpanded(void* state, UI::UITreeViewItemKey key, bool expanded) noexcept;
    EditorLaunchOptions options_;
    LifecycleCounters& counters_;
    Tina::Editor::World2DAuthoringDocument document_;
    Tina::Editor::World3DAuthoringDocument document3D_;
    Tina::Editor::TileMapAuthoringDocument tileMapDocument_;
    Tina::Editor::Navigation2DAuthoringDocument navigationDocument_{};
    Tina::Editor::SpriteAnimationAuthoringDocument spriteAnimationDocument_;
    // Both schemas require nonzero IDs even for the initial blank documents.
    // Track their origin with the document, since any ID can be a real asset.
    // This is the origin of the history, not the binding of its current revision.
    bool tileMapFromBlank_ = !options_.autoDemo;
    bool animationUsesPlaceholderSprite_ = !options_.autoDemo;
    Tina::Editor::Fx2DAuthoringDocument fx2DDocument_;
    std::optional<Tina::Editor::EditorPlaySession> playSession_{};
    struct World2DPlayOwner final {
        std::optional<Tina::Asset::AssetSystem> emptyAssets;
#if defined(TINA_HAS_PHYSICS2D)
        std::optional<Tina::Physics2D::PhysicsWorld2D> physics;
#endif
        Tina::Gameplay2D::Scene2DRuntime runtime;
    };
    std::unique_ptr<World2DPlayOwner> playWorld2D_;
    struct World3DPlayOwner final {
#if defined(TINA_HAS_PHYSICS3D)
        std::optional<Tina::Physics3D::PhysicsWorld3D> physics;
#endif
        Tina::Gameplay3D::Scene3DRuntime runtime;
    };
    std::unique_ptr<World3DPlayOwner> playWorld3D_;
    u64 play3DAnimationEvents_ = 0;
    u64 play3DContactEvents_ = 0;
    Tina::Editor::EditorDocumentKey world2DDocumentOwnerKey_{
        .kind = Tina::Editor::EditorDocumentKind::World2D,
    };
    Tina::Editor::EditorDocumentKey world3DDocumentOwnerKey_{
        .kind = Tina::Editor::EditorDocumentKind::World3D,
    };
    Tina::Editor::EditorDocumentKey tileMapDocumentOwnerKey_{
        .kind = Tina::Editor::EditorDocumentKind::TileMap2D,
        .assetId = editorAssetId(0x42U),
    };
    Tina::Editor::EditorDocumentKey spriteAnimationDocumentOwnerKey_{
        .kind = Tina::Editor::EditorDocumentKind::SpriteAnimation2D,
        .assetId = editorAssetId(0x50U),
    };
    Tina::Editor::EditorDocumentKey fx2DDocumentOwnerKey_{
        .kind = Tina::Editor::EditorDocumentKind::Fx2D,
    };
    WorkspaceMode workspaceMode_ = WorkspaceMode::World2D;
    EditorDocumentSessionStore documentSessions_;
    Tina::Editor::ProjectAssetBrowserModel projectAssets_;
    std::vector<EditorAssetMetadataRecord> assetMetadata_{};
    Tina::Editor::EditorDocumentTabs documentTabs_;
    std::optional<Tina::Editor::EditorProjectWorkspace> pendingProjectSwitch_{};
    // Retain the exact snapshot inputs while Browser/document adoption retries.
    std::optional<ResolvedEditorProjectCatalog> publishedProjectCatalog_{};
    bool projectSwitchBlockedByDirty_ = false;
    std::optional<Tina::Editor::EditorProjectWorkspace> activeProjectWorkspace_{};
    EditorSettings editorSettings_{};
    std::optional<u32> pendingRecentProjectIndex_{};
    std::string temporaryProjectRootUtf8_{};
    struct TemporaryProjectMigration final {
        std::stop_source stop{};
        std::unique_ptr<Tina::EditorApp::Detail::EditorProjectCatalogLock> sourceLock;
        std::string targetRoot;
        std::string sourceCatalog;
        std::string authoringCatalog;
    };
    std::optional<TemporaryProjectMigration> temporaryProjectMigration_{};
    // Destroy the async copy before its source lock even during unwinding.
    std::future<Tina::Core::Status> temporaryProjectCopy_{};
    bool preserveTemporaryProject_ = false;
    EditorAssetResources& assetResources_;
    // Host-lifetime borrow recorded in onEnter. The Editor is always the top state,
    // and EngineHost destroys the device only after onExit, so every non-phase
    // helper below (preview bindings, icon atlas, RGBA capture) may use it.
    Tina::Render::IRenderDevice* device_ = nullptr;
    // Host-lifetime borrow recorded in onEnter, same rules as device_ above.
    // Null on a platform with no clipboard, which is a permanent property of the
    // host: the context-menu gating below reads it once per frame instead of
    // discovering the absence only after the user picks Copy.
    Tina::Platform::IClipboard* clipboard_ = nullptr;
    Tina::Platform::IShellReveal* shellReveal_ = nullptr;
    enum class SceneClipboardKind : u8 {
        Empty = 0,
        World2D = 1,
        World3D = 2,
    };
    SceneClipboardKind sceneClipboardKind_ = SceneClipboardKind::Empty;
    std::vector<Tina::AssetFormat::World2DEntityDesc> sceneClipboardWorld2D_{};
    std::vector<Tina::AssetFormat::PrefabNodeDesc> sceneClipboardWorld3D_{};
    // Declare the transaction first so the service joins any cancellation
    // using it before destruction releases the project lock.
    std::optional<Tina::EditorApp::Detail::EditorSourceImportTransaction> sourceImportTransaction_{};
    Tina::EditorApp::Detail::EditorSourceImportService sourceImportService_;
    // Exclusive borrow of the transaction after publication. Join before
    // releasing its project lock, including during stack unwinding.
    std::future<SourceImportCleanup> sourceImportCleanup_;
    std::stop_source sourceImportPreflightStop_{std::nostopstate};
    std::future<SourceImportPreflight> sourceImportPreflight_;
    std::optional<Tina::PlatformEventSubscription> platformEventSubscription_{};
    std::vector<PendingFileDrop> pendingFileDrops_{};
    std::optional<ViewportImagePlacement> importingPlacement_{};
    std::optional<ViewportImagePlacement> committedPlacement_{};
    Tina::Core::usize queuedFileDropBytes_ = 0;
    std::string_view fileDropRejection_{};
    bool fileDropFeedbackDirty_ = false;
    Tina::EditorApp::Detail::EditorSourceImportPhase fileDropFeedbackPhase_{};
    FileDropFeedbackState fileDropFeedbackState_ =
        FileDropFeedbackState::Hidden;
    std::string fileDropFeedbackDetail_{};
    Tina::Core::SteadyMonotonicClock fileDropFeedbackClock_{};
    Tina::Core::MonotonicTimePoint fileDropFeedbackStarted_{};
    bool hierarchyRefreshPending_ = false;
    std::vector<Tina::EditorApp::Detail::EditorSourceImportUnit> sourceImportUnits_{};
    std::vector<Tina::Asset::SourceImportPipelineUnitOutput>
        sourceImportUnitOutputs_{};
    std::vector<EditorAssetImportHistoryEntry> assetImportHistory_{};
    EditorAssetImportStatus activeImportStatus_ = EditorAssetImportStatus::Committed;
    SourceImportRetry sourceImportRetry_{};
    std::future<void> sourceImportRetirement_;
    // While staging, project switching and Catalog replacement are blocked.
    // Join before destroying the immutable project, metadata, retry or service.
    std::stop_source sourceImportStartupStop_{std::nostopstate};
    std::future<std::unique_ptr<SourceImportStartup>> sourceImportStartup_;
    SourceImportFiles pendingSourceImportFiles_{};
    Detail::EditorSourceWatch sourceWatch_;
    std::future<Core::Result<std::string>> catalogExport_;
    bool autoImport_ = true;
    std::chrono::steady_clock::time_point nextSourceWatchPoll_{};
    std::string sourceWatchWarning_;
    std::string sourceImportPendingAuthoringRootUtf8_{};
    // Keep the old Browser and outputs on the owner for one retirement task
    // with the old units and retry request after publication.
    RetiredSourceImport sourceImportRetired_;
    // Join before destroying the borrowed editing path, Ready, transaction or project.
    std::future<Core::Status> sourceImportPublication_;
    bool sourceImportOverlayPrepared_ = false;
    bool sourceImportDirtyGateReported_ = false;
    Tina::Core::usize sourceImportFileCursor_ = 0;
    std::chrono::steady_clock::time_point sourceImportFilesCheckedAt_{};
    bool sourceImportStartPending_ = false;
    bool retrySourceImportPending_ = false;
    bool cancelSourceImportPending_ = false;
    bool sourceImportPublishPending_ = false;
    std::chrono::steady_clock::time_point sourceImportRetryAt_{};
    Tina::EditorApp::Detail::EditorSourceImportPhase sourceImportObservedPhase_ =
        Tina::EditorApp::Detail::EditorSourceImportPhase::Idle;
    Tina::EditorApp::Detail::EditorFileDialog fileDialog_{};
    EditorIconResources iconResources_{};
    EditorCompositeImageResolver imageResolver_{};
    Tina::PrimaryWindowUIImageResolverRegistration imageResolverRegistration_{};
    Tina::UI::UIRootOwner uiRoot_{};
    enum SearchFieldIndex : Tina::Core::usize {
        HierarchySearchField,
        ProjectAssetSearchField,
        SceneAddSearchField,
        SpriteAssetPickerSearchField,
        CommandPaletteSearchField,
        SearchFieldCount,
    };
    std::array<UI::UISearchFieldParts, SearchFieldCount> searchFields_{};
    UI::UINodeId pendingSearchClear_{};
    bool pendingProjectAssetFilterReset_ = false;
    UI::UINodeId hierarchyTree_{};
    UI::UINodeId hierarchyCount_{};
    UI::UINodeId hierarchySearchInput_{};
    UI::UINodeId hierarchyRenameInput_{};
    UI::UIRoutedPointerListenerToken hierarchyRenamePointerListener_{};
    UI::UINodeId hierarchyDropIndicator_{};
    UI::UINodeId hierarchyPreselectionNode_{};
    UI::UILayoutStyle hierarchyDropIndicatorLayout_{};
    UI::UINodeId projectAssetList_{};
    UI::UINodeId tilePaletteGrid_{};
    UI::UILayoutStyle tilePaletteGridLayout_{};
    UI::UINodeId projectAssetCount_{};
    UI::UINodeId projectAssetBreadcrumb_{};
    UI::UINodeId projectAssetTools_{};
    UI::UILayoutStyle projectAssetToolsLayout_{};
    UI::UINodeId projectAssetSummary_{};
    UI::UINodeId projectAssetSummaryDetail_{};
    UI::UINodeId projectAssetSearchInput_{};
    UI::UINodeId projectAssetTypeDropdown_{};
    UI::UINodeId projectAssetTypeDropdownPopup_{};
    UI::UINodeId projectAssetEmptyState_{};
    UI::UILayoutStyle projectAssetEmptyStateLayout_{};
    UI::UINodeId projectAssetEmptyStateTitle_{};
    UI::UINodeId projectAssetEmptyStateText_{};
    UI::UINodeId projectAssetEmptyStateAction_{};
    UI::UINodeId projectAssetStartCenter_{};
    UI::UILayoutStyle projectAssetStartCenterLayout_{};
    UI::UINodeId projectAssetStartCenterTitle_{};
    UI::UINodeId projectAssetStartCenterSubtitle_{};
    UI::UINodeId projectAssetStartCenterActions_{};
    UI::UINodeId projectAssetStartCenterNewButton_{};
    UI::UINodeId projectAssetStartCenterOpenButton_{};
    UI::UINodeId projectAssetStartCenterImportButton_{};
    UI::UINodeId projectAssetStartCenterRecent_{};
    std::array<UI::UINodeId, RecentProjectCapacity> recentProjectButtons_{};
    UI::UINodeId fileDropFeedbackRoot_{};
    UI::UILayoutStyle fileDropFeedbackRootLayout_{};
    UI::UINodeId fileDropFeedbackSurface_{};
    UI::UILayoutStyle fileDropFeedbackSurfaceLayout_{};
    UI::UINodeId fileDropFeedbackStateText_{};
    UI::UINodeId fileDropFeedbackMessage_{};
    std::array<UI::UIStraightSrgba8Color, 6> fileDropFeedbackToneColors_{};
    UI::UILayoutStyle fileDropFeedbackProgressLayout_{};
    UI::UINodeId fileDropFeedbackProgress_{};
    UI::UINodeId projectAssetActivity_{};
    UI::UILayoutStyle projectAssetActivityLayout_{};
    UI::UINodeId projectAssetActivityText_{};
    UI::UINodeId projectAssetActivityProgress_{};
    UI::UINodeId cancelSourceImportButton_{};
    UI::UINodeId projectAssetImportCallout_{};
    UI::UILayoutStyle projectAssetImportCalloutLayout_{};
    UI::UINodeId projectAssetImportFailureText_{};
    UI::UINodeId retrySourceImportButton_{};
    UI::UINodeId openImportOutputButton_{};
    UI::UINodeId sourceImportSection_{};
    UI::UILayoutStyle sourceImportSectionLayout_{};
    UI::UINodeId sourceImportDetails_{};
    UI::UILayoutStyle sourceImportDetailsLayout_{};
    UI::UINodeId sourceImportExpandButtonRoot_{};
    UI::UILayoutStyle sourceImportExpandButtonRootLayout_{};
    UI::UINodeId sourceImportExpandButton_{};
    UI::UINodeId sourceImportCollapseButtonRoot_{};
    UI::UILayoutStyle sourceImportCollapseButtonRootLayout_{};
    UI::UINodeId sourceImportCollapseButton_{};
    UI::UINodeId sourceImportGrid_{};
    UI::UINodeId sourceImportCount_{};
    UI::UINodeId inspectorScroll_{};
    UI::UINodeId inspectorContent_{};
    UI::UILayoutStyle inspectorContentLayout_{};
    UI::UINodeId inspectorEmptyState_{};
    UI::UILayoutStyle inspectorEmptyStateLayout_{};
    UI::UINodeId inspectorMode_{};
    UI::UINodeId inspectorDirtyBadge_{};
    UI::UILayoutStyle inspectorDirtyBadgeLayout_{};
    UI::UINodeId inspectorIcon_{};
    UI::UINodeId inspectorName_{};
    UI::UINodeId inspectorKind_{};
    EditorBreadcrumb inspectorPath_{};
    std::optional<InspectorNavigation> inspectorParentTarget_{};
    std::optional<InspectorNavigation> pendingInspectorNavigation_{};
    UI::UINodeId inspectorAssetRow_{};
    UI::UILayoutStyle inspectorAssetRowLayout_{};
    UI::UINodeId inspectorAssetPath_{};
    UI::UINodeId inspectorDependencySummary_{};
    UI::UINodeId inspectorDependencyList_{};
    UI::UINodeId viewportPreviewLayer_{};
    UI::UINodeId viewportStatusText_{};
    std::array<UI::UINodeId, ViewportGridVisualNodeCapacity>
        viewportGridNodes_{};
    std::array<UI::UINodeId, ViewportGizmoVisualNodeCapacity>
        viewportGizmoVisualNodes_{};
    std::array<UI::UINodeId, ViewportPreselectionVisualNodeCapacity>
        viewportPreselectionVisualNodes_{};
    std::array<UI::UINodeId, ViewportCollisionShapeVisualNodeCapacity>
        viewportCollisionShapeVisualNodes_{};
    UI::UINodeId viewportOrientationCompass_{};
    std::array<UI::UINodeId, ViewportOrientationOrbLayerCount>
        viewportOrientationOrbLayers_{};
    std::array<UI::UILayoutStyle, ViewportOrientationOrbLayerCount>
        viewportOrientationOrbLayerLayouts_{};
    std::array<UI::UINodeId, ViewportOrientationAxisCount>
        viewportOrientationAxisLines_{};
    std::array<UI::UINodeId, ViewportOrientationAxisCount>
        viewportOrientationAxisEndpoints_{};
    std::array<UI::UINodeId, ViewportOrientationAxisCount>
        viewportOrientationAxisLabels_{};
    UI::UINodeId viewportMarqueeNode_{};
    std::array<UI::UINodeId, TileBrushCursorVisualNodeCapacity>
        viewportTileCursorNodes_{};
    Tina::Core::usize viewportTileCursorVisibleNodeCount_ = 0;
    UI::UINodeId inspectorTransformHeader_{};
    UI::UILayoutStyle inspectorTransformHeaderLayout_{};
    UI::UINodeId inspectorPositionX_{};
    UI::UINodeId inspectorPositionY_{};
    UI::UINodeId inspectorPositionZ_{};
    UI::UINodeId inspectorParentStableId_{};
    UI::UINodeId inspectorRotationX_{};
    UI::UINodeId inspectorRotationY_{};
    UI::UINodeId inspectorRotationZ_{};
    UI::UINodeId inspectorScaleX_{};
    UI::UINodeId inspectorScaleY_{};
    UI::UINodeId inspectorScaleZ_{};
    struct InspectorLayoutNodeUi final {
        UI::UINodeId root{};
        UI::UILayoutStyle layout{};
    };
    UI::UINodeId inspectorTransformFields_{};
    UI::UILayoutStyle inspectorTransformFieldsLayout_{};
    UI::UINodeId inspectorTransformError_{};
    UI::UILayoutStyle inspectorTransformErrorLayout_{};
    std::string inspectorTransformErrorUtf8_{};
    u32 inspectorTransformErrorStableId_ = 0U;
    std::array<InspectorLayoutNodeUi, 3> inspectorTransformValueGrids_{};
    WorkspaceMode inspectorTransformGridWorkspace_ = WorkspaceMode::World2D;
    std::array<InspectorLayoutNodeUi, 9> inspectorTransformAxisFields_{};
    InspectorLayoutNodeUi inspectorHierarchyHeaderUi_{};
    InspectorLayoutNodeUi inspectorHierarchyParentRowUi_{};
    InspectorLayoutNodeUi inspectorHierarchyApplyParentUi_{};
    InspectorLayoutNodeUi inspectorTileMapHeaderUi_{};
    InspectorLayoutNodeUi inspectorTileMapStatusUi_{};
    InspectorLayoutNodeUi tileLayerList_{};
    InspectorLayoutNodeUi tileObjectList_{};
    std::array<InspectorLayoutNodeUi, 4> tileObjectRowsUi_{};
    UI::UINodeId tilePointButton_{}, tileRectangleButton_{}, deleteTileObjectButton_{};
    UI::UINodeId tileObjectName_{}, tileObjectArchetype_{}, toggleTileObjectButton_{};
    UI::UINodeId tileObjectOverlay_{};
    std::array<InspectorLayoutNodeUi, 6> inspectorTileMapActionRows_{};
    InspectorLayoutNodeUi tilesetSourceRow_{};
    InspectorLayoutNodeUi tilesetSizeRow_{};
    UI::UINodeId tilesetSourceLabel_{};
    UI::UINodeId tilesetWidth_{};
    UI::UINodeId tilesetHeight_{};
    UI::UINodeId bindTilesetButton_{};
    UI::UINodeId editTileSolidsButton_{}, tileSolidsGrid_{}, tileSolidsStatus_{};
    UI::UIDialogParts tileSolidsDialog_{};
    std::optional<TileSolidsDraft> tileSolids_{};
    bool tilePaletteLocalGrid_ = false;
    std::string_view tileSolidsUnavailableReason_{};
    Core::AssetId observedTilesetSource_{};
    std::string_view tilesetUnavailableReason_{};
    UI::UINodeId tileMapStatus_{};
    UI::UINodeId leftDockSplitView_{};
    UI::UINodeId leftDock_{};
    UI::UINodeId leftDockSplitter_{};
    UI::UINodeId inspectorSplitView_{};
    UI::UINodeId inspectorDock_{};
    UI::UINodeId inspectorSplitter_{};
    UI::UINodeId bottomPanelSplitView_{};
    UI::UILayoutStyle leftDockLayout_{};
    UI::UILayoutStyle leftDockSplitterLayout_{};
    UI::UILayoutStyle inspectorDockLayout_{};
    UI::UILayoutStyle inspectorSplitterLayout_{};
    UI::UINodeId bottomPanelSplitter_{};
    UI::UINodeId bottomPanelHost_{};
    UI::UINodeId animationPanel_{};
    UI::UINodeId outputPanel_{};
    UI::UINodeId historyPanel_{};
    UI::UINodeId historyList_{};
    UI::UINodeId historySummary_{};
    UI::UINodeId layoutDebugPanel_{};
    UI::UINodeId layoutDebugHeader_{};
    UI::UINodeId layoutDebugResizeHandle_{};
    UI::UINodeId outputGrid_{};
    std::array<UI::UINodeId, 4> outputFilterButtons_{};
    UI::UINodeId outputClearButton_{};
    UI::UINodeId outputDetailsToggleButton_{};
    UI::UINodeId outputLocateButton_{};
    UI::UINodeId outputSummary_{};
    UI::UINodeId outputDetails_{};
    UI::UILayoutStyle outputDetailsLayout_{};
    UI::UILogicalRect outputGridRect_{};
    UI::UIDataGridMetrics outputGridMetrics_{};
    UI::UIDataGridStyle outputGridStyle_{};
    std::array<UI::UIRoutedPointerListenerToken, 3> outputPointerListeners_{};
    UI::UILayoutStyle bottomPanelSplitterLayout_{};
    UI::UILayoutStyle bottomPanelHostLayout_{};
    UI::UILayoutStyle animationPanelLayout_{};
    UI::UILayoutStyle outputPanelLayout_{};
    UI::UILayoutStyle historyPanelLayout_{};
    UI::UILayoutStyle layoutDebugPanelLayout_{};
    UI::UILayoutStyle layoutDebugResizeHandleLayout_{};
    UI::UINodeId leftDockCollapseButton_{};
    UI::UINodeId inspectorCollapseButton_{};
    UI::UINodeId animationCollapseButton_{};
    UI::UINodeId outputCollapseButton_{};
    UI::UINodeId historyCollapseButton_{};
    UI::UINodeId layoutDebugCollapseButton_{};
    std::array<UI::UINodeId, BottomPanels.size()> bottomPanelButtons_{};
    UI::UINodeId performancePanel_{};
    UI::UINodeId performanceCollapseButton_{};
    UI::UILayoutStyle performancePanelLayout_{};
    static constexpr Tina::Core::usize PerformanceHistoryCapacity = 240;
    static constexpr Tina::Core::usize PerformanceReadoutCount = 38;
    static constexpr float PerformanceGraphWidth = 240.0F;
    static constexpr float PerformanceGraphHeight = 52.0F;
    std::array<UI::UINodeId, PerformanceReadoutCount> performanceReadouts_{};
    std::array<std::string, PerformanceReadoutCount> performancePublishedText_{};
    UI::UINodeId performanceGraph_{};
    std::array<double, PerformanceHistoryCapacity> performanceFrameMilliseconds_{};
    Tina::Core::usize performanceFrameWriteIndex_ = 0;
    Tina::Core::usize performanceFrameCount_ = 0;
    bool performanceRefreshPending_ = true;
    UI::UINodeId layoutDebugStatusButton_{};
    UI::UINodeId layoutDebugShowAllButton_{};
    UI::UINodeId layoutDebugPickButton_{};
    UI::UINodeId layoutDebugSummary_{};
    UI::UINodeId layoutDebugTree_{};
    std::array<UI::UINodeId, LayoutDebugDetailRowCount>
        layoutDebugDetailLabels_{};
    UI::UIRoutedPointerListenerToken layoutDebugPickPointerListener_{};
    std::array<UI::UIRoutedPointerListenerToken, 4>
        layoutDebugWindowPointerListeners_{};
    UI::UILogicalRect layoutDebugPanelRect_{};
    UI::UILogicalRect layoutDebugHeaderRect_{};
    UI::UILogicalRect layoutDebugResizeHandleRect_{};
    UI::UILogicalRect layoutDebugViewportRect_{};
    std::array<UI::UILogicalRect, 3> layoutDebugActionRects_{};
    UI::UILogicalPoint layoutDebugWindowPointerStart_{};
    UI::UILogicalRect layoutDebugWindowInitialRect_{};
    UI::UILogicalPoint layoutDebugTransientOffset_{};
    Tina::Platform::PointerId layoutDebugWindowPointer_{};
    bool layoutDebugWindowDragActive_ = false;
    bool layoutDebugWindowResizeActive_ = false;
    // Moving/resizing the debugger only changes the excluded overlay subtree.
    // Keep the expensive tree projection stable until the interaction ends.
    bool layoutDebugWindowMoveProjectionSkip_ = false;
    bool layoutDebugProfileMutationPendingCommit_ = false;
    bool layoutDebugProfileCommittedStatisticsPending_ = false;
    u64 layoutDebugProfileMutationIndex_ = 0;
    bool layoutDebugWindowStyleDirty_ = false;
    UI::UINodeId animationStatus_{};
    UI::UINodeId animationSelection_{};
    UI::UINodeId animationTimelineScale_{};
    UI::UINodeId animationHoverTime_{};
    UI::UILayoutStyle animationHoverTimeLayout_{};
    UI::UINodeId animationPlayhead_{};
    UI::UINodeId animationEventPosition_{};
    UI::UINodeId statusDocument_{};
    UI::UINodeId statusPreview_{};
    UI::UINodeId statusSelection_{};
    UI::UINodeId statusTask_{};
    UI::UINodeId statusCatalog_{};
    UI::UINodeId statusActivity_{};
    // The frame-rate readout is quantized and rate limited. A full-precision
    // per-frame string differs every frame, and setText would then dirty layout
    // and paint on every idle frame just to publish it.
    double statusFrameMetricElapsedSeconds_ = 0.0;
    u64 statusFrameMetricFrames_ = 0;
    double statusFrameMetricFps_ = 0.0;
    double statusFrameMetricMilliseconds_ = 0.0;
    bool statusFrameMetricValid_ = false;
    std::optional<std::pair<double, double>> publishedFrameMetrics_{};
    std::string_view publishedTaskText_{};
    std::string_view publishedCatalogText_{};
    UI::UIDialogParts sceneAddDialog_{};
    UI::UINodeId sceneAddParentLabel_{};
    // Sprite tint and flip live outside the numeric field table: colour needs the
    // hex text edit + swatch, and flips are booleans. Both were already supported
    // by EditorNodePropertyOperations before the Inspector surfaced them.
    UI::UINodeId spriteFlipXSwitch_{};
    UI::UINodeId spriteFlipYSwitch_{};
    UI::UINodeId spriteBlendModeDropdown_{};
    std::array<UI::UINodeId, 2> spriteBlendModeItems_{};
    UI::UINodeId audioLoopRow_{};
    UI::UILayoutStyle audioLoopRowLayout_{};
    UI::UINodeId audioLoopSwitch_{};
    UI::UINodeId audioPreviewRow_{};
    UI::UILayoutStyle audioPreviewRowLayout_{};
    UI::UINodeId audioPreviewPlayButton_{};
    UI::UINodeId audioPreviewStopButton_{};
    UI::UINodeId audioPreviewStatus_{};
    struct AudioInspectorInfo final {
        Tina::Core::AssetId assetId{};
        Tina::Core::ContentHash contentHash{};
        u32 sampleRate = 0;
        bool streaming = false;
    };
    AudioInspectorInfo audioInspectorInfo_{};
    struct AudioSelection final {
        u64 revision = 0;
        u32 stableId = 0;
        std::optional<AudioPreviewTarget> target{};
    };
    mutable AudioSelection audioSelection_{};
    Tina::Audio::AudioEngine* audioPreviewEngine_ = nullptr;
    Tina::Audio::AudioVoiceId audioPreviewVoice_{};
    // Keep the package mapping alive until the voice and the decoder have retired.
    Tina::Asset::CookedAssetFile audioPreviewFile_{};
    bool audioPreviewStopQueued_ = false;
    std::optional<Tina::Audio::EncodedPcmStreamer> audioPreviewStreamer_{};
    // Preserve the clicked clip until the command runs, then across mixer retirement.
    std::optional<AudioPreviewTarget> queuedAudioPreview_{};
    std::optional<AudioPreviewTarget> pendingAudioPreviewPlay_{};
    bool pendingAudioPreviewStop_ = false;
    bool audioPreviewUiDirty_ = true;
    std::string_view displayedAudioPreviewBlockReason_{};
#if defined(TINA_EDITOR_AUDIO_MINIAUDIO)
    std::optional<Tina::Audio::MiniaudioDevice> audioPreviewDevice_{};
    void closeAudioPreviewDevice() noexcept;
    bool audioPreviewDeviceFailed_ = false;
    double audioPreviewIdleSeconds_ = 0.0;
    double audioDeviceRetrySeconds_ = 0.0;
#endif
    EditorSearchPicker sceneAddPicker_{};
    bool sceneAddCanCreate_ = false;
    UI::UINodeId sceneAddDescription_{};
    UI::UINodeId sceneAddCreateButton_{};
    UI::UINodeId sceneAddCancelButton_{};
    // Clicking the Inspector resource slot opens this picker. Drag-and-drop from
    // Project Assets stays supported; the picker exists so the binding is
    // reachable without discovering the drag gesture. It reuses the same
    // ProjectAssetBrowserModel rows filtered to Sprite/Texture2D.
    UI::UIDialogParts spriteAssetPickerDialog_{};
    EditorSearchPicker spriteAssetPicker_{};
    UI::UINodeId spriteAssetPickerStatus_{};
    UI::UINodeId spriteAssetPickerConfirmButton_{};
    UI::UINodeId spriteAssetPickerCancelButton_{};
    std::string spriteAssetPickerStatusUtf8_{};
    std::vector<Tina::Core::AssetId> spriteAssetPickerIds_{};
    Tina::Core::AssetId spriteAssetPickerSelectedAssetId_{};
    Tina::Editor::EditorDocumentKey spriteAssetPickerDocument_{};
    u64 spriteAssetPickerRevision_ = 0;
    u32 spriteAssetPickerTargetStableId_ = 0;
    bool spriteAssetPickerWorld3D_ = false;
    bool spriteAssetPickerFx2D_ = false;
    // Invalid means the Sprite2D case, which uniquely accepts two kinds
    // (Sprite or a directly bound Texture2D). Any other value is a resource node
    // that accepts exactly its declared kind.
    Tina::AssetFormat::AssetKind spriteAssetPickerKind_ =
        Tina::AssetFormat::AssetKind::Invalid;
    bool spriteAssetPickerVisible_ = false;
    bool spriteAssetPickerFocusPending_ = false;
    // One animator per AnimatedSprite2D entity in the play world. Built when Play
    // starts and released on stop, so editing never pays for them.
    struct PlayAnimatorBinding final {
        Tina::Scene::EntityId entity{};
        std::optional<Tina::Scene::SpriteAnimator2D> animator{};
    };
    std::vector<PlayAnimatorBinding> playAnimators_{};
    UI::UIDialogParts dirtyCloseDialog_{};
    UI::UINodeId dirtyCloseTitle_{};
    UI::UINodeId dirtyCloseMessage_{};
    UI::UINodeId dirtyClosePathInput_{};
    UI::UIDialogParts sceneDeleteDialog_{};
    UI::UIDialogParts projectAssetRemoveDialog_{};
    UI::UINodeId projectAssetRemoveSource_{};
    UI::UIDialogParts projectAssetRenameDialog_{};
    UI::UINodeId projectAssetRenameInput_{};
    UI::UIDialogParts projectAssetFolderDialog_{};
    UI::UINodeId projectAssetFolderInput_{};
    UI::UIDialogParts aboutDialog_{};
    UI::UIDialogParts preferencesDialog_{};
    UI::UINodeId preferencesAutosaveSwitch_{};
    UI::UINodeId preferencesAutosaveMinutes_{};
    std::array<UI::UINodeId, EditorSnapPreferences.size()> preferencesSnapInputs_{};
    UI::UINodeId preferencesMessage_{};
    UI::UIDialogParts commandPaletteDialog_{};
    UI::UINodeId commandPaletteSearchInput_{};
    EditorSearchResults commandPaletteResults_{};
    UI::UINodeId commandPaletteSummary_{};
    UI::UISnackbarHostParts snackbarParts_{};
    UI::UILayoutStyle snackbarRootLayout_{};
    UI::UILayoutStyle snackbarActionLayout_{};
    std::array<UI::UIStraightSrgba8Color, 4> snackbarToneColors_{};
    UI::UINodeId viewportMode_{};
    UI::UILayoutStyle viewportModeLayout_{};
    UI::UINodeId frameAllButton_{};
    struct NodePropertySectionUi final {
        UI::UICollapsibleSectionParts collapsible{};
        UI::UILayoutStyle rootLayout{};
        UI::UILayoutStyle indicatorLayout{};
        UI::UILayoutStyle contentLayout{};
        bool expanded = true;
        bool collapseUpdatePending = false;
        UI::UINodeId activeSwitch{};
        // Resource slot used by Sprite2D and AnimatedSprite2D rendering.
        // It is a real drop target, not a second selection/state model.
        UI::UINodeId resourceSlot{};
        UI::UINodeId resourceLabel{};
        UI::UINodeId resourceAssignButton{};
        // Rendering has 10 geometry/order values plus 8 float color channels.
        std::array<UI::UINodeId, 18> fields{};
        Tina::Core::usize fieldCount = 0;
        std::array<UI::UINodeId, 4> toggles{};
        Tina::Core::usize toggleCount = 0;
    };
    // Rendering, Camera, Light, Occlusion, Animation, Physics body, Physics
    // shape, Resource, and 3D Rendering.
    static constexpr Tina::Core::usize MeshPropertiesSectionIndex = 8;
    static constexpr Tina::Core::usize Physics3DPropertiesSectionIndex = 9;
    static constexpr Tina::Core::usize Animation3DPropertiesSectionIndex = 10;
    static constexpr Tina::Core::usize Camera3DPropertiesSectionIndex = 11;
    static constexpr Tina::Core::usize FxEmitterSectionIndex = 12;
    static constexpr Tina::Core::usize FxParticleSectionIndex = 13;
    static constexpr Tina::Core::usize FxTrailSectionIndex = 14;
    std::array<NodePropertySectionUi, 15> nodePropertySections_{};
    UI::UINodeId fxPreviewButtonsRow_{};
    UI::UILayoutStyle fxPreviewButtonsLayout_{};
    UI::UINodeId fxPreviewPlayButton_{};
    UI::UINodeId fxPreviewRestartButton_{};
    mutable std::optional<Tina::Scene::Fx2DInstance> fxPreview_{};
    u64 fxPreviewRevision_ = 0;
    bool fxPreviewPlaying_ = true;
    float fxTrailPhase_ = 0.0F;
    UI::UINodeId physics3DBodyDropdown_{};
    std::array<UI::UINodeId, 4> physics3DBodyItems_{};
    UI::UINodeId physics3DShapeDropdown_{};
    std::array<UI::UINodeId, 3> physics3DShapeItems_{};
    [[nodiscard]] Tina::Core::Result<Tina::Editor::EditorSceneOperationResult>
    applyGameplay3DPropertyCommand(Tina::PrimaryWindowUITreeUpdater& tree,
        EditorCommand command, std::span<const u32> ids);
    [[nodiscard]] Tina::Core::Status refreshGameplay3DPropertiesUi(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status applyFx2DPropertyCommand(
        Tina::PrimaryWindowUITreeUpdater& tree, EditorCommand command);
    [[nodiscard]] Tina::Core::Status refreshFx2DPropertiesUi(
        Tina::PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Tina::Core::Status rebuildFx2DPreview();
    [[nodiscard]] Tina::Core::Status tickFx2DPreview(Tina::Core::Duration delta);
    [[nodiscard]] Tina::Core::Status extractFx2DPreview(
        Tina::RenderSceneExtractionContext& context) const;
    InspectorFieldCommitState inspectorFieldEdit_{};
    UI::UINodeId lastNonInspectorFocus_{};
    UI::UINodeId pendingInspectorFieldSubmit_{};
    std::optional<EditorCommand> pendingInspectorBlur_{};
    bool saveActionsRefreshPending_ = false;
    struct InspectorPointLightColorChannelRequest final {
        UI::UIColorPickerChannel channel = UI::UIColorPickerChannel::Red;
        float value = 0.0F;
    };
    UI::UIColorFieldParts pointLightColorField_{};    UI::UIColorPickerParts pointLightColorPicker_{};
    UI::UILayoutStyle pointLightColorPickerLayout_{};
    UI::UIStraightSrgba8Color pointLightColorValue_{UI::rgba8(255, 255, 255)};
    std::optional<InspectorPointLightColorChannelRequest>
        pendingPointLightColorChannel_{};
    bool pointLightColorPickerVisible_ = false;
    bool pendingPointLightColorPickerToggle_ = false;
    bool pointLightColorMixed_ = false;
    UI::UINodeId playButton_{};
    UI::UINodeId pauseButton_{};
    UI::UINodeId stepButton_{};
    UI::UINodeId stopButton_{};
    std::array<UI::UINodeId, MainMenuCount> mainMenuAnchors_{};
    std::array<UI::UINodeId, MainMenuCount> mainMenus_{};
    UI::UINodeId hierarchyContextMenu_{};
    UI::UINodeId hierarchyContextRenameItem_{};
    UI::UINodeId hierarchyContextMoveUpItem_{};
    UI::UINodeId hierarchyContextMoveDownItem_{};
    UI::UINodeId hierarchyContextMoveToRootItem_{};
    UI::UINodeId hierarchyContextCopyItem_{};
    UI::UINodeId hierarchyContextPasteItem_{};
    UI::UINodeId hierarchyContextSaveTemplateItem_{};
    UI::UINodeId hierarchyContextPasteTemplateItem_{};
    UI::UINodeId hierarchyContextDeleteItem_{};
    UI::UINodeId viewportContextMenu_{};
    UI::UINodeId viewportContextRenameItem_{};
    UI::UINodeId viewportContextDuplicateItem_{};
    UI::UINodeId viewportContextDeleteItem_{};
    UI::UINodeId viewportContextFocusItem_{};
    UI::UINodeId viewportContextMoveToRootItem_{};
    UI::UINodeId viewportContextCreateItem_{};
    UI::UINodeId viewportContextPasteItem_{};
    UI::UINodeId viewportContextFrameAllItem_{};
    UI::UINodeId viewCameraPreviewMenuItem_{};
    UI::UINodeId viewportCameraPreviewOverlay_{};
    UI::UILayoutStyle viewportCameraPreviewLayout_{};
    UI::UINodeId viewportCameraPreviewLabel_{};
    UI::UINodeId projectAssetContextMenu_{};
    UI::UINodeId projectAssetContextInspectItem_{};
    UI::UINodeId projectAssetContextRenameItem_{};
    UI::UINodeId projectAssetContextNewFolderItem_{};
    UI::UINodeId projectAssetContextReimportItem_{};
    UI::UINodeId projectAssetContextLocateSourceItem_{};
    UI::UINodeId projectAssetContextCopyAssetIdItem_{};
    UI::UINodeId projectAssetContextCopySourcePathItem_{};
    UI::UINodeId projectAssetContextRevealDependenciesItem_{};
    UI::UINodeId projectAssetContextRemoveItem_{};
    std::array<UI::UINodeId, 2> workspaceModeButtons_{};
    std::array<UI::UINodeId, 2> viewportContextButtons_{};
    std::array<UI::UILayoutStyle, 2> viewportContextButtonLayouts_{};
    UI::UINodeId fileCreateProjectMenuItem_{};
    UI::UINodeId fileOpenProjectMenuItem_{};
    UI::UINodeId fileOpenRecentSubmenu_{};
    std::array<UI::UINodeId, RecentProjectCapacity> recentProjectMenuItems_{};
    UI::UINodeId fileImportSourceMenuItem_{};
    UI::UINodeId fileAutoImportMenuItem_{}, fileScanSourceMenuItem_{};
    UI::UINodeId filePublishCatalogMenuItem_{};
    UI::UINodeId fileImportStreamAudioMenuItem_{};
    UI::UINodeId fileSaveMenuItem_{};
    UI::UINodeId fileSaveAsMenuItem_{};
    UI::UINodeId fileCloseDocumentMenuItem_{};
    UI::UINodeId editUndoMenuItem_{};
    UI::UINodeId editRedoMenuItem_{};
    UI::UINodeId editCopyMenuItem_{};
    UI::UINodeId editPasteMenuItem_{};
    UI::UINodeId editSaveSubtreeTemplateMenuItem_{};
    UI::UINodeId editPasteSubtreeTemplateMenuItem_{};
    UI::UINodeId editDuplicateMenuItem_{};
    UI::UINodeId editDeleteMenuItem_{};
    UI::UINodeId editPreferencesMenuItem_{};
    UI::UINodeId viewWorkspaceSubmenu_{};
    std::array<UI::UINodeId, 2> viewWorkspaceMenuItems_{};
    std::array<UI::UINodeId, 2> viewPanelMenuItems_{};
    UI::UINodeId resetLayoutMenuItem_{};
    bool pendingLayoutReset_ = false;
    UI::UINodeId viewLayoutDebuggerMenuItem_{};
    UI::UINodeId viewFrameAllMenuItem_{};
    UI::UINodeId viewFocusSelectionMenuItem_{};
    UI::UINodeId helpCommandPaletteMenuItem_{};
    UI::UINodeId helpAboutMenuItem_{};
    std::array<UI::UINodeId, 1> selectToolButtons_{};
    std::array<UI::UINodeId, 1> translateToolButtons_{};
    std::array<UI::UINodeId, 1> rotateToolButtons_{};
    std::array<UI::UINodeId, 1> scaleToolButtons_{};
    UI::UINodeId orientationButton_{};
    UI::UINodeId snapButton_{};
    UI::UINodeId snapTooltip_{};
    std::array<UI::UINodeId, 3> marqueeModeButtons_{};
    struct ViewportToolGroup final {
        UI::UINodeId root{};
        UI::UILayoutStyle layout{};
    };
    ViewportToolGroup transformTools_{}, tileTools_{}, transformOptions_{}, marqueeOptions_{}, tileRegionOptions_{};
    std::array<UI::UINodeId, 3> tileRegionButtons_{};
    UI::UINodeId addEntityButton_{};
    UI::UINodeId duplicateEntityButton_{};
    UI::UINodeId deleteEntityButton_{};
    UI::UINodeId reparentEntityButton_{};
    UI::UINodeId focusEntityButton_{};
    UI::UINodeId tilePaintToolButton_{};
    UI::UINodeId tileEraseToolButton_{};
    UI::UINodeId resetTransformButton_{};
    UI::UINodeId undoButton_{};
    UI::UINodeId redoButton_{};
    UI::UINodeId saveButton_{};
    UI::UINodeId saveAsButton_{};
    UI::UINodeId openProjectAssetButton_{};
    UI::UINodeId refreshProjectCatalogButton_{};
    UI::UINodeId importSourceButton_{};
    UI::UINodeId removeSourceImportButton_{};
    UI::UINodeId closeDocumentButtonRoot_{};
    UI::UINodeId closeDocumentButton_{};
    UI::UILayoutStyle closeDocumentButtonLayout_{};
    UI::UINodeId documentTabsBar_{};
    UI::UILayoutStyle documentTabsBarLayout_{};
    std::array<UI::UINodeId, ProjectAssetTypeFilterCount>
        projectAssetTypeDropdownItems_{};
    std::array<UI::UINodeId, 2> projectAssetViewButtons_{};
    std::array<UI::UINodeId, DocumentTabSlots> documentTabButtons_{};
    UI::UINodeId paintTileButton_{};
    UI::UINodeId eraseTileButton_{};
    UI::UINodeId toggleTileLayerButton_{};
    UI::UINodeId tileLayerName_{};
    UI::UINodeId lockTileLayerButton_{};
    UI::UINodeId raiseTileLayerButton_{};
    UI::UINodeId lowerTileLayerButton_{};
    UI::UINodeId addTileLayerButton_{};
    UI::UINodeId addObjectLayerButton_{};
    UI::UINodeId cookTileMapButton_{};
    UI::UINodeId bakeNavigationButton_{};
    UI::UINodeId tileObjectBlockerButton_{};
    UI::UINodeId tileNavigationStatus_{};
    UI::UINodeId generateTileMapGameplayButton_{};
    UI::UINodeId animationModeButton_{};
    struct AnimationPlaybackButtonsUi final {
        UI::UIIconButtonParts play{};
        UI::UIIconButtonParts pause{};
        UI::UILayoutStyle layout{};
    } animationPlaybackButtons_{};
    UI::UINodeId animationCookButton_{};
    UI::UINodeId animationPreviousButton_{};
    UI::UINodeId animationNextButton_{};
    UI::UINodeId animationAddButton_{};
    UI::UINodeId animationDuplicateButton_{};
    UI::UINodeId animationDeleteButton_{};
    UI::UINodeId animationMoveLeftButton_{};
    UI::UINodeId animationMoveRightButton_{};
    UI::UINodeId animationCycleSpriteButton_{};
    UI::UINodeId animationDurationDecreaseButton_{};
    UI::UINodeId animationDurationIncreaseButton_{};
    UI::UINodeId animationEventPreviousButton_{};
    UI::UINodeId animationEventNextButton_{};
    UI::UINodeId animationEventTag_{};
    UI::UINodeId animationEventOffset_{};
    UI::UINodeId animationEventAddButton_{};
    UI::UINodeId animationEventApplyButton_{};
    UI::UINodeId animationEventRemoveButton_{};
    UI::UINodeId animationEventMarkerLabel_{};
    std::array<UI::UINodeId, AnimationVisibleFrameSlots> animationFrameButtons_{};
    std::array<UI::UINodeId, AnimationVisibleFrameSlots> animationEventMarkerButtons_{};
    std::optional<u32> animationHoveredFrameSlot_{};
    UI::UIRoutedPointerListenerToken animationTimelinePointerListener_{};
    UI::UITreeViewItemKey selectionKey_ = UI::InvalidUITreeViewItemKey;
    std::vector<EditorHierarchyRow> hierarchyRows_{};
    // One index in stable ID order and one in visible tree order. No per-row allocations.
    std::vector<u32> hierarchyById_{};
    std::vector<u32> visibleHierarchyRows_{};
    std::optional<Tina::Editor::EditorDocumentKey> hierarchyOwner_{};
    u32 hierarchyMatchCount_ = 0;
    u32 hierarchyFirstMatchStableId_ = 0;
    std::string hierarchyFilterUtf8_{};
    ProjectAssetViewMode projectAssetViewMode_ = ProjectAssetViewMode::Grid;
    std::optional<ProjectAssetViewMode> pendingProjectAssetViewMode_{};
    bool commandPaletteOpen_ = false;
    bool pendingCommandPaletteFocus_ = false;
    std::string commandPaletteFilterUtf8_{};
    struct CommandPaletteRow final {
        Tina::Core::usize catalogIndex = 0U;
        CommandAvailability availability{};
        std::string_view label{};
    };
    // Both catalog entries and availability reasons are literals. Keep every
    // borrowed ListView label stable across searches and availability changes.
    std::map<std::pair<Tina::Core::usize, std::string_view>, std::string> commandPaletteLabels_{};
    std::vector<CommandPaletteRow> commandPaletteRows_{};
    std::optional<u64> observedCommandPaletteSelectionIndex_{};
    ProjectAssetCommandTarget commandPaletteAsset_{};
    // Owns the Create Node description text whenever it is composed rather than
    // borrowed from the template registry; setText copies, but the buffer must
    // still outlive the call.
    std::string sceneAddDescriptionUtf8_{};
    UI::UILogicalRect hierarchyTreeRect_{};
    UI::UITreeViewMetrics hierarchyTreeMetrics_{};
    UI::UITreeViewStyle hierarchyTreeStyle_{};
    UI::UILogicalRect projectAssetListRect_{};
    UI::UILogicalRect projectAssetDropTargetRect_{};
    UI::UILayoutStyle projectAssetListLayout_{};
    UI::UIVirtualGridViewStyle projectAssetListStyle_{};
    bool projectAssetViewRevealPending_ = false;
    EditorDoubleClick<u32> hierarchyClick_{};
    Tina::Platform::PointerId hierarchyDragPointer_ = Tina::Platform::PrimaryPointerId;
    u32 hierarchyDragStableId_ = 0;
    bool hierarchyDragActive_ = false;
    UI::UILogicalPoint hierarchyDragStartPosition_{};
    UI::UILogicalPoint hierarchyDragCurrentPosition_{};
    u32 hierarchyDropIndicatorStableId_ = 0U;
    HierarchyDropIntent hierarchyDropIndicatorIntent_ = HierarchyDropIntent::Reparent;
    // Last intent published from the committed hierarchy snapshot. Pointer-up
    // consumes this value instead of re-deriving insertion semantics from a
    // potentially different layout/position.
    std::optional<HierarchyDropRequest> hierarchyPublishedDrop_{};
    std::optional<HierarchyRenameEdit> hierarchyRename_{};
    bool pendingHierarchyRenameShortcut_ = false;
    u32 hierarchyContextStableId_ = 0;
    struct ViewportContextClickState final {
        Tina::Platform::PointerId pointer{};
        UI::UILogicalPoint start{};
        u32 hitStableId = 0;
        bool active = false;
        bool dragged = false;
    };
    ViewportContextClickState viewportContextClick_{};
    bool pendingViewportContextMenuOpen_ = false;
    std::optional<u32> pendingSceneAddParentOverride_{};
    bool cameraPreviewEnabled_ = true;
    bool cameraPreviewActive_ = false;
    u32 observedCameraPreviewStableId_ = 0;
    std::optional<Tina::Editor::EditorViewport2DNavigationState>
        cameraPreviewNavigationRestore_{};
    std::optional<HierarchyDropRequest> pendingHierarchyDrop_{};
    std::array<UI::UIRoutedPointerListenerToken, 4>
        hierarchyPointerListeners_{};
    // Match the editor's platform input batch, plus a synthetic capture cancel.
    std::array<ProjectAssetPointerSample,
        Platform::PlatformFrameCapacityConfig::DefaultInputTransitionCapacity + 1U>
        projectAssetPointerSamples_{};
    Core::usize projectAssetPointerCount_ = 0;
    std::optional<ProjectAssetPointerCapture> projectAssetCapture_{};
    EditorDoubleClick<Tina::Core::AssetId> projectAssetClick_{};
    Tina::Core::AssetId projectAssetDragAssetId_{};
    Core::AssetId pendingProjectAssetContextHit_{};
    std::optional<ProjectAssetCommandTarget> projectAssetMenuTarget_{};
    bool projectAssetMenuBusy_ = false;
    bool dismissProjectAssetMenu_ = false;
    bool projectAssetPointerDownPreservedNodeInspector_ = false;
    std::optional<ProjectAssetDropRequest> pendingProjectAssetDrop_{};
    bool preserveNodeInspectorOnProjectAssetSelection_ = false;
    std::optional<ProjectAssetRemoveConfirmation>
        pendingProjectAssetRemoveConfirmation_{};
    bool pendingProjectAssetRemoveDialogFocus_ = false;
    std::optional<ProjectAssetNameEdit> projectAssetNameEdit_{};
    std::array<UI::UIRoutedPointerListenerToken, 4>
        projectAssetPointerListeners_{};
    UI::UILogicalRect inspectorSpriteResourceRect_{};
    bool projectAssetDragOverSpriteResource_ = false;
    bool projectAssetDragOverViewport_ = false;
    ViewportToolMode viewportToolMode_ = ViewportToolMode::Select;
    u32 hierarchyPreselectionStableId_ = 0U;
    u32 viewportPreselectionStableId_ = 0U;
    Tina::Editor::EditorTransformGizmo viewportTransformGizmo_{};
    ViewportTransformTransaction viewportGizmo_{};
    Tina::Core::usize viewportGizmoVisibleNodeCount_ = 0;
    std::optional<ViewportOrientationCompassVisualState>
        viewportOrientationCompassVisualState_{};
    ViewportNavigationDrag viewportNavigationDrag_{};
    ViewportMarqueeTransaction viewportMarquee_{};
    Tina::Editor::EditorMarqueeSelectionMode marqueeSelectionMode_ =
        Tina::Editor::EditorMarqueeSelectionMode::Replace;
    std::array<u64, Tina::Editor::EditorMarqueeSelectionCapacity>
        viewportSelectedEntityIds_{};
    Tina::Core::usize viewportSelectedEntityCount_ = 0;
    u64 viewportSelectionRevision_ = 0;
    bool preserveViewportSelectionOnHierarchyPublish_ = false;
    std::array<UI::UIRoutedPointerListenerToken, 5> viewportPointerListeners_{};
    std::array<UI::UIRoutedPointerListenerToken, 4>
        viewportOrientationCompassPointerBarrierListeners_{};
    bool queuedFirstSelection_ = false;
    bool pendingAutoTransformInput_ = false;
    u32 autoAuthoringStage_ = 0;
    UI::UILogicalPoint autoGizmoStart_{};
    UI::UILogicalPoint autoGizmoCenter_{};
    u64 automaticPlayStepBaseline_ = 0;
    u64 automaticDemoStartFrame_ = 0;
    mutable std::optional<Tina::Scene::World> previewWorld_{};
    mutable std::optional<Tina::Asset::TileMapInstance> previewTileMap_{};
    mutable Tina::Asset::TileMapSpriteScratch previewTileScratch_{assetResources_.memory};
    Tina::Asset::AssetHandle previewTilesetAsset_{};
    std::vector<Tina::AssetFormat::TileMapLayerId> previewTileMapLayerIds_{};
    u32 tileMapWidthCells_ = 0;
    u32 tileMapHeightCells_ = 0;
    u32 tileMapChunkSizeCells_ = 0;
    TileLayerSession tileLayers_{};
    TileNavigationLayers publishedNavigation_{};
    Core::AssetId publishedNavigationTileset_{};
    std::string_view navigationUnavailableReason_{};
    bool multipleBlockerLayers_ = false;
    float tileMapCellSize_ = 1.0F;
    u32 tileMapObjectCount_ = 0;
    std::vector<TileObjectRow> tileObjectRows_{};
    std::optional<AssetFormat::TileMapObjectKind> tileObjectPlacement_{};
    bool tileObjectRevealPending_ = false;
    std::vector<UI::UICanvasCommand> tileObjectCanvas_{};
    std::optional<TileObjectProjection> tileObjectProjection_{};
    std::vector<TileLayerRow> tileLayerRows_{};
    u64 tileLayerRowsRevision_ = 0;
    bool tileLayerRevealPending_ = false;
    u32 tileBrushX_ = 2;
    u32 tileBrushY_ = 2;
    Tina::Core::u16 selectedTileId_ = 1;
    std::array<Tina::AssetFormat::TilesetTileView, Tina::AssetFormat::TilesetWire::MaxTiles>
        tilePaletteTiles_{};
    std::array<std::string, Tina::AssetFormat::TilesetWire::MaxTiles> tilePaletteLabels_{};
    u32 tilePaletteTileCount_ = 0;
    UI::UIImageSource tilePaletteAtlas_{};
    u64 tilePaletteAtlasCatalog_ = 0;
    // The palette projection is rebuilt only when its inputs change. The
    // VirtualGridView invalidate path dirties Style unconditionally, which
    // would otherwise re-resolve every materialized row on every idle frame.
    Tina::Asset::AssetHandle observedTilePaletteTilesetAsset_{};
    Tina::Core::ContentHash observedTilePaletteTilesetHash_{};
    bool observedTilePaletteEditingContext_ = false;
    bool tilePaletteProjectionInitialized_ = false;
    // A pick takes effect at pointer-down. Publish its highlight and scroll once
    // the grid has the matching layout, before observing further grid edits.
    std::optional<u32> pendingTilePaletteReveal_{};
    std::string_view pendingTilePickFeedback_{};
    std::optional<Tina::Editor::TileMapAuthoringCellEdit> lastPaintedTile_{};
    ViewportTileBrushStroke tileStroke_{};
    TileRegionState tileRegion_{};
    // Reuse scratch storage across gestures. Pointer callbacks never allocate,
    // and consuming or cancelling a stroke only resets its small descriptor.
    std::array<Tina::Editor::TileMapAuthoringCellEdit, TileBrushStrokeCellCapacity>
        tileStrokeCells_{};
    std::bitset<TileBrushMapStride * TileBrushMapStride> tileStrokeVisited_{};
    // Cell under the pointer, refreshed on move. Drives the hover cursor; absent
    // means the pointer is off the map and no cursor is drawn.
    std::optional<Tina::Editor::TileMapAuthoringCellEdit> hoveredTileCell_{};
    std::vector<Tina::Scene::World2DEntityBinding> previewBindings_{};
    std::vector<World3DPreviewBinding> preview3DBindings_{};
    std::vector<World3DPreviewSkinnedPose> preview3DSkinnedPoses_{};
    Tina::Scene::EntityId previewCamera2D_{};
    Tina::Scene::EntityId previewCamera3D_{};
    std::optional<Tina::Asset::Sprite2DBindingRegistry> spriteBindings_{};
    // Catalog reload may replace the handles while preserving these IDs.
    std::vector<Tina::Core::AssetId> boundPreviewTextureIds_{};
    // Indices belong only to the current immutable Catalog. Scene edits may
    // promote a queued image to Ready before the thumbnail cursor reaches it.
    enum class PreviewState : Core::u8 { None, Required, Queued, Ready, Failed };
    std::vector<PreviewState> previewStates_{};
    std::vector<u32> previewThumbnails_{};
    // Finish binding the resident range [cursor, bindEnd) before the next load.
    Core::usize previewThumbnailCursor_ = 0;
    Core::usize previewThumbnailBindEnd_ = 0;
    Core::usize previewThumbnailRetryEnd_ = 0;
    u64 previewThumbnailPlanFrame_ = 0;
    std::optional<Tina::Asset::Mesh3DBindingRegistry> mesh3DBindings_{};
    // Owns the GpuShaderId and AssetLease of every cooked Shader the previewed
    // documents reach: a Sprite2D/Mesh3D component naming one, or a cooked mesh
    // naming its own default fragment stage.
    std::optional<Tina::Asset::ShaderBindingRegistry> shaderBindings_{};
    std::vector<Tina::Asset::AssetHandle> boundMeshAssets_{};
    std::vector<Tina::Asset::AssetHandle> boundMaterialAssets_{};
    std::vector<Tina::Asset::AssetHandle> boundShaderAssets_{};
    u64 previewResolvedSpriteCount_ = 0;
    u64 previewResolvedMeshCount_ = 0;
    u64 previewRevision_ = 0;
    Tina::EditorApp::Detail::EditorAnimationPreview animationPreview_{};
    u32 animationSelectedEventIndex_ = 0;
    bool previewAssetBindingsRefreshPending_ = false;
    // A source import can publish its Catalog before the runtime preview is
    // rebuilt. Retain this separately from pipeline failure state so a later
    // successful frame-boundary retry can restore the user-facing feedback.
    bool previewAssetBindingsFailureFeedbackPending_ = false;
    bool catalogRefreshPending_ = false;
    bool catalogRefreshPublished_ = false;
    bool projectBrowserUiRefreshPending_ = false;
    bool projectAssetItemsDirty_ = false;
    bool projectAssetUiDirty_ = true;
    bool projectAssetSelectionSyncPending_ = false;
    Tina::Core::AssetId projectAssetRevealTarget_{};
    bool sourceImportUiRefreshPending_ = false;
    bool sourceImportExpanded_ = false;
    bool sourceImportLastFailed_ = false;
    // Retains the bounded worker error for the persistent Project Assets
    // import callout. The previous Catalog remains the active data source.
    std::string sourceImportFailureMessageUtf8_{};
    bool sourceImportProfileSeen_ = false;
    bool sourceImportProfileActive_ = false;
    bool sourceImportProfileWorkerSampled_ = false;
    bool sourceImportProfileDeactivatePending_ = false;
    bool assetInspectorActive_ = false;
    bool pendingAnimationTimelineRefresh_ = false;
    std::optional<Tina::Editor::EditorViewportNavigation> viewportNavigation_{};
    Tina::Editor::EditorViewport2DNavigationState viewport2DSessionState_{
        .center = {.x = 0.0F, .y = 4.0F},
        .zoom = 1.0F,
    };
    Tina::Editor::EditorViewport3DNavigationState viewport3DSessionState_{
        .target = {.x = 0.0F, .y = 0.0F, .z = -1.0F},
        .distance = PreviewWorld3DCameraDistance,
    };
    Tina::Editor::EditorViewport2DNavigationState viewport2DFrameAllState_{
        .center = {.x = 0.0F, .y = 4.0F},
        .zoom = 1.0F,
    };
    Tina::Editor::EditorViewport3DNavigationState viewport3DFrameAllState_{
        .target = {.x = 0.0F, .y = 0.0F, .z = -1.0F},
        .distance = PreviewWorld3DCameraDistance,
    };
    std::optional<Tina::Editor::EditorViewport3DViewPreset>
        viewport3DViewPreset_{};
    bool viewportViewModeRefreshPending_ = false;
    bool viewport2DNavigationInitialized_ = false;
    bool viewport3DNavigationInitialized_ = false;
    std::array<
        Tina::Editor::EditorViewportNavigationInput,
        Tina::Editor::EditorViewportNavigationLimits::MaximumInputCommandsPerBatch>
        pendingViewportNavigationInputs_{};
    Tina::Core::usize pendingViewportNavigationCount_ = 0;
    bool viewportNavigationQueueOverflowed_ = false;
    Tina::Editor::EditorViewportGrid viewportGrid_{};
    Tina::Core::usize viewportGridVisibleNodeCount_ = 0;
    float viewportZoomPercent_ = 100.0F;
    UI::UILogicalRect viewportLogicalRect_{};
    UI::UINodeId viewportAssetDropIndicator_{};
    std::optional<Tina::Render::RenderNormalizedViewport> viewportNormalized_{};
    u32 surfacePixelWidth_ = WindowLogicalWidth;
    u32 surfacePixelHeight_ = WindowLogicalHeight;
    std::string authoringFeedback_ = "One validated revision per command";
    std::array<EditorOutputHistoryEntry, EditorOutputHistoryCapacity>
        outputHistory_{};
    Tina::Core::usize outputHistoryCount_ = 0U;
    std::array<u32, EditorOutputHistoryCapacity> outputVisibleHistoryIndices_{};
    Tina::Core::usize outputVisibleHistoryCount_ = 0U;
    u64 outputNextSequence_ = 1U;
    std::optional<u64> outputSelectedSequence_{};
    std::optional<u64> pendingOutputLocateSequence_{};
    EditorDoubleClick<u64> outputClick_{};
    std::optional<u64> outputDetailsSequence_{};
    std::string outputHistoryObservedFeedback_{};
    bool outputGridRefreshPending_ = true;
    bool outputDetailsExpanded_ = false;
    std::optional<UI::UISnackbarHost> snackbarHost_{};
    Tina::Core::SteadyMonotonicClock snackbarClock_{};
    std::string lastSnackbarFeedback_{};
    std::optional<InspectorTarget> snackbarUndoTarget_{};
    u64 snackbarUndoToken_ = 0;
    bool snackbarUndoPending_ = false;
    u64 observedSnackbarRevision_ = 0;
    std::optional<u32> pendingSelectionStableId_{};
    std::optional<u64> observedProjectAssetSelectionIndex_{};
    UI::UIDataGridRowKey firstSourceImportRowKey_ = 1U;
    UI::UIDataGridSelection sourceImportSelection_{};
    bool sourceImportSelectionSyncPending_ = false;
    EditorInspectorTools inspectorTools_{};
    std::optional<InspectorTransformInput> inspectorDragInput_{};
    std::optional<Editor::World2DSpriteNodeProperties> inspectorRegionInput_{};
    std::optional<u32> pendingDocumentTabActivation_{};
    std::optional<u32> pendingMainMenuToggle_{};
    std::optional<WorkspacePanelKind> pendingWorkspacePanelToggle_{};
    std::optional<BottomPanelKind> pendingBottomPanelToggle_{};
    std::optional<BottomPanelKind> pendingBottomPanelOpen_{};
    bool pendingLayoutDebuggerToggle_ = false;
    bool pendingLayoutDebuggerOpen_ = false;
    struct LayoutDebugProjectionRow final {
        UI::UINodeId node{};
        UI::UITreeViewItemKey key = UI::InvalidUITreeViewItemKey;
        UI::UITreeViewItemKey parentKey = UI::InvalidUITreeViewItemKey;
        u32 depth = 0U;
        u32 preorder = 0U;
        bool expandable = false;
        bool expanded = false;
        std::array<char, 80> label{};
        u32 labelLength = 0U;

        bool operator==(const LayoutDebugProjectionRow&) const = default;
    };
    std::array<LayoutDebugProjectionRow, LayoutDebugProjectionCapacity>
        layoutDebugProjection_{};
    std::array<LayoutDebugProjectionRow, LayoutDebugProjectionCapacity>
        layoutDebugTreeRows_{};
    std::array<UI::UINodeId, LayoutDebugProjectionCapacity>
        layoutDebugPanelSubtreeNodes_{};
    std::optional<UI::UILayoutDebugEntry> layoutDebugSelectedEntry_{};
    Tina::Core::usize layoutDebugSnapshotEntryCount_ = 0U;
    Tina::Core::usize layoutDebugProjectionCount_ = 0U;
    Tina::Core::usize layoutDebugTreeRowCount_ = 0U;
    Tina::Core::usize layoutDebugPanelSubtreeNodeCount_ = 0U;
    u64 layoutDebugStructureRevision_ = 0U;
    u64 layoutDebugLayoutRevision_ = 0U;
    u32 layoutDebugPanelPreorderBegin_ = 0U;
    u32 layoutDebugPanelPreorderEnd_ = 0U;
    UI::UITreeViewItemKey layoutDebugSelectionKey_ =
        UI::InvalidUITreeViewItemKey;
    std::array<UI::UITreeViewItemKey, LayoutDebugProjectionCapacity>
        layoutDebugCollapsedKeys_{};
    std::array<bool, LayoutDebugProjectionCapacity>
        layoutDebugAncestorVisible_{};
    std::array<UI::UITreeViewItemKey, LayoutDebugProjectionCapacity>
        layoutDebugAncestorKeys_{};
    Tina::Core::usize layoutDebugCollapsedKeyCount_ = 0U;
    UI::UINodeId layoutDebugSelectedNode_{};
    bool layoutDebugShowAllVisibleBounds_ = true;
    bool layoutDebuggerVisible_ = false;
    bool layoutDebugPickArmed_ = false;
    bool layoutDebugSnapshotInitialized_ = false;
    bool layoutDebugPanelProjectionRangeValid_ = false;
    bool layoutDebugProjectionChangedPending_ = false;
    bool layoutDebugRevealSelectionPending_ = false;
    bool layoutDebugDetailsRefreshPending_ = true;
    std::optional<UI::UILogicalPoint> pendingLayoutDebugPickPoint_{};
    std::string layoutDebugPickFeedback_{};
    OutputFilter outputFilter_ = OutputFilter::All;
    std::optional<QueuedEditorCommand> pendingEditorCommand_{};
    std::optional<Tina::Editor::EditorDocumentKey> pendingDirtyCloseKey_{};
    bool pendingDirtyCloseDialogFocus_ = false;
    UI::UIDialogParts autosaveRestoreDialog_{};
    UI::UINodeId autosaveRestoreMessage_{};
    std::optional<Tina::Editor::EditorDocumentKey> pendingAutosaveRestoreKey_{};
    bool pendingAutosaveRestoreDialogFocus_ = false;
    bool autosaveRestoreDialogVisible_ = false;
    Tina::Core::SteadyMonotonicClock autosaveClock_{};
    Tina::Core::MonotonicTimePoint autosaveEpoch_{};
    std::optional<SceneDeleteConfirmation> pendingSceneDeleteConfirmation_{};
    bool pendingSceneDeleteDialogFocus_ = false;
    std::optional<SceneAddRequest> pendingSceneAddRequest_{};
    bool pendingSceneAddDialogFocus_ = false;
    // Registry index, independent of filtering or the grid's column count.
    u32 sceneAddTemplateIndex_ = 0;
    bool pendingAboutDialogFocus_ = false;
    bool preferencesOpen_ = false;
    UI::UINodeId pendingPreferencesFocus_{};
    std::optional<ViewportToolMode> pendingViewportToolMode_{};
    std::optional<Tina::Editor::EditorMarqueeSelectionMode>
        pendingMarqueeSelectionMode_{};
    std::optional<u32> pendingAutoParentStableId_{};
    bool pendingGizmoOrientationToggle_ = false;
    bool pendingGizmoSnapToggle_ = false;
    u64 observedPlaySessionRevision_ = 0;
    float leftDockVisibleFraction_ = LeftDockInitialFraction;
    float inspectorVisibleFraction_ = MainCenterInitialFraction;
    float bottomPanelVisibleFraction_ = ViewportInitialFraction;
    bool leftDockVisible_ = true;
    bool inspectorVisible_ = true;
    BottomPanelKind bottomPanel_ = BottomPanelKind::None;
    struct HistoryPresentation final {
        std::optional<Tina::Editor::EditorDocumentKey> document{};
        u64 revision = 0;
        Tina::Core::usize count = 0;
        Tina::Core::usize cursor = 0;
        bool canJump = false;
    };
    std::optional<HistoryPresentation> publishedHistory_{};
    // Oldest first, so appending one edit never renumbers the cached rows.
    struct HistoryRow final {
        std::string text{};
        Tina::Core::usize labelOffset = 0;
    };
    std::vector<HistoryRow> historyRows_{};
    std::optional<u64> observedHistorySelectionIndex_{};
    std::optional<Tina::Core::usize> pendingHistoryJumpIndex_{};
};

} // namespace Tina::EditorApp::WorkspaceInternal
