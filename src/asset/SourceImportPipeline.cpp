#include <tina/asset/SourceImportPipeline.hpp>

#include "core/io/PathUtil.hpp"

#include <tina/asset/AssetErrors.hpp>
#include <tina/asset/CatalogPackage.hpp>
#include <tina/asset/CatalogPackageChangeDetector.hpp>
#include <tina/asset/MediaCook.hpp>
#include "CatalogPackageValidator.hpp"
#include "SourceImportCook.hpp"
#include "SourceImportExecutor.hpp"
#include <tina/asset/SourceImportPlan.hpp>
#include <tina/asset_format/AssetFormatErrors.hpp>
#include <tina/asset_format/ShaderPayload.hpp>
#include <tina/core/io/ReadFile.hpp>
#include <tina/core/text/Utf8.hpp>

#include <algorithm>
#include <exception>
#include <filesystem>
#include <limits>
#include <memory_resource>
#include <map>
#include <new>
#include <optional>
#include <utility>
#include <vector>

namespace Tina::Asset {
namespace {

struct LoadedBaseline final {
    std::pmr::vector<std::byte> stateBytes{};
    AssetFormat::SourceImportMetadataView metadata{};
    AssetFormat::SourceImportManifestRevision revision{};
};

struct BaselineLoadResult final {
    std::optional<LoadedBaseline> baseline{};
    SourceImportProbeState probeState = SourceImportProbeState::NoBaseline;
    SourceImportProbeReason probeReason = SourceImportProbeReason::CatalogNotFound;
    CatalogSnapshot catalog{};
};

using Detail::checkStopped;

[[nodiscard]] Core::Result<std::filesystem::path> resolvePipelinePath(std::string_view utf8Path)
{
    if (utf8Path.empty() || !Core::isStrictUtf8WithoutNul(utf8Path))
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                             "source import pipeline path is invalid");
    }
    std::error_code errorCode;
    auto resolved = std::filesystem::weakly_canonical(Core::Detail::pathFromUtf8Bytes(utf8Path), errorCode);
    if (errorCode)
    {
        return Core::failure(Core::Error{Core::CoreErrorCode::Io,
                                         "failed to resolve source import pipeline path"}
                                 .setNativeCode(errorCode.value()));
    }
    return resolved.lexically_normal();
}

[[nodiscard]] Core::Status validateRequest(const SourceImportPipelineRequest& request)
{
    if (request.sourceRootUtf8.empty() ||
        request.baselineCatalogRootUtf8.empty() || request.baselineStateUtf8Path.empty() ||
        !Core::isStrictUtf8WithoutNul(request.sourceRootUtf8))
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                             "source import pipeline requires source, baseline, and state paths");
    }
    if (request.targetPlatform == AssetFormat::TargetPlatform::Invalid)
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                             "source import pipeline target platform must be explicit");
    }
    if (request.units.size() > static_cast<Core::usize>((std::numeric_limits<Core::u32>::max)()))
    {
        return Core::failure(AssetErrorCode::SourceImportCaptureCapacityExceeded,
                             "source import pipeline unit count exceeds u32");
    }
    if (request.stageCatalogRootUtf8.empty() != request.stageStateUtf8Path.empty())
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                             "source import stage Catalog and state paths are required together");
    }
    for (const auto& unit : request.units)
    {
        if (unit.sourceUtf8Path.empty() || !Core::isStrictUtf8WithoutNul(unit.sourceUtf8Path))
        {
            return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                 "source import unit path is invalid");
        }
        if (unit.kind != SourceImportPipelineUnitKind::CatalogRecipe &&
            unit.kind != SourceImportPipelineUnitKind::Gltf &&
            unit.kind != SourceImportPipelineUnitKind::Texture &&
            unit.kind != SourceImportPipelineUnitKind::Audio)
        {
            return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                 "source import unit kind is invalid");
        }
        if (unit.mediaAssetId &&
            unit.kind != SourceImportPipelineUnitKind::Texture &&
            unit.kind != SourceImportPipelineUnitKind::Audio)
        {
            return Core::failure(
                AssetErrorCode::InvalidCatalogConfig,
                "source import media AssetId override requires a Texture or Audio unit");
        }
    }

    auto baselineRoot = resolvePipelinePath(request.baselineCatalogRootUtf8);
    auto baselineState = resolvePipelinePath(request.baselineStateUtf8Path);
    if (!baselineRoot || !baselineState)
    {
        return Core::failure(!baselineRoot ? std::move(baselineRoot.error())
                                           : std::move(baselineState.error()));
    }
    if (Core::Detail::pathsOverlap(*baselineState, *baselineRoot))
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                             "source import state must remain outside the Catalog root");
    }
    if (!request.stageCatalogRootUtf8.empty())
    {
        auto stageRoot = resolvePipelinePath(request.stageCatalogRootUtf8);
        auto stageState = resolvePipelinePath(request.stageStateUtf8Path);
        if (!stageRoot || !stageState)
        {
            return Core::failure(!stageRoot ? std::move(stageRoot.error())
                                            : std::move(stageState.error()));
        }
        if (Core::Detail::pathsOverlap(*stageRoot, *baselineRoot) ||
            Core::Detail::pathsOverlap(*stageRoot, *baselineState) ||
            Core::Detail::pathsOverlap(*stageState, *baselineRoot) ||
            Core::Detail::pathsOverlap(*stageState, *stageRoot) ||
            Core::Detail::pathsOverlap(*stageState, *baselineState))
        {
            return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                 "source import fresh stage paths overlap existing roots or state");
        }
        std::error_code errorCode;
        const bool stageStateExists = std::filesystem::exists(*stageState, errorCode);
        if (errorCode)
        {
            return Core::failure(Core::Error{Core::CoreErrorCode::Io,
                                             "failed to inspect source import stage state"}
                                     .setNativeCode(errorCode.value()));
        }
        if (stageStateExists)
        {
            return Core::failure(Core::CoreErrorCode::AlreadyExists,
                                 "source import stage state already exists");
        }
    }
    return Core::success();
}

[[nodiscard]] std::pmr::memory_resource*
pipelineMemory(const SourceImportPipelineRequest& request) noexcept
{
    return request.stageConfig.validation.manifest.catalog.memoryResource;
}

// Bind state to the same immutable mapping as the snapshot, even across atomic replacement.
[[nodiscard]] Core::Result<AssetFormat::SourceImportManifestRevision>
pinnedRevision(const CatalogSnapshot& snapshot)
{
    auto revision = captureCatalogSnapshotRevision(snapshot);
    if (!revision) return Core::failure(std::move(revision.error()));
    return AssetFormat::SourceImportManifestRevision{
        .manifestDigest = revision->manifestDigest,
        .manifestBytes = revision->manifestBytes,
    };
}

[[nodiscard]] Core::Result<BaselineLoadResult>
loadBaseline(const SourceImportPipelineRequest& request)
{
    auto config = request.stageConfig.validation;
    config.packageRelativePath = DefaultCatalogPackageRelativePath;
    config.objectValidation = CatalogObjectValidation::OnDemand;
    auto catalog = openCatalogPackage(request.baselineCatalogRootUtf8, config);
    if (!catalog)
    {
        if (catalog.error().code == Core::CoreErrorCode::NotFound)
        {
            const auto path = Core::Detail::pathFromUtf8Bytes(request.baselineCatalogRootUtf8) /
                              Core::Detail::pathFromUtf8Bytes(DefaultCatalogPackageRelativePath);
            std::error_code ec;
            if (!std::filesystem::exists(path, ec) && !ec) return BaselineLoadResult{};
        }
        return Core::failure(std::move(catalog.error()));
    }
    auto revision = pinnedRevision(*catalog);
    if (!revision) return Core::failure(std::move(revision.error()));

    auto stateBytes = Core::readFile(
        request.baselineStateUtf8Path,
        Core::ReadFileConfig{.maxBytes = Core::MaxReadFileBytes,
                             .memoryResource = pipelineMemory(request)});
    if (!stateBytes)
    {
        if (stateBytes.error().code == Core::CoreErrorCode::NotFound)
        {
            return BaselineLoadResult{
                .probeReason = SourceImportProbeReason::StateNotFound,
                .catalog = std::move(*catalog),
            };
        }
        return Core::failure(std::move(stateBytes.error()));
    }
    auto metadata = AssetFormat::parseSourceImportMetadataView(*stateBytes);
    if (!metadata)
    {
        if (metadata.error().code == AssetFormat::AssetFormatErrorCode::UnsupportedSchema)
        {
            return BaselineLoadResult{
                .probeState = SourceImportProbeState::Dirty,
                .probeReason = SourceImportProbeReason::StateSchemaChanged,
                .catalog = std::move(*catalog),
            };
        }
        return Core::failure(std::move(metadata.error()));
    }
    const auto& importRevision = *revision;
    if (const auto status = validateSourceImportCatalogBinding(*metadata, importRevision); !status)
    {
        return BaselineLoadResult{
            .probeState = SourceImportProbeState::Dirty,
            .probeReason = SourceImportProbeReason::CatalogRevisionChanged,
            .catalog = std::move(*catalog),
        };
    }
    if (const auto status = validateSourceImportCatalogOutputs(*metadata, *catalog); !status)
    {
        return BaselineLoadResult{
            .probeState = SourceImportProbeState::Dirty,
            .probeReason = SourceImportProbeReason::CatalogOutputChanged,
            .catalog = std::move(*catalog),
        };
    }
    return BaselineLoadResult{
        .baseline = LoadedBaseline{
            .stateBytes = std::move(*stateBytes),
            .metadata = *metadata,
            .revision = importRevision,
        },
        .probeState = SourceImportProbeState::Dirty,
        .probeReason = SourceImportProbeReason::None,
        .catalog = std::move(*catalog),
    };
}

[[nodiscard]] Core::Result<SourceImportUnitProbeDesc>
makeProbeDesc(const SourceImportPipelineUnit& unit, std::string_view sourceRoot,
              AssetFormat::TargetPlatform targetPlatform)
{
    switch (unit.kind)
    {
    case SourceImportPipelineUnitKind::CatalogRecipe:
        return makeCatalogRecipeSourceImportProbeDesc(sourceRoot, unit.sourceUtf8Path,
                                                      targetPlatform);
    case SourceImportPipelineUnitKind::Gltf:
        return makeGltfSourceImportProbeDesc(sourceRoot, unit.sourceUtf8Path, unit.gltfIds);
    case SourceImportPipelineUnitKind::Texture:
        return makeTextureSourceImportProbeDesc(
            sourceRoot, unit.sourceUtf8Path, unit.mediaAssetId, unit.texture);
    case SourceImportPipelineUnitKind::Audio:
        return makeAudioSourceImportProbeDesc(
            sourceRoot, unit.sourceUtf8Path, unit.mediaAssetId, unit.audioStorage);
    }
    return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                         "source import unit kind is unsupported");
}

[[nodiscard]] Core::Result<CatalogCookSourceResult>
cookUnit(const SourceImportPipelineUnit& unit, const SourceImportPipelineRequest& request,
         Core::CancellationToken cancellation)
{
    const SourceImportCaptureConfig capture{.sourceRootUtf8 = request.sourceRootUtf8,
                                            .derivedCacheRootUtf8 = request.derivedCacheRootUtf8};
    switch (unit.kind)
    {
    case SourceImportPipelineUnitKind::CatalogRecipe:
        return Detail::loadCatalogCookRecipeFileInternal(unit.sourceUtf8Path, &capture, cancellation);
    case SourceImportPipelineUnitKind::Gltf:
        return Detail::cookGltfSource(
            unit.sourceUtf8Path, request.targetPlatform, &capture, unit.gltfIds,
            [cancellation](std::string_view phase) -> Core::Status {
                if (auto stopped = checkStopped(cancellation); !stopped)
                    return Core::failure(std::move(stopped.error()).withContext("gltfSource", phase));
                return Core::success();
            });
    case SourceImportPipelineUnitKind::Texture:
        return Detail::cookTextureSource(unit.sourceUtf8Path, request.targetPlatform, capture,
                                         unit.mediaAssetId, unit.texture, cancellation);
    case SourceImportPipelineUnitKind::Audio:
        return Detail::cookAudioSource(unit.sourceUtf8Path, request.targetPlatform, capture,
                                       unit.mediaAssetId, unit.audioStorage, cancellation);
    }
    return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                         "source import unit kind is unsupported");
}

[[nodiscard]] Core::Status appendCookRequest(CatalogCookRequest& combined,
                                             CatalogCookRequest source)
{
    if (combined.targetPlatform != source.targetPlatform)
    {
        return Core::failure(AssetErrorCode::SourceImportTargetPlatformMismatch,
                             "source import units target different platforms");
    }
    for (auto& asset : source.assets)
    {
        combined.assets.push_back(std::move(asset));
    }
    return Core::success();
}

[[nodiscard]] Core::u64 cookedPayloadBytes(const CatalogCookRequest& request) noexcept
{
    Core::u64 total = 0;
    for (const auto& asset : request.assets)
    {
        const auto bytes = static_cast<Core::u64>(asset.payload.size());
        if (bytes > (std::numeric_limits<Core::u64>::max)() - total)
        {
            return (std::numeric_limits<Core::u64>::max)();
        }
        total += bytes;
    }
    return total;
}

[[nodiscard]] Core::Status commitState(const CatalogSnapshot& catalog,
                                       std::string_view statePath,
                                       const SourceImportCandidate& candidate)
{
    auto revision = pinnedRevision(catalog);
    if (!revision) return Core::failure(std::move(revision.error()));
    return commitSourceImportCandidate(statePath, candidate, *revision);
}

[[nodiscard]] SourceImportPipelineResult
makeResultBase(const SourceImportPipelineRequest& request,
               SourceImportPipelineMode mode,
               SourceImportProbeState probeState,
               SourceImportProbeReason probeReason,
               std::string_view catalogRoot,
               std::string_view statePath)
{
    return SourceImportPipelineResult{
        .mode = mode,
        .probeState = probeState,
        .probeReason = probeReason,
        .unitsTotal = static_cast<Core::u32>(request.units.size()),
        .catalogRootUtf8 = std::string(catalogRoot),
        .stateUtf8Path = std::string(statePath),
    };
}

[[nodiscard]] Core::Result<std::vector<SourceImportPipelineUnitOutput>>
collectUnitOutputsFromCandidate(const SourceImportPipelineRequest& request,
                                const SourceImportCandidate& candidate,
                                std::span<const SourceImportUnitProbeDesc> descriptions = {})
{
    if (!descriptions.empty() && descriptions.size() != request.units.size())
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                             "source import output mapping descriptions are inconsistent");
    }
    std::map<AssetFormat::SourceImportUnitId, const SourceImportCapturedUnit*> candidateUnits;
    for (const auto& unit : candidate.units)
    {
        candidateUnits.emplace(unit.unitId, &unit);
    }
    std::vector<SourceImportPipelineUnitOutput> outputs;
    outputs.reserve(request.units.size());
    for (Core::usize index = 0; index < request.units.size(); ++index)
    {
        const auto& requestedUnit = request.units[index];
        // Probes follow request order. Composition groups retained units before
        // recooked units, so still match the candidate by identity, not position.
        AssetFormat::SourceImportUnitId expectedId{};
        if (!descriptions.empty())
        {
            expectedId = descriptions[index].expected.unitId;
        }
        else
        {
            // No usable baseline: there was no probe before cooking.
            auto description = makeProbeDesc(requestedUnit, request.sourceRootUtf8,
                                             request.targetPlatform);
            if (!description)
            {
                return Core::failure(std::move(description.error()));
            }
            expectedId = description->expected.unitId;
        }
        const auto candidateUnit = candidateUnits.find(expectedId);
        if (candidateUnit == candidateUnits.end())
        {
            return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                 "source import output mapping is missing an intended unit");
        }

        SourceImportPipelineUnitOutput mapping{
            .unitId = candidateUnit->second->unitId,
            .sourceUtf8Path = std::string(requestedUnit.sourceUtf8Path),
        };
        mapping.outputs.reserve(candidateUnit->second->outputs.size());
        for (const auto& output : candidateUnit->second->outputs)
        {
            mapping.outputs.push_back(SourceImportPipelineOutput{
                .assetId = output.assetId,
                .assetKind = output.assetKind,
            });
        }
        outputs.push_back(std::move(mapping));
    }
    return outputs;
}

[[nodiscard]] Core::Result<std::vector<SourceImportPipelineUnitOutput>>
collectUnitOutputsFromBaseline(const SourceImportPipelineRequest& request,
                               std::span<const SourceImportUnitProbeDesc> descriptions,
                               const AssetFormat::SourceImportMetadataView& baseline)
{
    if (descriptions.size() != request.units.size())
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                             "source import output mapping descriptions are inconsistent");
    }
    std::vector<SourceImportPipelineUnitOutput> outputs;
    outputs.reserve(request.units.size());
    for (Core::usize requestIndex = 0; requestIndex < request.units.size(); ++requestIndex)
    {
        const auto& expected = descriptions[requestIndex].expected;
        const auto unitIndex = baseline.findUnit(expected.unitId);
        if (!unitIndex)
        {
            return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                 "source import output mapping baseline unit is missing");
        }
        const auto unit = baseline.unit(*unitIndex);
        if (!unit)
        {
            return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                 "source import output mapping baseline unit is invalid");
        }

        SourceImportPipelineUnitOutput mapping{
            .unitId = unit->unitId,
            .sourceUtf8Path = std::string(request.units[requestIndex].sourceUtf8Path),
        };
        mapping.outputs.reserve(unit->outputCount);
        for (Core::u32 outputIndex = 0; outputIndex < unit->outputCount; ++outputIndex)
        {
            const auto output = baseline.outputForUnit(*unitIndex, outputIndex);
            if (!output)
            {
                return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                     "source import output mapping baseline output is missing");
            }
            mapping.outputs.push_back(SourceImportPipelineOutput{
                .assetId = output->assetId,
                .assetKind = output->assetKind,
            });
        }
        outputs.push_back(std::move(mapping));
    }
    return outputs;
}

[[nodiscard]] Core::Result<SourceImportPipelineResult>
executeSourceImportPipelineImpl(const SourceImportPipelineRequest& request,
                                const Core::CancellationToken cancellation)
{
    if (const auto status = validateRequest(request); !status)
    {
        return Core::failure(std::move(status.error()));
    }
    if (pipelineMemory(request) == nullptr ||
        request.stageConfig.validation.validation.file.memoryResource == nullptr)
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                             "source import pipeline requires validation memory resources");
    }
    if (const auto status = checkStopped(cancellation); !status)
    {
        return Core::failure(std::move(status.error()));
    }

    auto loaded = loadBaseline(request);
    if (!loaded)
    {
        return Core::failure(std::move(loaded.error()).withContext("executeSourceImportPipeline",
                                                                   "loadBaseline"));
    }

    // Always check the previous package's identity, dependencies and content hashes.
    // For a recook, only the resulting stage must satisfy the current typed schemas.
    const auto validateBaseline = [&](bool clean) -> Core::Status {
        if (auto stopped = checkStopped(cancellation); !stopped) return stopped;
        auto validation = request.stageConfig.validation.validation;
        validation.verifyContent = true;
        validation.verifyTypedPayload = clean && validation.verifyTypedPayload;
        if (auto status = Detail::CatalogPackageValidator::validate(
                loaded->catalog, validation, Detail::importValidationCheckpoint(cancellation));
            !status)
        {
            return Core::failure(std::move(status.error()).withContext(
                "executeSourceImportPipeline", "validateBaseline"));
        }
        return checkStopped(cancellation);
    };

    if (loaded->baseline &&
        loaded->baseline->metadata.header().targetPlatform != request.targetPlatform)
    {
        loaded->baseline.reset();
        loaded->probeState = SourceImportProbeState::Dirty;
        loaded->probeReason = SourceImportProbeReason::SettingsChanged;
    }
    if (loaded->baseline && !request.units.empty())
    {
        for (Core::u32 i = 0; i < loaded->catalog.entryCount(); ++i)
        {
            if (auto stopped = checkStopped(cancellation); !stopped)
                return Core::failure(std::move(stopped.error()));
            const auto entry = loaded->catalog.entry(i);
            if (entry && entry->assetKind == AssetFormat::AssetKind::Shader &&
                entry->assetTypeVersion != AssetFormat::ShaderWire::SchemaVersion)
            {
                // Keep the mounted package for integrity checks and stage isolation.
                // Its old Shader objects cannot be retained by an incremental cook.
                loaded->baseline.reset();
                loaded->probeState = SourceImportProbeState::Dirty;
                loaded->probeReason = SourceImportProbeReason::ImporterVersionChanged;
                break;
            }
        }
    }
    if (request.units.empty() && !loaded->baseline)
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                             "empty source import intended set requires a valid baseline");
    }

    if (loaded->baseline)
    {
        auto& baseline = *loaded->baseline;
        std::vector<SourceImportUnitProbeDesc> descriptions;
        descriptions.reserve(request.units.size());
        for (const auto& unit : request.units)
        {
            if (auto stopped = checkStopped(cancellation); !stopped)
                return Core::failure(std::move(stopped.error()));
            auto description = makeProbeDesc(unit, request.sourceRootUtf8,
                                             baseline.metadata.header().targetPlatform);
            if (!description)
            {
                return Core::failure(std::move(description.error()));
            }
            descriptions.push_back(std::move(*description));
        }
        // The factories just normalized these paths and derived their contracts.
        auto batch = Detail::probePreparedSourceImportUnits(
            baseline.metadata, baseline.revision, descriptions, cancellation);
        if (!batch)
        {
            return Core::failure(std::move(batch.error()));
        }
        const bool clean = batch->removedUnitCount == 0U && batch->dirtyUnitCount == 0U;
        if (auto status = validateBaseline(clean); !status)
        {
            return Core::failure(std::move(status.error()));
        }
        if (clean)
        {
            auto result = makeResultBase(request, SourceImportPipelineMode::CleanReuse,
                                         SourceImportProbeState::Clean,
                                         SourceImportProbeReason::None,
                                         request.baselineCatalogRootUtf8,
                                         request.baselineStateUtf8Path);
            auto unitOutputs = collectUnitOutputsFromBaseline(request, descriptions,
                                                              baseline.metadata);
            if (!unitOutputs)
            {
                return Core::failure(std::move(unitOutputs.error()));
            }
            if (auto stopped = checkStopped(cancellation); !stopped) return Core::failure(std::move(stopped.error()));
            result.unitOutputs = std::move(*unitOutputs);
            result.objectsReused = loaded->catalog.entryCount();
            result.catalogEntries = loaded->catalog.entryCount();
            result.catalogDependencies = loaded->catalog.dependencyCount();
            result.importStateCommitted = false;
            result.catalog = std::move(loaded->catalog);
            return result;
        }
        if (request.stageCatalogRootUtf8.empty())
        {
            return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                 "dirty source import requires a fresh stage Catalog and state");
        }

        SourceImportProbeReason probeReason = SourceImportProbeReason::UnitSetChanged;
        if (batch->removedUnitCount == 0U)
        {
            const auto dirty = std::find_if(batch->units.begin(), batch->units.end(),
                                            [](const SourceImportProbeResult& unit) {
                                                return unit.state != SourceImportProbeState::Clean;
                                            });
            if (dirty != batch->units.end())
            {
                probeReason = dirty->reason;
            }
        }
        CatalogCookRequest dirtyRequest{.targetPlatform = request.targetPlatform};
        dirtyRequest.assets.reserve(batch->dirtyUnitCount);
        std::vector<SourceImportCandidate> recookedCandidates;
        std::vector<AssetFormat::SourceImportUnitId> retainedUnitIds;
        recookedCandidates.reserve(batch->dirtyUnitCount);
        retainedUnitIds.reserve(batch->cleanUnitCount);
        for (Core::usize index = 0; index < request.units.size(); ++index)
        {
            if (batch->units[index].state == SourceImportProbeState::Clean)
            {
                retainedUnitIds.push_back(descriptions[index].expected.unitId);
                continue;
            }
            if (const auto status = checkStopped(cancellation); !status)
            {
                return Core::failure(std::move(status.error()));
            }
            auto cooked = cookUnit(request.units[index], request, cancellation);
            if (!cooked)
            {
                return Core::failure(std::move(cooked.error()));
            }
            if (const auto status = appendCookRequest(dirtyRequest, std::move(cooked->request)); !status)
            {
                return Core::failure(std::move(status.error()));
            }
            recookedCandidates.push_back(std::move(cooked->sourceImports));
        }
        auto composed = composeSourceImportCandidate(SourceImportCandidateComposeDesc{
            .baseline = &baseline.metadata,
            .retainedUnitIds = retainedUnitIds,
            .recookedCandidates = recookedCandidates,
        });
        if (!composed)
        {
            return Core::failure(std::move(composed.error()));
        }
        auto unitOutputs = collectUnitOutputsFromCandidate(request, composed->candidate, descriptions);
        if (!unitOutputs)
        {
            return Core::failure(std::move(unitOutputs.error()));
        }
        if (const auto status = checkStopped(cancellation); !status)
        {
            return Core::failure(std::move(status.error()));
        }
        auto result = makeResultBase(
            request,
            batch->cleanUnitCount == 0U && batch->removedUnitCount == 0U
                ? SourceImportPipelineMode::FullRecook
                : SourceImportPipelineMode::IncrementalRecook,
            SourceImportProbeState::Dirty, probeReason, request.stageCatalogRootUtf8,
            request.stageStateUtf8Path);
        result.unitsRecooked = batch->dirtyUnitCount;
        result.unitsRemoved = batch->removedUnitCount;
        result.objectsReused = static_cast<Core::u32>(composed->retainedAssetIds.size());
        result.objectsCooked = static_cast<Core::u32>(dirtyRequest.assets.size());
        result.cookedPayloadBytes = cookedPayloadBytes(dirtyRequest);
        result.stageCreated = true;
        auto staged = Detail::cookAndStageIncrementalCatalogPackage(
            request.stageCatalogRootUtf8, request.baselineCatalogRootUtf8, loaded->catalog,
            composed->retainedAssetIds, Detail::StageCookInput{std::move(dirtyRequest)}, request.stageConfig, cancellation);
        if (!staged)
        {
            return Core::failure(std::move(staged.error()));
        }
        if (const auto status = checkStopped(cancellation); !status)
        {
            return Core::failure(std::move(status.error()));
        }
        if (const auto status = commitState(*staged,
                                            request.stageStateUtf8Path, composed->candidate); !status)
        {
            return Core::failure(std::move(status.error()));
        }
        result.catalogEntries = staged->entryCount();
        result.catalogDependencies = staged->dependencyCount();
        result.importStateCommitted = true;
        result.unitOutputs = std::move(*unitOutputs);
        result.catalog = std::move(*staged);
        return result;
    }

    if (loaded->catalog && request.stageCatalogRootUtf8.empty())
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                             "full source recook of an existing Catalog requires a fresh stage");
    }
    if (loaded->catalog)
    {
        if (auto status = validateBaseline(false); !status)
        {
            return Core::failure(std::move(status.error()));
        }
        loaded->catalog = {};
    }
    const std::string_view targetRoot = request.stageCatalogRootUtf8.empty()
                                            ? request.baselineCatalogRootUtf8
                                            : request.stageCatalogRootUtf8;
    const std::string_view targetState = request.stageStateUtf8Path.empty()
                                             ? request.baselineStateUtf8Path
                                             : request.stageStateUtf8Path;
    CatalogCookRequest cookRequest{.targetPlatform = request.targetPlatform};
    cookRequest.assets.reserve(request.units.size());
    std::vector<SourceImportCandidate> candidates;
    candidates.reserve(request.units.size());
    for (const auto& unit : request.units)
    {
        if (const auto status = checkStopped(cancellation); !status)
        {
            return Core::failure(std::move(status.error()));
        }
        auto cooked = cookUnit(unit, request, cancellation);
        if (!cooked)
        {
            return Core::failure(std::move(cooked.error()));
        }
        if (const auto status = appendCookRequest(cookRequest, std::move(cooked->request)); !status)
        {
            return Core::failure(std::move(status.error()));
        }
        candidates.push_back(std::move(cooked->sourceImports));
    }
    auto composed = composeSourceImportCandidate(
        SourceImportCandidateComposeDesc{.recookedCandidates = candidates});
    if (!composed)
    {
        return Core::failure(std::move(composed.error()));
    }
    auto unitOutputs = collectUnitOutputsFromCandidate(request, composed->candidate);
    if (!unitOutputs)
    {
        return Core::failure(std::move(unitOutputs.error()));
    }
    if (const auto status = checkStopped(cancellation); !status)
    {
        return Core::failure(std::move(status.error()));
    }
    auto result = makeResultBase(request, SourceImportPipelineMode::FullRecook,
                                 loaded->probeState, loaded->probeReason, targetRoot, targetState);
    result.unitsRecooked = static_cast<Core::u32>(request.units.size());
    result.cookedPayloadBytes = cookedPayloadBytes(cookRequest);
    result.stageCreated = true;
    auto staged = Detail::cookAndStageCatalogPackage(targetRoot, Detail::StageCookInput{std::move(cookRequest)},
                                                      request.stageConfig, cancellation);
    if (!staged)
    {
        return Core::failure(std::move(staged.error()));
    }
    if (const auto status = checkStopped(cancellation); !status)
    {
        return Core::failure(std::move(status.error()));
    }
    if (const auto status = commitState(*staged, targetState, composed->candidate); !status)
    {
        return Core::failure(std::move(status.error()));
    }
    result.objectsCooked = staged->entryCount();
    result.catalogEntries = staged->entryCount();
    result.catalogDependencies = staged->dependencyCount();
    result.importStateCommitted = true;
    result.unitOutputs = std::move(*unitOutputs);
    result.catalog = std::move(*staged);
    return result;
}

} // namespace

Core::Result<SourceImportPipelineResult>
executeSourceImportPipeline(const SourceImportPipelineRequest& request,
                            const Core::CancellationToken cancellation) noexcept
{
    try
    {
        return executeSourceImportPipelineImpl(request, cancellation);
    } catch (const std::bad_alloc&)
    {
        return Core::failure(AssetErrorCode::AllocationFailed,
                             "source import pipeline allocation failed");
    } catch (const std::filesystem::filesystem_error& exception)
    {
        return Core::failure(Core::Error{Core::CoreErrorCode::Io,
                                         "source import pipeline filesystem operation failed"}
                                 .setNativeCode(exception.code().value()));
    } catch (const std::exception&)
    {
        return Core::failure(Core::CoreErrorCode::Internal,
                             "source import pipeline failed unexpectedly");
    }
}

} // namespace Tina::Asset
