#include "EditorSourceImportService.hpp"

#include "EditorSourceImportSelection.hpp"
#include "EditorSourceImportTransaction.hpp"
#include "core/io/PathUtil.hpp"

#include <tina/asset/AssetErrors.hpp>
#include <tina/asset/CatalogPackage.hpp>
#include <tina/asset/CookedAssetFile.hpp>
#include <tina/asset/AssetTypedViews.hpp>
#include <tina/audio/AudioDecode.hpp>
#include <tina/core/base/CancellationSignal.hpp>
#include <tina/core/io/ReadFile.hpp>
#include <tina/core/memory/CountingMemoryResource.hpp>
#include <tina/core/memory/MemoryTracker.hpp>
#include <tina/core/text/Utf8.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <format>
#include <exception>
#include <filesystem>
#include <future>
#include <memory_resource>
#include <new>
#include <optional>
#include <stop_token>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>

namespace Tina::EditorApp::Detail {
namespace {

[[nodiscard]] Core::Status invalidState(std::string_view message)
{
    return Core::failure(Core::CoreErrorCode::InvalidArgument, message);
}

[[nodiscard]] Core::Status validateText(std::string_view text, Core::usize maxBytes,
                                        bool allowEmpty, std::string_view field)
{
    if ((!allowEmpty && text.empty()) || text.size() > maxBytes ||
        !Core::isStrictUtf8WithoutNul(text))
    {
        return Core::failure(Core::CoreErrorCode::InvalidArgument, field);
    }
    return Core::success();
}

[[nodiscard]] Core::Status validateConfig(const EditorSourceImportServiceConfig& config)
{
    if (config.maxUnits == 0U || config.maxPathBytes == 0U ||
        config.maxAggregatePathBytes < config.maxPathBytes ||
        config.maxErrorMessageBytes == 0U || config.maxErrorContexts == 0U ||
        config.maxErrorContextBytes == 0U)
    {
        return Core::failure(Core::CoreErrorCode::InvalidArgument,
                             "Editor source import service limits must be non-zero and coherent");
    }
    return Core::success();
}

[[nodiscard]] Core::Result<std::string> canonicalSourceRootUtf8(
    std::string_view sourceRootUtf8)
{
    try
    {
        const auto sourceRoot = std::filesystem::u8path(sourceRootUtf8.begin(),
                                                         sourceRootUtf8.end());
        std::error_code errorCode;
        const auto canonical = std::filesystem::weakly_canonical(sourceRoot, errorCode);
        if (errorCode)
        {
            Core::Error error{Core::CoreErrorCode::Io,
                              "Editor could not resolve the project Source directory"};
            error.setNativeCode(errorCode.value());
            return Core::failure(std::move(error));
        }
        const std::u8string encoded = canonical.lexically_normal().u8string();
        std::string result(reinterpret_cast<const char*>(encoded.data()), encoded.size());
        if (result.empty() || !Core::isStrictUtf8WithoutNul(result))
        {
            return Core::failure(Core::CoreErrorCode::InvalidArgument,
                                 "Editor project Source directory resolved to invalid UTF-8");
        }
        return result;
    }
    catch (const std::bad_alloc&)
    {
        return Core::failure(Core::CoreErrorCode::OutOfMemory,
                             "Editor project Source directory canonicalization allocation failed");
    }
    catch (const std::filesystem::filesystem_error& exception)
    {
        Core::Error error{Core::CoreErrorCode::Io,
                          "Editor project Source directory canonicalization failed"};
        error.setNativeCode(exception.code().value());
        return Core::failure(std::move(error));
    }
}

[[nodiscard]] Core::Status validateRequest(const EditorSourceImportRequest& request,
                                           const EditorSourceImportServiceConfig& config)
{
    if (request.targetPlatform == AssetFormat::TargetPlatform::Invalid)
    {
        return Core::failure(Core::CoreErrorCode::InvalidArgument,
                             "Editor source import target platform is invalid");
    }
    if (request.units.size() > config.maxUnits)
    {
        return Core::failure(Core::CoreErrorCode::CapacityExceeded,
                             "Editor source import intended unit capacity exceeded");
    }
    if (request.selectedPathsUtf8.size() > config.maxUnits)
    {
        return Core::failure(Core::CoreErrorCode::CapacityExceeded,
                             "Editor source import selection capacity exceeded");
    }

    Core::usize aggregatePathBytes = 0;
    const auto acceptPath = [&](std::string_view path, bool allowEmpty,
                                std::string_view field) -> Core::Status {
        if (const auto status = validateText(path, config.maxPathBytes, allowEmpty, field);
            !status)
        {
            return status;
        }
        if (path.size() > config.maxAggregatePathBytes - aggregatePathBytes)
        {
            return Core::failure(Core::CoreErrorCode::CapacityExceeded,
                                 "Editor source import aggregate path capacity exceeded");
        }
        aggregatePathBytes += path.size();
        return Core::success();
    };

    if (const auto status = acceptPath(request.sourceRootUtf8, false,
                                       "Editor source import source root is invalid");
        !status)
    {
        return status;
    }
    if (const auto status = acceptPath(request.baselineCatalogRootUtf8, true,
                                       "Editor source import baseline Catalog root is invalid");
        !status)
    {
        return status;
    }
    if (const auto status = acceptPath(request.baselineStatePathUtf8, true,
                                       "Editor source import baseline state path is invalid");
        !status)
    {
        return status;
    }
    if (const auto status = acceptPath(request.freshStageRootUtf8, false,
                                       "Editor source import fresh stage root is invalid");
        !status)
    {
        return status;
    }
    if (const auto status = acceptPath(request.freshStageStatePathUtf8, false,
                                       "Editor source import fresh stage state path is invalid");
        !status)
    {
        return status;
    }
    if (!request.baselineCatalogRootUtf8.empty() &&
        request.baselineCatalogRootUtf8 == request.freshStageRootUtf8)
    {
        return Core::failure(Core::CoreErrorCode::InvalidArgument,
                             "Editor source import stage root must differ from the baseline Catalog root");
    }
    if (request.previousAuthoringRootUtf8.empty() != request.freshAuthoringRootUtf8.empty())
    {
        return invalidState("An editing snapshot requires both the previous and fresh Catalog paths");
    }
    if (!request.previousAuthoringRootUtf8.empty())
    {
        if (request.baselineCatalogRootUtf8.empty() ||
            request.previousAuthoringRootUtf8 == request.freshAuthoringRootUtf8 ||
            request.freshAuthoringRootUtf8 == request.freshStageRootUtf8)
        {
            return invalidState("Editing snapshots require separate source and authoring stages");
        }
        if (auto status = acceptPath(request.previousAuthoringRootUtf8, false,
                                     "Previous editing Catalog path is invalid"); !status) return status;
        if (auto status = acceptPath(request.freshAuthoringRootUtf8, false,
                                     "Fresh editing Catalog path is invalid"); !status) return status;
    }

    for (const auto& unit : request.units)
    {
        if (unit.kind != EditorSourceImportUnitKind::CatalogRecipe &&
            unit.kind != EditorSourceImportUnitKind::Gltf &&
            unit.kind != EditorSourceImportUnitKind::Texture &&
            unit.kind != EditorSourceImportUnitKind::Audio)
        {
            return Core::failure(Core::CoreErrorCode::InvalidArgument,
                                 "Editor source import unit kind is invalid");
        }
        if (unit.mediaAssetId &&
            unit.kind != EditorSourceImportUnitKind::Texture &&
            unit.kind != EditorSourceImportUnitKind::Audio)
        {
            return Core::failure(
                Core::CoreErrorCode::InvalidArgument,
                "Editor source import media AssetId requires a Texture or Audio unit");
        }
        if (const auto status = acceptPath(unit.sourcePathUtf8, false,
                                           "Editor source import unit path is invalid");
            !status)
        {
            return status;
        }
    }
    for (const auto& selectedPathUtf8 : request.selectedPathsUtf8)
    {
        if (const auto status = acceptPath(
                selectedPathUtf8, false,
                "Editor source import selected path is invalid");
            !status)
        {
            return status;
        }
    }
    return Core::success();
}

[[nodiscard]] std::string boundedUtf8(std::string_view text, Core::usize maxBytes)
{
    if (!Core::isStrictUtf8WithoutNul(text))
    {
        return "invalid UTF-8 error text";
    }
    if (text.size() <= maxBytes)
    {
        return std::string(text);
    }

    Core::usize length = maxBytes;
    while (length > 0U &&
           (static_cast<unsigned char>(text[length]) & 0xC0U) == 0x80U)
    {
        --length;
    }
    return std::string(text.substr(0, length));
}

[[nodiscard]] Core::Error boundedError(Core::Error source,
                                       const EditorSourceImportServiceConfig& config)
{
    Core::Error result{source.code, boundedUtf8(source.message, config.maxErrorMessageBytes),
                       source.origin};
    result.nativeCode = source.nativeCode;
    const auto contextCount = std::min<Core::usize>(source.context.size(), config.maxErrorContexts);
    result.context.reserve(contextCount);
    for (Core::usize index = 0; index < contextCount; ++index)
    {
        const auto& context = source.context[index];
        result.addContext(boundedUtf8(context.operation, config.maxErrorContextBytes),
                          boundedUtf8(context.detail, config.maxErrorContextBytes),
                          context.location);
    }
    return result;
}

struct EditorSourceImportCompletion final {
    std::optional<Core::Result<EditorSourceImportReadyStage>> result{};
    std::atomic<EditorSourceImportPhase> phase = EditorSourceImportPhase::Preparing;
    std::atomic<bool> finished = false;
};

// Only a fully checked batch crosses the worker boundary. Select both paths
// from the same request that supplied the units, while it is still owned here.
[[nodiscard]] Core::Result<EditorSourceImportReadyStage> prepareReadyStage(
    EditorSourceImportWorkResult&& result, EditorSourceImportRequest&& request)
{
    const auto& statistics = result.statistics;
    if (statistics.mode != EditorSourceImportMode::CleanReuse &&
        statistics.mode != EditorSourceImportMode::FullRecook &&
        statistics.mode != EditorSourceImportMode::IncrementalRecook)
    {
        return Core::failure(Core::CoreErrorCode::Internal,
                             "Editor source import worker returned an invalid mode");
    }
    if (result.intendedUnits.size() > EditorSourceImportUnitCapacity ||
        statistics.unitsTotal != result.intendedUnits.size() ||
        result.unitOutputs.size() != result.intendedUnits.size() ||
        statistics.unitsRecooked > statistics.unitsTotal)
    {
        return Core::failure(Core::CoreErrorCode::Internal,
                             "Editor source import worker returned inconsistent unit statistics");
    }
    for (Core::usize index = 0; index < result.unitOutputs.size(); ++index)
    {
        const auto& mapping = result.unitOutputs[index];
        if (!mapping.unitId || mapping.sourceUtf8Path != result.intendedUnits[index].sourcePathUtf8)
        {
            return Core::failure(Core::CoreErrorCode::Internal,
                                 "Editor source import worker returned inconsistent unit outputs");
        }
        for (const auto& output : mapping.outputs)
        {
            if (!output.assetId || output.assetKind == AssetFormat::AssetKind::Invalid)
            {
                return Core::failure(Core::CoreErrorCode::Internal,
                                     "Editor source import worker returned an invalid asset output");
            }
        }
    }
    if (statistics.mode == EditorSourceImportMode::CleanReuse &&
        (statistics.unitsRecooked != 0U || statistics.objectsCooked != 0U ||
         result.stageCreated))
    {
        return Core::failure(Core::CoreErrorCode::Internal,
                             "Editor source import clean reuse reported cooked work");
    }
    if (statistics.mode != EditorSourceImportMode::CleanReuse && !result.stageCreated)
    {
        return Core::failure(Core::CoreErrorCode::Internal,
                             "Editor source import recook did not return a fresh stage");
    }
    const bool hasSelection = result.selectedPathCount != 0U;
    if (hasSelection != result.ingress.has_value() ||
        result.addedUnitCount > result.selectedPathCount ||
        result.copiedFileCount > result.selectedPathCount ||
        result.reusedFileCount > result.selectedPathCount)
    {
        return Core::failure(Core::CoreErrorCode::Internal,
                             "Editor source import worker returned inconsistent ingress ownership");
    }
    return EditorSourceImportReadyStage{
        .catalog = std::move(result.catalog),
        .stageRootUtf8 = result.stageCreated ? std::move(request.freshStageRootUtf8)
                                             : std::move(request.baselineCatalogRootUtf8),
        .statePathUtf8 = result.stageCreated ? std::move(request.freshStageStatePathUtf8)
                                             : std::move(request.baselineStatePathUtf8),
        .statistics = statistics,
        .stageCreated = result.stageCreated,
        .intendedUnits = std::move(result.intendedUnits),
        .ingress = std::move(result.ingress),
        .selectedPathCount = result.selectedPathCount,
        .addedUnitCount = result.addedUnitCount,
        .copiedFileCount = result.copiedFileCount,
        .reusedFileCount = result.reusedFileCount,
        .unitOutputs = std::move(result.unitOutputs),
        .history = std::move(result.history),
        .files = result.files,
        .browser = std::move(result.browser),
    };
}

[[nodiscard]] Core::Status checkStopped(const std::stop_token stopToken)
{
    if (stopToken.stop_requested())
    {
        return Core::failure(Asset::AssetErrorCode::SourceImportCancelled,
                             "Editor source import worker was cancelled");
    }
    return Core::success();
}

// Compare semantic dependencies, not their entry indices, which can move when
// an unrelated asset is inserted. A payload hash alone cannot describe a graph.
[[nodiscard]] bool sameCatalogObject(const Asset::CatalogSnapshot& left, Core::u32 leftIndex,
                                     const Asset::CatalogSnapshot& right, Core::u32 rightIndex) noexcept
{
    const auto a = left.entry(leftIndex);
    const auto b = right.entry(rightIndex);
    if (!a || !b || a->assetId != b->assetId || a->assetKind != b->assetKind ||
        a->assetTypeVersion != b->assetTypeVersion || a->contentHash != b->contentHash ||
        a->dependencyCount != b->dependencyCount || a->cookedFileBytes != b->cookedFileBytes) return false;
    for (Core::u32 i = 0; i < a->dependencyCount; ++i)
    {
        const auto x = left.dependency(leftIndex, i);
        const auto y = right.dependency(rightIndex, i);
        if (!x || !y || x->assetId != y->assetId || x->expectedKind != y->expectedKind ||
            x->flags != y->flags) return false;
    }
    return true;
}

[[nodiscard]] Core::Error editConflict(Core::AssetId id, std::string_view message)
{
    Core::Error error{Core::CoreErrorCode::InvalidArgument, message};
    const auto text = id.canonicalText();
    error.addContext("AssetId", std::string_view{text.data(), text.size()});
    return error;
}

[[nodiscard]] Core::Error dependencyConflict(Core::AssetId id, Core::AssetId dependency, std::string_view message)
{
    auto error = editConflict(id, message);
    const auto text = dependency.canonicalText();
    error.addContext("dependency", std::string_view{text.data(), text.size()});
    return error;
}

// A grid stores normalized UVs and stable local ids. Resizing the atlas would
// silently change what painted cells show, even if the tile count still fits.
[[nodiscard]] Core::Status checkReimportedAtlas(
    Core::AssetId tileset, Core::AssetId atlas, const Asset::CatalogSnapshot& edited,
    const EditorSourceImportWorkResult& incoming, const Asset::CookedAssetFileLoadConfig& config,
    std::stop_token stop)
{
    // Read one cooked texture at a time, never the mutable Source file.
    struct Size { Core::u32 width, height; };
    const auto size = [&](const Asset::CatalogSnapshot& catalog) -> Core::Result<Size> {
        auto file = Asset::loadCookedAssetFromCatalog(catalog, atlas, config);
        if (!file) return Core::failure(std::move(file.error()));
        auto texture = Asset::parseTexture2DFromCooked(*file);
        if (!texture) return Core::failure(std::move(texture.error()));
        return Size{texture->width, texture->height};
    };
    auto before = size(edited);
    if (!before) return Core::failure(std::move(before.error()));
    if (auto status = checkStopped(stop); !status) return status;
    auto after = size(incoming.catalog);
    if (!after) return Core::failure(std::move(after.error()));
    if (before->width == after->width && before->height == after->height) return Core::success();

    std::string_view name = "Atlas";
    for (const auto& unit : incoming.unitOutputs)
    {
        if (std::ranges::find(unit.outputs, atlas, &Asset::SourceImportPipelineOutput::assetId) == unit.outputs.end())
            continue;
        name = unit.sourceUtf8Path;
        if (const auto slash = name.find_last_of("/\\"); slash != std::string_view::npos)
            name.remove_prefix(slash + 1U);
        break;
    }
    return Core::failure(dependencyConflict(tileset, atlas, std::format(
        "{} is {}x{}. Restore {}x{} for the Tileset or import a separate image",
        name, after->width, after->height, before->width, before->height)));
}

// Each authored package is a complete snapshot. Only its differences from the
// preceding source package belong to the editor. A fresh import must never
// carry unchanged source objects forward from the previous editing snapshot.
[[nodiscard]] Core::Status mergeAuthoredObjects(
    const EditorSourceImportRequest& request, EditorSourceImportWorkResult& result,
    const Asset::CatalogPackageStageConfig& config, std::stop_token stop)
{
    if (!result.stageCreated || request.previousAuthoringRootUtf8.empty()) return Core::success();
    if (auto status = checkStopped(stop); !status) return status;
    auto open = config.validation;
    open.manifest.catalog.memoryResource = open.validation.file.memoryResource;
    auto baseline = Asset::openCatalogPackage(request.baselineCatalogRootUtf8, open);
    if (!baseline) return Core::failure(std::move(baseline.error()).withContext("merge", "previous source"));
    auto edited = Asset::openCatalogPackage(request.previousAuthoringRootUtf8, open);
    if (!edited) return Core::failure(std::move(edited.error()).withContext("merge", "previous edits"));

    const auto& incoming = result.catalog;
    Asset::CatalogCookRequest changes{.targetPlatform = request.targetPlatform};
    std::vector<bool> replaced(incoming.entryCount());
    std::vector<bool> carried(edited->entryCount());
    Core::u32 matchedBaseline = 0;
    for (Core::u32 i = 0; i < edited->entryCount(); ++i)
    {
        if (auto status = checkStopped(stop); !status) return status;
        const auto entry = edited->entry(i);
        if (!entry) return invalidState("Missing object in editing snapshot");
        const auto id = entry->assetId;
        const auto old = baseline->find(id);
        if (old)
        {
            ++matchedBaseline;
            if (sameCatalogObject(*edited, i, *baseline, *old)) continue;
            const auto original = baseline->entry(*old);
            if (!original || original->assetKind != entry->assetKind)
            {
                return Core::failure(editConflict(id, "Editing snapshot changed the asset kind"));
            }
        }
        // Slice & Bind creates a new grid, never an override of a source
        // Tileset. Its single required atlas remains owned by the importer.
        if (entry->assetKind == AssetFormat::AssetKind::Tileset)
        {
            const auto atlas = edited->dependency(i, 0);
            if (old || entry->dependencyCount != 1U || !atlas ||
                atlas->expectedKind != AssetFormat::AssetKind::Texture2D ||
                atlas->flags != AssetFormat::DependencyFlags::Required)
                return Core::failure(editConflict(id, "Invalid local Tileset or atlas dependency"));
        }
        else if (entry->assetKind != AssetFormat::AssetKind::Prefab2D &&
                 entry->assetKind != AssetFormat::AssetKind::NavigationGrid2D)
        {
            return Core::failure(editConflict(id, "Unexpected modification in the editing snapshot"));
        }
        const auto next = incoming.find(id);
        if (next && sameCatalogObject(*edited, i, incoming, *next)) continue;
        if (old && !next)
        {
            return Core::failure(editConflict(id, "Import would remove an asset with local edits"));
        }
        if (next)
        {
            if (!old || !sameCatalogObject(*baseline, *old, incoming, *next))
            {
                return Core::failure(editConflict(id, "Source import conflicts with local edits to the same asset"));
            }
            replaced[*next] = true;
        }
        auto object = Asset::loadCookedAssetFromCatalog(*edited, id, open.validation.file);
        if (!object) return Core::failure(std::move(object.error()).withContext("merge", "read local edit"));
        if (object->header().targetPlatform != request.targetPlatform ||
            object->header().dependencyCount != entry->dependencyCount)
        {
            return Core::failure(editConflict(id, "Edited asset does not match its project Catalog"));
        }
        Asset::CatalogCookAssetSpec spec{.assetKind = entry->assetKind, .assetId = id,
                                         .assetTypeVersion = entry->assetTypeVersion};
        const auto payload = object->payload();
        spec.payload.assign(payload.begin(), payload.end());
        spec.dependencies.reserve(entry->dependencyCount);
        for (Core::u32 dep = 0; dep < entry->dependencyCount; ++dep)
        {
            const auto ref = object->dependency(dep);
            const auto declared = edited->dependency(i, dep);
            if (!ref || !declared || ref->assetId != declared->assetId ||
                ref->expectedKind != declared->expectedKind || ref->flags != declared->flags)
            {
                return Core::failure(editConflict(id, "Edited asset dependencies do not match the Catalog"));
            }
            spec.dependencies.push_back({.assetId = ref->assetId, .expectedKind = ref->expectedKind,
                                         .flags = ref->flags});
        }
        changes.assets.push_back(std::move(spec));
        carried[i] = true;
    }
    if (matchedBaseline != baseline->entryCount())
        return invalidState("Editing snapshot is missing objects from its original source Catalog");
    if (changes.assets.empty()) return Core::success();

    // The cooker checks the complete graph. Check the carried edges here so a
    // removed or retyped source dependency identifies both assets to the user.
    std::vector<bool> checkedAtlases;
    for (const auto& spec : changes.assets)
    {
        if (auto status = checkStopped(stop); !status) return status;
        for (const auto& ref : spec.dependencies)
        {
            const auto next = incoming.find(ref.assetId);
            const auto local = edited->find(ref.assetId);
            const auto target = next ? incoming.entry(*next)
                : local && carried[*local] ? edited->entry(*local) : std::nullopt;
            if (!target || target->assetKind != ref.expectedKind)
            {
                auto message = target ? "Import changes the kind of an asset required by a local edit"
                                      : "Import removes an asset required by a local edit";
                if (spec.assetKind == AssetFormat::AssetKind::Tileset)
                    message = "Import would remove a texture used by a sliced Tileset";
                return Core::failure(dependencyConflict(spec.assetId, ref.assetId, message));
            }
            // Unrelated imports read no extra texture data. Multiple grids
            // cut from the same changed atlas share a single size check.
            if (spec.assetKind != AssetFormat::AssetKind::Tileset || !local || !next ||
                sameCatalogObject(*edited, *local, incoming, *next)) continue;
            if (checkedAtlases.empty()) checkedAtlases.resize(incoming.entryCount());
            if (checkedAtlases[*next]) continue;
            if (auto status = checkReimportedAtlas(spec.assetId, ref.assetId, *edited, result,
                                                   open.validation.file, stop); !status) return status;
            checkedAtlases[*next] = true;
        }
    }

    std::vector<Core::AssetId> clean;
    clean.reserve(incoming.entryCount());
    for (Core::u32 i = 0; i < incoming.entryCount(); ++i)
    {
        if (replaced[i]) continue;
        const auto entry = incoming.entry(i);
        if (!entry) return invalidState("Missing object in the imported Catalog");
        clean.push_back(entry->assetId);
    }
    if (clean.size() + changes.assets.size() > config.validation.manifest.catalog.maxEntries)
        return Core::failure(Core::CoreErrorCode::CapacityExceeded, "Merged Catalog exceeds the Editor asset limit");
    if (auto status = checkStopped(stop); !status) return status;
    auto merged = Asset::cookAndStageIncrementalCatalogPackage(
        request.freshAuthoringRootUtf8, request.freshStageRootUtf8, incoming, clean, changes, config);
    if (!merged) return Core::failure(std::move(merged.error()).withContext("merge", "validate edited Catalog"));
    result.catalog = std::move(*merged);
    result.statistics.authoredObjectsPreserved = static_cast<Core::u32>(changes.assets.size());
    return Core::success();
}

void reportIngressCopying(void* context) noexcept
{
    auto* phase = static_cast<std::atomic<EditorSourceImportPhase>*>(context);
    if (phase != nullptr)
    {
        phase->store(EditorSourceImportPhase::Copying, std::memory_order_release);
    }
}

[[nodiscard]] Core::Result<EditorSourceImportWorkResult> executeImportWork(
    EditorSourceImportRequest& request,
    const EditorSourceImportWorker& worker,
    const EditorSourceImportServiceConfig& config,
    const std::stop_token stopToken,
    std::atomic<EditorSourceImportPhase>& phase)
{
    if (const auto status = checkStopped(stopToken); !status)
    {
        return Core::failure(std::move(status.error()));
    }

    // Keep ingress, selection validation, and the cooker on one physical root. Windows may
    // spell the same directory with an 8.3 component after canonicalization.
    auto canonicalSourceRoot = canonicalSourceRootUtf8(request.sourceRootUtf8);
    if (!canonicalSourceRoot)
    {
        return Core::failure(std::move(canonicalSourceRoot.error()));
    }
    request.sourceRootUtf8 = std::move(*canonicalSourceRoot);

    std::optional<EditorSourceImportIngress> ingress{};
    Core::u32 selectedPathCount = 0;
    Core::u32 addedUnitCount = 0;
    Core::u32 copiedFileCount = 0;
    Core::u32 reusedFileCount = 0;
    if (!request.selectedPathsUtf8.empty())
    {
        auto prepared = prepareEditorSourceImportIngress(
            request.sourceRootUtf8, request.selectedPathsUtf8, config.maxUnits, stopToken,
            EditorSourceImportIngressProgress{
                .context = &phase,
                .copyingStarted = &reportIngressCopying,
                .stageCatalogRootUtf8 = request.freshStageRootUtf8,
            });
        if (!prepared)
        {
            return Core::failure(std::move(prepared.error()));
        }
        selectedPathCount = static_cast<Core::u32>(request.selectedPathsUtf8.size());
        copiedFileCount = prepared->copiedFileCount();
        reusedFileCount = prepared->reusedFileCount();

        auto merged = mergeEditorSourceImportSelection(
            request.sourceRootUtf8, request.units, prepared->projectPathsUtf8(), config.maxUnits,
            request.selectedAudioStorage);
        if (!merged)
        {
            return Core::failure(std::move(merged.error()));
        }
        addedUnitCount = merged->addedUnitCount;
        if (request.selectedAudioStorage.empty()) {
            // Only new ordinary selections use the automatic policy. A rescan
            // must never change a user's explicit PCM or streaming preference.
            for (auto index = request.units.size(); index < merged->intendedUnits.size(); ++index) {
                auto& unit = merged->intendedUnits[index];
                if (unit.kind != EditorSourceImportUnitKind::Audio) continue;
                if (auto status = checkStopped(stopToken); !status) return Core::failure(std::move(status.error()));
                auto bytes = Core::readFile(unit.sourcePathUtf8, {
                    .maxBytes = Audio::AudioDecodeConfig{}.maxEncodedBytes,
                    .memoryResource = std::pmr::new_delete_resource()});
                if (!bytes) return Core::failure(std::move(bytes.error()));
                auto decoder = Audio::AudioDecoder::open(*bytes);
                if (!decoder) return Core::failure(std::move(decoder.error()));
                const auto channels = decoder->channels();
                if (channels && (decoder->frameCount() == 0 || decoder->frameCount() >
                    AssetFormat::AudioClipWire::MaxMemoryPcmBytes / sizeof(float) / channels)) {
                    unit.audioStorage = AssetFormat::AudioClipStorage::EncodedStream;
                }
            }
        }
        request.units = std::move(merged->intendedUnits);
        ingress.emplace(std::move(*prepared));
    }
    else
    {
        auto validated = validateEditorSourceImportIntendedSet(
            request.sourceRootUtf8, request.units, config.maxUnits);
        if (!validated)
        {
            return Core::failure(std::move(validated.error()));
        }
        request.units = std::move(*validated);
    }

    if (const auto status = checkStopped(stopToken); !status)
    {
        return Core::failure(std::move(status.error()));
    }
    phase.store(EditorSourceImportPhase::Cooking, std::memory_order_release);
    auto result = worker(request, stopToken);
    if (!result)
    {
        return Core::failure(std::move(result.error()));
    }
    if (const auto status = checkStopped(stopToken); !status)
    {
        return Core::failure(std::move(status.error()));
    }

    result->intendedUnits = std::move(request.units);
    if (ingress.has_value())
    {
        if (auto status = ingress->validateFiles(stopToken); !status)
        {
            return Core::failure(std::move(status.error()));
        }
        result->ingress.emplace(std::move(*ingress));
    }
    result->selectedPathCount = selectedPathCount;
    result->addedUnitCount = addedUnitCount;
    result->copiedFileCount = copiedFileCount;
    result->reusedFileCount = reusedFileCount;
    return result;
}

[[nodiscard]] Core::Result<EditorSourceImportMode>
editorImportMode(Asset::SourceImportPipelineMode mode)
{
    switch (mode)
    {
    case Asset::SourceImportPipelineMode::CleanReuse:
        return EditorSourceImportMode::CleanReuse;
    case Asset::SourceImportPipelineMode::FullRecook:
        return EditorSourceImportMode::FullRecook;
    case Asset::SourceImportPipelineMode::IncrementalRecook:
        return EditorSourceImportMode::IncrementalRecook;
    }
    return Core::failure(Core::CoreErrorCode::Internal,
                         "Asset source import pipeline returned an invalid mode");
}

} // namespace

// A source import owns its texture and all cells. Read the authored options
// from that exact, validated package and check them against the settings hash
// when restoring. Output order is by AssetId, not by importer role.
Core::Result<Asset::TextureImportSettings> readTextureImportSettings(
    const Asset::CatalogSnapshot& catalog, Core::AssetId texture, Core::AssetId cell, Core::u32 cellCount)
{
    const Asset::CookedAssetFileLoadConfig config{.memoryResource = std::pmr::new_delete_resource()};
    auto file = Asset::loadCookedAssetFromCatalog(catalog, texture, config);
    if (!file) return Core::failure(std::move(file.error()));
    auto view = Asset::parseTexture2DFromCooked(*file);
    if (!view) return Core::failure(std::move(view.error()));
    Asset::TextureImportSettings settings{.colorSpace = view->colorSpace, .filter = view->sampler.minFilter,
        .wrap = view->sampler.wrapU, .mipmaps = view->levelCount > 1U,
        .compression = view->pixelFormat == AssetFormat::Texture2DPixelFormat::Bc1Rgba
            ? Asset::TextureImportCompression::Bc1 : view->pixelFormat == AssetFormat::Texture2DPixelFormat::Bc3Rgba
            ? Asset::TextureImportCompression::Bc3 : Asset::TextureImportCompression::Rgba8};
    if (cellCount != 0U) {
        auto sprite = Asset::loadCookedAssetFromCatalog(catalog, cell, config);
        if (!sprite) return Core::failure(std::move(sprite.error()));
        auto region = Asset::parseSpriteFromCooked(*sprite);
        if (!region) return Core::failure(std::move(region.error()));
        const float w = region->u1 - region->u0, h = region->v1 - region->v0;
        if (!(w > 0.0005F && h > 0.0005F)) return Core::failure(
            Core::CoreErrorCode::InvalidArgument, "Invalid sprite sheet cell dimensions");
        settings.columns = static_cast<Core::u16>(std::lround(1.0F / w));
        settings.rows = static_cast<Core::u16>(std::lround(1.0F / h));
        if (!settings.sheet() || static_cast<Core::u32>(settings.columns) * settings.rows != cellCount) {
            return Core::failure(Core::CoreErrorCode::InvalidArgument, "Sprite sheet output count mismatch");
        }
    }
    return settings;
}

std::string sheetCellLabel(const Asset::CatalogSnapshot& catalog, Core::AssetId cell)
{
    auto sprite = Asset::loadCookedAssetFromCatalog(catalog, cell, {.memoryResource = std::pmr::new_delete_resource()});
    if (!sprite) return {};
    auto region = Asset::parseSpriteFromCooked(*sprite);
    if (!region) return {};
    const float w = region->u1 - region->u0, h = region->v1 - region->v0;
    if (!(w > 0.0005F && h > 0.0005F)) return {};
    return std::format(" [{:02},{:02}]", std::lround(region->v0 / h) + 1L, std::lround(region->u0 / w) + 1L);
}

Asset::CatalogPackageStageConfig
makeEditorSourceImportStageConfig(std::pmr::memory_resource& transientMemory) noexcept
{
    Asset::CatalogPackageStageConfig config{};
    Tina::EditorApp::Detail::applyEditorCatalogLimits(config.validation.manifest.catalog);
    // The validated snapshot crosses the worker boundary. Its allocations must outlive the
    // request-local validation pool, while file buffers remain transient and are released here.
    config.validation.manifest.catalog.memoryResource = std::pmr::new_delete_resource();
    config.validation.validation.file.memoryResource = &transientMemory;
    config.validation.validation.verifyTypedPayload = true;
    return config;
}

EditorSourceImportWorker makeEditorSourceImportPipelineWorker()
{
    return [](const EditorSourceImportRequest& request,
              std::stop_token stopToken) -> Core::Result<EditorSourceImportWorkResult> {
        Core::MemoryTracker transientTracker{};
        Core::CountingMemoryResource transientUpstream{
            transientTracker, Core::MemoryTag::Cooker,
            *std::pmr::new_delete_resource()};
        std::pmr::unsynchronized_pool_resource transientMemory{&transientUpstream};
        const Asset::CatalogPackageStageConfig stageConfig =
            makeEditorSourceImportStageConfig(transientMemory);
        std::vector<Asset::SourceImportPipelineUnit> units;
        units.reserve(request.units.size());
        for (const auto& unit : request.units)
        {
            Asset::SourceImportPipelineUnitKind pipelineKind =
                Asset::SourceImportPipelineUnitKind::CatalogRecipe;
            switch (unit.kind)
            {
            case EditorSourceImportUnitKind::CatalogRecipe:
                pipelineKind = Asset::SourceImportPipelineUnitKind::CatalogRecipe;
                break;
            case EditorSourceImportUnitKind::Gltf:
                pipelineKind = Asset::SourceImportPipelineUnitKind::Gltf;
                break;
            case EditorSourceImportUnitKind::Texture:
                pipelineKind = Asset::SourceImportPipelineUnitKind::Texture;
                break;
            case EditorSourceImportUnitKind::Audio:
                pipelineKind = Asset::SourceImportPipelineUnitKind::Audio;
                break;
            }
            units.push_back(Asset::SourceImportPipelineUnit{
                .kind = pipelineKind,
                .sourceUtf8Path = unit.sourcePathUtf8,
                .gltfIds = unit.gltfIds,
                .mediaAssetId = unit.mediaAssetId,
                .audioStorage = unit.audioStorage,
                .texture = unit.texture,
            });
        }

        // The Asset boundary takes a Core::CancellationToken, not a std::stop_token, because
        // libc++ keeps stop_token experimental through NDK 28. Desktop keeps std::jthread, so
        // bridge the two here. std::stop_callback rather than polling the token: it also runs
        // immediately if a stop was already requested before this point, so a cancel that
        // lands between the request and the pipeline call is not lost. It sets a latched
        // atomic flag, which is all the pipeline reads between work items.
        Core::CancellationSignal cancellation;
        const std::stop_callback forwardStop{stopToken,
                                             [&cancellation]() noexcept { cancellation.requestCancellation(); }};

        auto pipeline = Asset::executeSourceImportPipeline(
            Asset::SourceImportPipelineRequest{
                .sourceRootUtf8 = request.sourceRootUtf8,
                .targetPlatform = request.targetPlatform,
                .units = units,
                .baselineCatalogRootUtf8 = request.baselineCatalogRootUtf8,
                .baselineStateUtf8Path = request.baselineStatePathUtf8,
                .stageCatalogRootUtf8 = request.freshStageRootUtf8,
                .stageStateUtf8Path = request.freshStageStatePathUtf8,
                .stageConfig = stageConfig,
                .derivedCacheRootUtf8 = request.derivedCacheRootUtf8,
            },
            Core::CancellationToken{cancellation});
        if (!pipeline)
        {
            return Core::failure(std::move(pipeline.error()).withContext(
                "EditorSourceImportService", "executeSourceImportPipeline"));
        }

        const std::string_view expectedCatalogRoot = pipeline->stageCreated
                                                         ? request.freshStageRootUtf8
                                                         : request.baselineCatalogRootUtf8;
        const std::string_view expectedStatePath = pipeline->stageCreated
                                                       ? request.freshStageStatePathUtf8
                                                       : request.baselineStatePathUtf8;
        if (pipeline->catalogRootUtf8 != expectedCatalogRoot ||
            pipeline->stateUtf8Path != expectedStatePath ||
            (pipeline->stageCreated && !pipeline->importStateCommitted))
        {
            return Core::failure(Core::CoreErrorCode::Internal,
                                 "Asset source import pipeline returned unexpected stage ownership");
        }

        auto mode = editorImportMode(pipeline->mode);
        if (!mode)
        {
            return Core::failure(std::move(mode.error()));
        }
        EditorSourceImportWorkResult result{
            .catalog = std::move(pipeline->catalog),
            .statistics = EditorSourceImportStatistics{
                .mode = *mode,
                .unitsTotal = pipeline->unitsTotal,
                .unitsRecooked = pipeline->unitsRecooked,
                .unitsRemoved = pipeline->unitsRemoved,
                .objectsReused = pipeline->objectsReused,
                .objectsCooked = pipeline->objectsCooked,
                .cookedPayloadBytes = pipeline->cookedPayloadBytes,
            },
            .stageCreated = pipeline->stageCreated,
            .unitOutputs = std::move(pipeline->unitOutputs),
        };
        // Keep the identities of the files that produced the Ready snapshot.
        // A replacement during a long wait must not become the reopen target.
        if (result.stageCreated) {
            auto package = sourceFileStamp(Core::Detail::pathFromUtf8Bytes(request.freshStageRootUtf8) /
                                           Asset::DefaultCatalogPackageRelativePath);
            if (!package) return Core::failure(std::move(package.error()));
            auto state = sourceFileStamp(Core::Detail::pathFromUtf8Bytes(request.freshStageStatePathUtf8));
            if (!state) return Core::failure(std::move(state.error()));
            result.files.sourcePackage = *package;
            result.files.state = *state;
        }
        if (auto status = mergeAuthoredObjects(request, result, stageConfig, stopToken); !status)
        {
            return Core::failure(std::move(status.error()));
        }
        if (result.statistics.authoredObjectsPreserved != 0U) {
            auto package = sourceFileStamp(Core::Detail::pathFromUtf8Bytes(request.freshAuthoringRootUtf8) /
                                           Asset::DefaultCatalogPackageRelativePath);
            if (!package) return Core::failure(std::move(package.error()));
            result.files.editingPackage = *package;
        }
        const Core::MemoryStatistics transientPeakStatistics =
            transientTracker.snapshot(Core::MemoryTag::Cooker);
        transientMemory.release();
        const Core::MemoryStatistics transientReleasedStatistics =
            transientTracker.snapshot(Core::MemoryTag::Cooker);
        result.statistics.transientMemoryPeakBytes =
            static_cast<Core::u64>(transientPeakStatistics.peakBytes);
        result.statistics.transientMemoryBytesAfterRelease =
            static_cast<Core::u64>(transientReleasedStatistics.currentBytes);
        return result;
    };
}

class EditorSourceImportService::Impl final {
public:
    Impl(EditorSourceImportWorker sourceWorker, EditorSourceImportServiceConfig sourceConfig)
        : ownerThread(std::this_thread::get_id()), worker(std::move(sourceWorker)), config(sourceConfig)
    {
    }

    ~Impl() noexcept
    {
        if (rollbackTask.valid()) rollbackTask.wait();
        if (workerThread.joinable())
        {
            workerThread.request_stop();
        }
    }

    [[nodiscard]] Core::Status ensureOwnerThread() const
    {
        if (std::this_thread::get_id() != ownerThread)
        {
            return Core::failure(Core::CoreErrorCode::InvalidArgument,
                                 "Editor source import service called from a non-owner thread");
        }
        return Core::success();
    }

    // A late cancellation can find a complete batch either side of poll().
    // Retire the owning Browser index with the copies, off the cancel frame.
    void takeCancelledBatch(std::optional<EditorSourceImportIngress>& ingress,
                            std::optional<Editor::ProjectAssetBrowserModel>& browser) noexcept
    {
        if (ingress) cancelledIngress.emplace(std::move(*ingress));
        if (browser) cancelledBrowser.emplace(std::move(*browser));
    }

    void releaseCancelledBatch() noexcept
    {
        cancelledBrowser.reset();
        cancelledIngress.reset();
    }

    Core::Status rollbackCancelled() noexcept
    {
        releaseCancelledBatch();
        return rollbackTransaction->rollback();
    }

    std::thread::id ownerThread{};
    EditorSourceImportWorker worker{};
    const EditorSourceImportServiceConfig config;
    EditorSourceImportServiceState currentState = EditorSourceImportServiceState::Idle;
    std::jthread workerThread{};
    std::shared_ptr<EditorSourceImportCompletion> completion{};
    std::optional<EditorSourceImportReadyStage> ready{};
    std::optional<Core::Error> lastFailure{};
    EditorSourceImportTransaction* rollbackTransaction = nullptr;
    std::optional<EditorSourceImportIngress> cancelledIngress{};
    std::optional<Editor::ProjectAssetBrowserModel> cancelledBrowser{};
    std::future<Core::Status> rollbackTask{};
};

EditorSourceImportService::EditorSourceImportService(EditorSourceImportWorker worker,
                                                     EditorSourceImportServiceConfig config)
    : impl_(std::make_unique<Impl>(std::move(worker), config))
{
}

EditorSourceImportService::~EditorSourceImportService() noexcept = default;

auto EditorSourceImportService::prepare(EditorSourceImportRequest request) const
    -> Core::Result<PreparedRequest>
{
    if (auto status = validateConfig(impl_->config); !status) return Core::failure(std::move(status.error()));
    if (auto status = validateRequest(request, impl_->config); !status) return Core::failure(std::move(status.error()));
    return PreparedRequest{*this, std::move(request)};
}

Core::Status EditorSourceImportService::start(EditorSourceImportRequest request)
{
    auto prepared = prepare(std::move(request));
    if (!prepared) return Core::failure(std::move(prepared.error()));
    return start(std::move(*prepared));
}

Core::Status EditorSourceImportService::start(PreparedRequest prepared)
{
    if (const auto status = impl_->ensureOwnerThread(); !status)
    {
        return status;
    }
    if (impl_->currentState != EditorSourceImportServiceState::Idle)
    {
        return invalidState("Editor source import start requires Idle state");
    }
    if (!impl_->worker)
    {
        return Core::failure(Core::CoreErrorCode::InvalidArgument,
                             "Editor source import worker is not configured");
    }
    if (prepared.service_ != this) return invalidState("Source import request belongs to a different service");
    auto& request = prepared.request_;

    try
    {
        auto completion = std::make_shared<EditorSourceImportCompletion>();
        auto worker = impl_->worker;
        const auto config = impl_->config;
        impl_->workerThread = std::jthread(
            [completion, worker = std::move(worker), request = std::move(request), config](
                std::stop_token stopToken) mutable {
                try
                {
                    auto result = executeImportWork(
                        request, worker, config, stopToken, completion->phase);
                    if (!result)
                    {
                        completion->result.emplace(Core::failure(
                            boundedError(std::move(result.error()), config)));
                    }
                    else if (!stopToken.stop_requested())
                    {
                        completion->result.emplace(prepareReadyStage(std::move(*result), std::move(request)));
                    }
                }
                catch (const std::bad_alloc&)
                {
                    completion->result.emplace(Core::failure(
                        Core::CoreErrorCode::OutOfMemory,
                        "Editor source import worker allocation failed"));
                }
                catch (const std::exception&)
                {
                    completion->result.emplace(Core::failure(
                        Core::CoreErrorCode::Internal,
                        "Editor source import worker threw an exception"));
                }
                catch (...)
                {
                    completion->result.emplace(Core::failure(
                        Core::CoreErrorCode::Internal,
                        "Editor source import worker failed with an unknown exception"));
                }
                // Release the batch (including any ingress rollback) on the worker
                // before the owner can observe completion and join it.
                if (stopToken.stop_requested()) completion->result.reset();
                request = {};
                worker = {};
                completion->finished.store(true, std::memory_order_release);
            });
        impl_->completion = std::move(completion);
        impl_->currentState = EditorSourceImportServiceState::Running;
        return Core::success();
    }
    catch (const std::bad_alloc&)
    {
        return Core::failure(Core::CoreErrorCode::OutOfMemory,
                             "Editor source import worker launch allocation failed");
    }
    catch (const std::system_error& error)
    {
        Core::Error result{Core::CoreErrorCode::Internal,
                           "Editor source import worker thread launch failed"};
        result.setNativeCode(static_cast<Core::i64>(error.code().value()));
        return Core::failure(std::move(result));
    }
}

Core::Status EditorSourceImportService::poll()
{
    if (const auto status = impl_->ensureOwnerThread(); !status)
    {
        return status;
    }
    if (!workerActive() ||
        (impl_->completion && !impl_->completion->finished.load(std::memory_order_acquire)))
    {
        return Core::success();
    }
    if (impl_->currentState == EditorSourceImportServiceState::Cancelling)
    {
        if (impl_->rollbackTask.valid()) {
            if (impl_->rollbackTask.wait_for(std::chrono::seconds{0}) != std::future_status::ready)
                return Core::success();
        } else if (impl_->rollbackTransaction) {
            // Never overlap the cooker with a filesystem rollback. The index
            // owns its descriptors and has no references to the Catalog or UI.
            if (impl_->workerThread.joinable()) impl_->workerThread.join();
            if (impl_->completion && impl_->completion->result && *impl_->completion->result) {
                auto& result = **impl_->completion->result;
                impl_->takeCancelledBatch(result.ingress, result.browser);
            }
            impl_->completion.reset();
            try {
                impl_->rollbackTask = std::async(std::launch::async, &Impl::rollbackCancelled, impl_.get());
                return Core::success();
            } catch (const std::system_error&) {
                // Under thread pressure, finish safely on this poll instead.
            } catch (const std::bad_alloc&) {
                // The transaction and all copies are still owned here.
            }
        }
        return joinCancelled();
    }

    impl_->workerThread.join();
    auto completion = std::move(impl_->completion);
    auto& result = *completion->result;
    if (!result)
    {
        impl_->lastFailure.emplace(std::move(result.error()));
        impl_->currentState = EditorSourceImportServiceState::Failed;
        return Core::success();
    }

    impl_->ready.emplace(std::move(*result));
    impl_->currentState = EditorSourceImportServiceState::Ready;
    return Core::success();
}

Core::Status EditorSourceImportService::requestCancel(EditorSourceImportTransaction* transaction)
{
    if (const auto status = impl_->ensureOwnerThread(); !status)
    {
        return status;
    }
    if (impl_->currentState == EditorSourceImportServiceState::Cancelling)
    {
        return Core::success();
    }
    if (impl_->currentState == EditorSourceImportServiceState::Ready) {
        impl_->takeCancelledBatch(impl_->ready->ingress, impl_->ready->browser);
        impl_->ready.reset();
    } else if (impl_->currentState != EditorSourceImportServiceState::Running &&
               !(impl_->currentState == EditorSourceImportServiceState::Idle && transaction))
    {
        return invalidState("Editor source import cancel requires Running or Ready state or a staged transaction");
    }

    impl_->rollbackTransaction = transaction;
    impl_->currentState = EditorSourceImportServiceState::Cancelling;
    if (impl_->workerThread.joinable()) impl_->workerThread.request_stop();
    return Core::success();
}

Core::Status EditorSourceImportService::joinCancelled()
{
    if (const auto status = impl_->ensureOwnerThread(); !status)
    {
        return status;
    }
    if (impl_->currentState != EditorSourceImportServiceState::Cancelling)
    {
        return invalidState("Editor source import join requires Cancelling state");
    }

    // Cancellation wins even if the worker published a result just before request_stop().
    if (impl_->workerThread.joinable()) impl_->workerThread.join();
    impl_->completion.reset();
    Core::Status rollback = Core::success();
    if (impl_->rollbackTask.valid()) rollback = impl_->rollbackTask.get();
    else if (impl_->rollbackTransaction) rollback = impl_->rollbackCancelled();
    else impl_->releaseCancelledBatch();
    impl_->rollbackTransaction = nullptr;
    impl_->currentState = EditorSourceImportServiceState::Idle;
    return rollback;
}

Core::Result<std::vector<EditorSourceImportUnit>> EditorSourceImportService::commitReady()
{
    if (const auto status = impl_->ensureOwnerThread(); !status)
    {
        return Core::failure(status.error());
    }
    if (impl_->currentState != EditorSourceImportServiceState::Ready)
    {
        return Core::failure(Core::CoreErrorCode::InvalidArgument,
                             "Editor source import commit requires Ready state");
    }
    if (impl_->ready->ingress.has_value())
    {
        impl_->ready->ingress->commit();
    }
    auto intendedUnits = std::move(impl_->ready->intendedUnits);
    impl_->ready.reset();
    impl_->currentState = EditorSourceImportServiceState::Idle;
    return intendedUnits;
}

Core::Status EditorSourceImportService::discardReady()
{
    if (const auto status = impl_->ensureOwnerThread(); !status)
    {
        return status;
    }
    if (impl_->currentState != EditorSourceImportServiceState::Ready)
    {
        return invalidState("Editor source import discard requires Ready state");
    }
    impl_->ready.reset();
    impl_->currentState = EditorSourceImportServiceState::Idle;
    return Core::success();
}

Core::Status EditorSourceImportService::dismissFailure()
{
    if (const auto status = impl_->ensureOwnerThread(); !status)
    {
        return status;
    }
    if (impl_->currentState != EditorSourceImportServiceState::Failed)
    {
        return invalidState("Editor source import failure dismissal requires Failed state");
    }
    impl_->lastFailure.reset();
    impl_->currentState = EditorSourceImportServiceState::Idle;
    return Core::success();
}

EditorSourceImportServiceState EditorSourceImportService::state() const noexcept
{
    return impl_->currentState;
}

bool EditorSourceImportService::workerActive() const noexcept
{
    return state() == EditorSourceImportServiceState::Running ||
           state() == EditorSourceImportServiceState::Cancelling;
}

EditorSourceImportPhase EditorSourceImportService::phase() const noexcept
{
    switch (impl_->currentState)
    {
    case EditorSourceImportServiceState::Idle:
        return EditorSourceImportPhase::Idle;
    case EditorSourceImportServiceState::Running:
        return impl_->completion != nullptr
                   ? impl_->completion->phase.load(std::memory_order_acquire)
                   : EditorSourceImportPhase::Preparing;
    case EditorSourceImportServiceState::Cancelling:
        return EditorSourceImportPhase::Cancelling;
    case EditorSourceImportServiceState::Ready:
        return EditorSourceImportPhase::ReadyToCommit;
    case EditorSourceImportServiceState::Failed:
        return EditorSourceImportPhase::Failed;
    }
    return EditorSourceImportPhase::Failed;
}

EditorSourceImportReadyStage* EditorSourceImportService::readyStage() noexcept
{
    return impl_->ready ? &*impl_->ready : nullptr;
}

const EditorSourceImportReadyStage* EditorSourceImportService::readyStage() const noexcept
{
    return impl_->ready ? &*impl_->ready : nullptr;
}

const Core::Error* EditorSourceImportService::failure() const noexcept
{
    return impl_->lastFailure ? &*impl_->lastFailure : nullptr;
}

} // namespace Tina::EditorApp::Detail
