#include "EditorWorkspaceState.hpp"

#include <tina/asset/AssetTypedViews.hpp>
#include <tina/core/hash/ContentHashDigest.hpp>

#include <charconv>

namespace Tina::EditorApp::WorkspaceInternal {
namespace {

using Kind = AssetFormat::AssetKind;
namespace EditorErrorCode = Editor::EditorErrorCode;

// Atlas identity and grid geometry define the asset. Reimporting pixels keeps
// the same dependency, while another slicing of the atlas gets a separate id.
Core::Result<Asset::CatalogCookAssetSpec> gridTileset(Core::AssetId texture, u32 width, u32 height,
                                                     Core::u16 cellWidth, Core::u16 cellHeight)
{
    if (!width || !height || !cellWidth || !cellHeight || width % cellWidth || height % cellHeight) {
        return Core::failure(EditorErrorCode::InvalidAuthoringOperation,
            std::format("Choose a tile size that divides the {} × {} image exactly", width, height));
    }
    const auto columns = width / cellWidth;
    const auto rows = height / cellHeight;
    if (columns > AssetFormat::TilesetWire::MaxTiles / rows) {
        return Core::failure(EditorErrorCode::InvalidAuthoringOperation,
            std::format("Choose larger tiles. A Tileset holds up to {} tiles", AssetFormat::TilesetWire::MaxTiles));
    }
    const auto idText = texture.canonicalText();
    const auto key = std::format("tina.editor.tileset.grid.v1/{}/{}/{}/{}/{}",
        std::string_view{idText.data(), idText.size()}, width, height, cellWidth, cellHeight);
    auto hash = Core::digestContentHashV1(std::as_bytes(std::span{key}));
    if (!hash) return Core::failure(std::move(hash.error()));
    const auto id = Core::AssetId::fromBytes(hash->bytes());
    if (!id) return Core::failure(Core::CoreErrorCode::Internal, "Grid Tileset has an invalid identity");

    std::vector<AssetFormat::TilesetTileDesc> tiles;
    tiles.reserve(columns * rows);
    const auto u = [columns](u32 x) { return static_cast<float>(x) / static_cast<float>(columns); };
    const auto v = [rows](u32 y) { return static_cast<float>(y) / static_cast<float>(rows); };
    for (u32 row = 0; row < rows; ++row) {
        for (u32 column = 0; column < columns; ++column) {
            tiles.push_back({.localId = static_cast<Core::u16>(tiles.size() + 1U),
                             .u0 = u(column), .v0 = v(row), .u1 = u(column + 1U), .v1 = v(row + 1U)});
        }
    }
    auto payload = AssetFormat::writeTilesetPayloadBytes({
        .tilePixelWidth = cellWidth, .tilePixelHeight = cellHeight, .tiles = tiles, .textureId = texture});
    if (!payload) return Core::failure(std::move(payload.error()));
    return Asset::CatalogCookAssetSpec{
        .assetKind = Kind::Tileset, .assetId = *id, .assetTypeVersion = AssetFormat::TilesetWire::SchemaVersion,
        .payload = std::move(*payload),
        .dependencies = {{.assetId = texture, .expectedKind = Kind::Texture2D,
                          .flags = AssetFormat::DependencyFlags::Required}},
    };
}

} // namespace

std::string tilesetDisplayName(const Asset::CatalogSnapshot& catalog, Core::AssetId tileset,
                               std::string_view atlasName)
{
    // Resolve once per browser snapshot. Scrolling, filtering and selection
    // can then use the same string without decoding the Tileset again.
    auto file = Asset::loadCookedAssetFromCatalog(catalog, tileset,
        {.memoryResource = std::pmr::new_delete_resource()});
    if (!file) return "Tileset";
    auto grid = Asset::parseTilesetFromCooked(*file);
    if (!grid) return "Tileset";
    const auto id = tileset.canonicalText();
    if (atlasName.empty()) atlasName = std::string_view{id.data(), id.size()}.substr(0, 8);
    return std::format("{}x{} · {}", grid->tilePixelWidth, grid->tilePixelHeight, atlasName);
}

bool EditorWorkspaceState::tilePaletteReady() const noexcept
{
    return !tilesetUnassigned() && tilePaletteTileCount_ && previewTileMap_ &&
           previewTileMap_->tilesetAssetId() == tileMapDocument_.tilesetId() &&
           observedTilePaletteTilesetAsset_ == previewTilesetAsset_ && previewTilesetAsset_;
}

std::string_view EditorWorkspaceState::tilesetRemovalBlocker(Core::AssetId id) const noexcept
{
    if (!activeProjectWorkspace_ || !assetResources_.system || !assetResources_.system->catalog() ||
        projectCatalogOperationPending() || publishedProjectCatalog_ || catalogRefreshPublished_ ||
        previewAssetBindingsRefreshPending_) return "Wait for the project update to finish";
    if (!authoringEnabled() || tileStroke_.captured || tileStroke_.commitRequested)
        return "Finish editing the map before removing a Tileset";

    for (Core::usize index = 0; index < documentTabs_.tabCount(); ++index) {
        const auto* tab = documentTabs_.tab(index);
        if (!tab) return "Could not verify the open documents";
        if (tab->key.assetId == id) return "Close the Tileset tab first";
        if (tab->key.kind != Editor::EditorDocumentKind::TileMap2D) continue;
        const auto* session = findDocumentSession(tab->key);
        const auto* suspended = findSuspendedAuthoringDocument(tab->key);
        const auto* map = tab->key == tileMapDocumentOwnerKey_ ? &tileMapDocument_
            : suspended ? std::get_if<Editor::TileMapAuthoringDocument>(&suspended->document) : nullptr;
        if (!map || !session) return "Could not verify an open TileMap";
        if (map->tilesetId() == id) return "A map still uses this Tileset. Change its binding first";
        if (session->savedBaseline.tileMapTilesetId == id)
            return "A saved map uses this Tileset. Save its new binding first";
        if (map->referencesTileset(id))
            return "TileMap undo or redo uses this Tileset. Save and reopen the project first";
    }
    // Hidden rows have dependencies too. Do not rely on the filtered view.
    for (const auto& item : projectAssets_.items()) {
        for (const auto& dependency : item.dependencies) {
            if (dependency.assetId == id) return "Another project asset uses this Tileset";
        }
    }
    return {};
}

Core::Status EditorWorkspaceState::removeSlicedTileset(Core::AssetId id, u64 catalog)
{
    if (catalog != inspectorTools_.catalog || !projectAssetCommandTarget(id).localTileset)
        return Core::failure(EditorErrorCode::InvalidAuthoringOperation, "The asset changed. Select it again");
    if (const auto reason = tilesetRemovalBlocker(id); !reason.empty())
        return Core::failure(EditorErrorCode::InvalidAuthoringOperation, reason);

    // A project may have a prebuilt Catalog without retained import rows.
    // Only an addition to the editing snapshot belongs to Slice & Bind.
    {
        std::pmr::unsynchronized_pool_resource memory;
        auto source = openEditorProjectCatalogManifest(assetResources_.sourceImportCatalogRootUtf8, memory);
        if (!source) return Core::failure(std::move(source.error()));
        if (source->find(id))
            return Core::failure(EditorErrorCode::InvalidAuthoringOperation, "This Tileset belongs to the source Catalog");
    }
    if (auto status = checkTilesetBackups(id); !status) return status;
    return stageAuthoringChange(id, {.targetPlatform = editorTargetPlatform()});
}

auto EditorWorkspaceState::tilesetBindingAvailability() const noexcept -> CommandAvailability
{
    if (!tileMapEditingContext() || !authoringEnabled() || objectLayerActive())
        return {.reason = "Select a tile layer"};
    if (tileMapDocument_.nonEmptyCellCount()) return {.reason = "Map already painted"};
    if (tileStroke_.captured) return {.reason = "Finish the stroke"};
    if (projectCatalogOperationPending() || publishedProjectCatalog_ || catalogRefreshPublished_ ||
        previewAssetBindingsRefreshPending_) return {.reason = "Updating assets"};
    const auto id = selectedProjectAssetTarget();
    const auto* asset = id ? projectAssets_.selectedItem() : nullptr;
    if (!asset || (asset->assetKind != Kind::Texture2D && asset->assetKind != Kind::Tileset))
        return {.reason = "Select a texture or Tileset"};
    if (id == tileMapDocument_.tilesetId() && !tilesetUnassigned()) return {.reason = "Already bound"};
    return {.enabled = true};
}

Core::Status EditorWorkspaceState::refreshTilesetUi(PrimaryWindowUITreeUpdater& tree)
{
    const auto available = tilesetBindingAvailability();
    const auto selected = selectedProjectAssetTarget();
    const auto* asset = selected ? projectAssets_.selectedItem() : nullptr;
    const bool visible = tileMapEditingContext() && !objectLayerActive();
    const bool texture = asset && asset->assetKind == Kind::Texture2D && !tileMapDocument_.nonEmptyCellCount();
    const auto show = [&](InspectorLayoutNodeUi& row, bool showRow) {
        row.layout.visibility = showRow ? UI::UIVisibility::Visible : UI::UIVisibility::Collapsed;
        return tree.setLayoutStyle(row.root, row.layout);
    };
    if (auto status = show(tilesetSourceRow_, visible); !status) return status;
    if (auto status = show(tilesetSizeRow_, visible && texture); !status) return status;
    if (visible) {
        const auto label = available.enabled ? std::string_view{asset->displayName} : available.reason;
        if (auto status = tree.setText(tilesetSourceLabel_, label); !status) return status;
        if (auto status = tree.setText(bindTilesetButton_, texture ? "Slice & Bind" : "Bind Tileset"); !status) return status;
    }
    if (auto status = tree.setEnabled(bindTilesetButton_, available.enabled); !status) return status;
    observedTilesetSource_ = selected;
    tilesetUnavailableReason_ = available.reason;
    return Core::success();
}

Core::Status EditorWorkspaceState::bindTileset(PrimaryWindowUITreeUpdater& tree, Core::AssetId source) try
{
    const auto available = tilesetBindingAvailability();
    if (!available.enabled || source != selectedProjectAssetTarget()) {
        authoringFeedback_ = available.enabled ? "Selection changed. Choose the Tileset again" : available.reason;
        return Core::success();
    }
    auto& system = *assetResources_.system;
    const auto& catalog = *system.catalog();
    Core::AssetId target = source;
    std::optional<Asset::CatalogCookAssetSpec> generated;
    if (projectAssets_.selectedItem()->assetKind == Kind::Texture2D) {
        const auto size = [&](UI::UINodeId input) -> Core::Result<Core::u16> {
            auto text = tree.text(input);
            if (!text) return Core::failure(std::move(text.error()));
            if (text->empty()) return Core::failure(EditorErrorCode::InvalidAuthoringOperation, "Enter a tile size in pixels");
            Core::u16 value = 0;
            const auto end = text->data() + text->size();
            const auto parsed = std::from_chars(text->data(), end, value);
            if (!value || parsed.ec != std::errc{} || parsed.ptr != end)
                return Core::failure(EditorErrorCode::InvalidAuthoringOperation, "Enter a positive whole tile size in pixels");
            return value;
        };
        auto width = size(tilesetWidth_);
        if (!width) return Core::failure(std::move(width.error()));
        auto height = size(tilesetHeight_);
        if (!height) return Core::failure(std::move(height.error()));
        auto handle = system.loadOne(source);
        if (!handle) return Core::failure(std::move(handle.error()));
        const auto* file = system.tryGet(*handle);
        if (!file) return Core::failure(Asset::AssetErrorCode::AssetNotReady, "Texture is unavailable");
        auto texture = Asset::parseTexture2DFromCooked(*file);
        if (!texture) return Core::failure(std::move(texture.error()));
        auto spec = gridTileset(source, texture->width, texture->height, *width, *height);
        if (!spec) return Core::failure(std::move(spec.error()));
        target = spec->assetId;
        generated.emplace(std::move(*spec));
    }
    if (target == tileMapDocument_.tileMapId() || (tileMapFromBlank_ && target == UnassignedTilesetId))
        return Core::failure(EditorErrorCode::InvalidAuthoringOperation, "Tileset identity conflicts with this map");
    const bool publish = generated && !catalog.find(target);
    if (!publish) {
        auto loaded = system.loadOne(target);
        if (!loaded) return Core::failure(std::move(loaded.error()));
        const auto* file = system.tryGet(*loaded);
        if (!file) return Core::failure(Asset::AssetErrorCode::AssetNotReady, "Tileset is unavailable");
        auto payload = Asset::parseTilesetFromCooked(*file);
        if (!payload) return Core::failure(std::move(payload.error()));
        if (generated) {
            const auto dep = file->dependency(0);
            if (file->header().dependencyCount != 1U || !dep || dep->assetId != source ||
                dep->expectedKind != Kind::Texture2D || !std::ranges::equal(file->payload(), generated->payload))
                return Core::failure(EditorErrorCode::InvalidAuthoringOperation, "A different asset owns this grid identity");
        }
        if (target == tileMapDocument_.tilesetId()) {
            authoringFeedback_ = "This grid is already bound";
            return Core::success();
        }
        // Cooked payloads can still contain duplicate ids or tile zero. Reject
        // them before changing history, just as the runtime map would.
        auto root = AssetFormat::parseTileMapPayload(tileMapDocument_.rootPayloadBytes());
        if (!root) return Core::failure(std::move(root.error()));
        auto map = Asset::TileMapInstance::Create(*root, *payload, tileMapDocument_.tileMapId(), target,
            {.residentChunkCapacity = 1U, .memoryResource = &assetResources_.memory});
        if (!map) return Core::failure(std::move(map.error()));
        if (auto status = ensurePreviewAsset(target, Kind::Tileset); !status) return status;
    }
    auto next = tileMapDocument_.snapshot();
    if (!next) return Core::failure(std::move(next.error()));
    next->tilesetId = target;
    // A blank map has no chunks. Its root is byte-identical across the edit.
    if (tileMapDocument_.rootPayloadBytes().size() > tileMapDocument_.config().historyByteCapacity / 2U)
        return Core::failure(EditorErrorCode::HistoryCapacityExceeded, "Cannot retain an undoable Tileset change");
    if (publish) {
        if (auto status = publishAuthoringAsset(std::move(*generated)); !status) return status;
    }
    if (auto status = tileMapDocument_.replace(*next); !status) return status;
    tileRegion_ = {};
    pendingTilePickFeedback_ = {};
    lastPaintedTile_.reset();
    authoringFeedback_ = publish ? "Tileset created and bound" : "Tileset bound";
    return Core::success();
} catch (const std::bad_alloc&) {
    return Core::failure(Core::CoreErrorCode::OutOfMemory, "Tileset allocation failed");
}

} // namespace Tina::EditorApp::WorkspaceInternal
