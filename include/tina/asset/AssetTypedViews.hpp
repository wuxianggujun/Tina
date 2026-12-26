#pragma once

#include <tina/asset/CookedAssetFile.hpp>
#include <tina/asset_format/AudioClipPayload.hpp>
#include <tina/asset_format/BitmapFontPayload.hpp>
#include <tina/asset_format/AnimationClip3DPayload.hpp>
#include <tina/asset_format/EnvironmentMapPayload.hpp>
#include <tina/asset_format/Fx2DPayload.hpp>
#include <tina/asset_format/MaterialPayload.hpp>
#include <tina/asset_format/NavigationGrid2DPayload.hpp>
#include <tina/asset_format/Prefab2DPayload.hpp>
#include <tina/asset_format/PrefabPayload.hpp>
#include <tina/asset_format/SpriteAnimationClipPayload.hpp>
#include <tina/asset_format/SpritePayload.hpp>
#include <tina/asset_format/StaticMeshPayload.hpp>
#include <tina/asset_format/SkinnedMeshPayload.hpp>
#include <tina/asset_format/Texture2DPayload.hpp>
#include <tina/asset_format/ShaderPayload.hpp>
#include <tina/asset_format/TileMapPayload.hpp>
#include <tina/asset_format/TilesetPayload.hpp>
#include <tina/core/error/Result.hpp>
#include <tina/navigation2d/NavigationGrid2D.hpp>

#include <vector>

namespace Tina::Asset {

struct OwnedBitmapFont final {
    Text::BitmapFont font;
    std::vector<Core::AssetId> textureIds;
};
// Owns its metrics and persistent page IDs; no borrowed CookedAssetFile bytes.
[[nodiscard]] Core::Result<OwnedBitmapFont> parseBitmapFontFromCooked(const CookedAssetFile& file);
// Copies validated cooked page pixels for a CPU/UI font owner. Input page files
// may be supplied in any order; identities and dimensions must match exactly.
[[nodiscard]] Core::Result<Text::BitmapFontAtlas> loadBitmapFontAtlasFromCooked(
    const CookedAssetFile& file, std::span<const CookedAssetFile* const> pages);

// Typed payload accessors over loaded CookedAssetFile CPU payload.
// Caller must keep the CookedAssetFile (or lease) alive for borrowed views.

[[nodiscard]] Core::Result<AssetFormat::Texture2DPayloadView>
parseTexture2DFromCooked(const CookedAssetFile& file);

[[nodiscard]] Core::Result<AssetFormat::ShaderPayloadView>
parseShaderFromCooked(const CookedAssetFile& file);

[[nodiscard]] Core::Result<AssetFormat::EnvironmentMapPayloadView>
parseEnvironmentMapFromCooked(const CookedAssetFile& file);

// Requires a current Sprite with exactly one required Texture2D dependency.
[[nodiscard]] Core::Result<AssetFormat::SpritePayloadView>
parseSpriteFromCooked(const CookedAssetFile& file);

// Validates the complete Sprite dependency stream. Frame dependency indices
// resolve through the same CookedAssetFile while this borrowed view is alive.
[[nodiscard]] Core::Result<AssetFormat::SpriteAnimationClipPayloadView>
parseSpriteAnimationClipFromCooked(const CookedAssetFile& file);

[[nodiscard]] Core::Result<AssetFormat::TilesetPayloadView>
parseTilesetFromCooked(const CookedAssetFile& file);

[[nodiscard]] Core::Result<AssetFormat::TileMapPayloadView>
parseTileMapFromCooked(const CookedAssetFile& file);

// AudioClip cooked payload accessor (v2 MemoryPcm / EncodedStream).
// MemoryPcm playback uses non-owning AudioPcmClipView; EncodedStream uses
// EncodedPcmStreamer. Caller keeps CookedAssetFile / lease alive.
[[nodiscard]] Core::Result<AssetFormat::AudioClipPayloadView>
parseAudioClipFromCooked(const CookedAssetFile& file);

// M11-E0/E1: StaticMesh cooked payload accessor (P3_N3_T4_UV2 + U32 indices).
// Caller keeps CookedAssetFile / lease alive for borrowed vertex/index spans.
[[nodiscard]] Core::Result<AssetFormat::StaticMeshPayloadView>
parseStaticMeshFromCooked(const CookedAssetFile& file);

[[nodiscard]] Core::Result<AssetFormat::SkinnedMeshPayloadView>
parseSkinnedMeshFromCooked(const CookedAssetFile& file);

[[nodiscard]] Core::Result<AssetFormat::AnimationClip3DPayloadView>
parseAnimationClip3DFromCooked(const CookedAssetFile& file);

// Material cooked payload accessor (UnlitBaseColor + cooked PBR factors/texture flags).
[[nodiscard]] Core::Result<AssetFormat::MaterialPayloadView>
parseMaterialFromCooked(const CookedAssetFile& file);

[[nodiscard]] Core::Result<AssetFormat::NavigationGrid2DPayloadView>
parseNavigationGrid2DFromCooked(const CookedAssetFile& file);

[[nodiscard]] Core::Result<AssetFormat::Fx2DPayloadDesc>
parseFx2DFromCooked(const CookedAssetFile& file);

[[nodiscard]] Core::Result<Navigation2D::NavigationGrid2DData>
loadNavigationGrid2DDataFromCooked(
    const CookedAssetFile& file,
    std::pmr::memory_resource& resource = *std::pmr::get_default_resource());

// M11-E6b: Prefab cooked payload. Node storage is owned by the returned object;
// the PrefabPayloadView.nodes span aliases into `nodes`.
struct OwnedPrefabPayload final {
    std::vector<AssetFormat::PrefabNodeView> nodes{};
    AssetFormat::PrefabPayloadView view{};
};

[[nodiscard]] Core::Result<OwnedPrefabPayload> parsePrefabFromCooked(const CookedAssetFile& file);

struct OwnedPrefab2DPayload final {
    std::vector<AssetFormat::World2DEntityDesc> entities{};
    AssetFormat::World2DSnapshotView view{};
};

[[nodiscard]] Core::Result<OwnedPrefab2DPayload> parsePrefab2DFromCooked(const CookedAssetFile& file);

} // namespace Tina::Asset
