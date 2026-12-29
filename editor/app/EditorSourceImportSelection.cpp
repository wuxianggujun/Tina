#include "EditorSourceImportSelection.hpp"
#include <tina/core/base/Types.hpp>

#include "core/io/PathUtil.hpp"

#include <tina/audio/AudioDecode.hpp>
#include <tina/core/text/Utf8.hpp>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <map>
#include <new>
#include <utility>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#endif

namespace Tina::EditorApp::Detail {
namespace {

using Core::Detail::pathFromUtf8Bytes;
using Core::Detail::pathIsSameOrDescendant;
using Core::Detail::pathsReferToSameLocation;
using Core::Detail::pathToUtf8;

// Preserve input ordering and stable media overrides in the vector. Only the
// lookup index is sorted, and it never borrows from reallocating strings.
using UnitIndex = std::map<std::filesystem::path, Core::usize, EditorSourcePathLess>;

[[nodiscard]] Core::Result<std::filesystem::path> resolveSourceRoot(std::string_view text)
{
    if (text.empty() || !Core::isStrictUtf8WithoutNul(text)) {
        return Core::failure(Core::CoreErrorCode::InvalidArgument, "Invalid project Source root");
    }
    const auto source = pathFromUtf8Bytes(text);
    if (!source.is_absolute()) return Core::failure(Core::CoreErrorCode::InvalidArgument,
                                                    "Project Source root must be absolute");
    std::error_code error;
    auto physical = std::filesystem::canonical(source, error);
    if (error) return Core::failure(Core::Error{Core::CoreErrorCode::Io, "Cannot resolve project Source root"}
                                    .setNativeCode(error.value()));
    return physical;
}

[[nodiscard]] Core::Result<EditorSourceImportUnit>
validateUnit(const std::filesystem::path& physicalSourceRoot, const EditorSourceImportUnit& unit)
{
    if (unit.sourcePathUtf8.empty() ||
        unit.sourcePathUtf8.size() > AssetFormat::SourceImportWire::MaxPathBytes ||
        !Core::isStrictUtf8WithoutNul(unit.sourcePathUtf8)) {
        return Core::failure(Core::CoreErrorCode::InvalidArgument,
                             "Editor source import path must be bounded strict UTF-8 without NUL");
    }
    if (unit.kind != EditorSourceImportUnitKind::CatalogRecipe &&
        unit.kind != EditorSourceImportUnitKind::Gltf &&
        unit.kind != EditorSourceImportUnitKind::Texture &&
        unit.kind != EditorSourceImportUnitKind::Audio) {
        return Core::failure(Core::CoreErrorCode::InvalidArgument,
                             "Editor source import unit kind is invalid");
    }
    if (unit.mediaAssetId &&
        unit.kind != EditorSourceImportUnitKind::Texture &&
        unit.kind != EditorSourceImportUnitKind::Audio) {
        return Core::failure(
            Core::CoreErrorCode::InvalidArgument,
            "Editor source import media AssetId requires a Texture or Audio unit");
    }

    try {
        const auto candidate = pathFromUtf8Bytes(unit.sourcePathUtf8);
        if (!candidate.is_absolute()) {
            return Core::failure(Core::CoreErrorCode::InvalidArgument,
                                 "Editor source import path must be absolute");
        }

        std::error_code statusError;
        const auto candidateStatus = std::filesystem::symlink_status(candidate, statusError);
        if (statusError || !std::filesystem::is_regular_file(candidateStatus)) {
            Core::Error error{
                statusError ? Core::CoreErrorCode::Io
                            : Core::CoreErrorCode::InvalidArgument,
                "Editor source import path must name an existing physical file"};
            if (statusError) {
                error.setNativeCode(statusError.value());
            }
            error.addContext("sourcePath", unit.sourcePathUtf8);
            return Core::failure(std::move(error));
        }
#if defined(_WIN32)
        const DWORD attributes = ::GetFileAttributesW(candidate.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES) {
            Core::Error error{Core::CoreErrorCode::Io,
                              "Editor could not inspect source import file attributes"};
            error.setNativeCode(static_cast<Core::i64>(::GetLastError()));
            error.addContext("sourcePath", unit.sourcePathUtf8);
            return Core::failure(std::move(error));
        }
        if ((attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0U) {
            return Core::failure(Core::CoreErrorCode::PermissionDenied,
                                 "Editor source import files must not be reparse points");
        }
#endif

        std::error_code canonicalError;
        const auto physicalCandidate =
            std::filesystem::weakly_canonical(candidate, canonicalError);
        if (canonicalError) {
            Core::Error error{Core::CoreErrorCode::Io,
                              "Editor could not resolve the source import file"};
            error.setNativeCode(canonicalError.value());
            return Core::failure(std::move(error));
        }
        if (pathsReferToSameLocation(physicalCandidate, physicalSourceRoot) ||
            !pathIsSameOrDescendant(physicalCandidate, physicalSourceRoot)) {
            return Core::failure(
                Core::CoreErrorCode::PermissionDenied,
                "Editor source import file must be below the project's Source directory");
        }

        auto selectedKind = editorSourceImportUnitKindForPath(
            pathToUtf8(physicalCandidate));
        if (!selectedKind) {
            return Core::failure(std::move(selectedKind.error()));
        }
        if (*selectedKind != unit.kind) {
            return Core::failure(
                Core::CoreErrorCode::InvalidArgument,
                "Editor source import kind does not match the selected file extension");
        }

        auto validated = unit;
        validated.sourcePathUtf8 = pathToUtf8(physicalCandidate.lexically_normal());
        return validated;
    } catch (const std::bad_alloc&) {
        return Core::failure(Core::CoreErrorCode::OutOfMemory,
                             "Editor source import path validation allocation failed");
    } catch (const std::filesystem::filesystem_error& exception) {
        Core::Error error{Core::CoreErrorCode::Io,
                          "Editor source import path validation failed"};
        error.setNativeCode(exception.code().value());
        return Core::failure(std::move(error));
    }
}

[[nodiscard]] Core::Result<EditorSourceImportUnit>
unitFromSelectedPath(std::string_view selectedPathUtf8,
                     AssetFormat::AudioClipStorage audioStorage)
{
    auto kind = editorSourceImportUnitKindForPath(selectedPathUtf8);
    if (!kind) {
        return Core::failure(std::move(kind.error()));
    }
    try {
        return EditorSourceImportUnit{
            .kind = *kind,
            .sourcePathUtf8 = std::string{selectedPathUtf8},
            .audioStorage = *kind == EditorSourceImportUnitKind::Audio
                                ? audioStorage
                                : AssetFormat::AudioClipStorage::MemoryPcm,
            .texture = {.compression = *kind == EditorSourceImportUnitKind::Texture
                ? Asset::TextureImportCompression::Automatic : Asset::TextureImportCompression::Rgba8},
        };
    } catch (const std::bad_alloc&) {
        return Core::failure(Core::CoreErrorCode::OutOfMemory,
                             "Editor source import selection allocation failed");
    } catch (const std::filesystem::filesystem_error& exception) {
        Core::Error error{Core::CoreErrorCode::Io,
                          "Editor source import selection path could not be inspected"};
        error.setNativeCode(exception.code().value());
        return Core::failure(std::move(error));
    }
}

Core::Result<std::vector<EditorSourceImportUnit>> indexIntendedUnits(
    const std::filesystem::path& sourceRoot, std::span<const EditorSourceImportUnit> units,
    UnitIndex& index)
{
    std::vector<EditorSourceImportUnit> validatedUnits;
    validatedUnits.reserve(units.size());
    for (const auto& unit : units) {
        auto validated = validateUnit(sourceRoot, unit);
        if (!validated) return Core::failure(std::move(validated.error()));
        if (!index.emplace(pathFromUtf8Bytes(validated->sourcePathUtf8), validatedUnits.size()).second) {
            return Core::failure(Core::CoreErrorCode::InvalidArgument,
                "Editor source import intended set contains the same physical file twice");
        }
        validatedUnits.push_back(std::move(*validated));
    }
    return validatedUnits;
}

} // namespace

std::optional<EditorSourceImportUnitKind>
classifyEditorSourceImportPath(const std::filesystem::path& path)
{
    const auto extensionPath = path.extension();
    const auto& extension = extensionPath.native();
    const auto matches = [&](std::string_view supported) {
        return std::ranges::equal(extension, supported, [](auto input, char expected) {
            const auto lower = input >= 'A' && input <= 'Z' ? input + ('a' - 'A') : input;
            return lower == expected;
        });
    };
    if (matches(".recipe")) return EditorSourceImportUnitKind::CatalogRecipe;
    if (matches(".gltf") || matches(".glb")) return EditorSourceImportUnitKind::Gltf;
    if (matches(".png") || matches(".jpg") || matches(".jpeg")) return EditorSourceImportUnitKind::Texture;
    if (std::ranges::any_of(Audio::AudioSourceExtensions, matches)) return EditorSourceImportUnitKind::Audio;
    return std::nullopt;
}

Core::Result<EditorSourceImportUnitKind>
editorSourceImportUnitKindForPath(std::string_view sourcePathUtf8)
{
    try {
        if (auto kind = classifyEditorSourceImportPath(pathFromUtf8Bytes(sourcePathUtf8))) {
            return *kind;
        }
        Core::Error error{
            Core::CoreErrorCode::InvalidArgument,
            "Editor source import supports only .recipe, .gltf, .glb, .png, "
            ".jpg, .jpeg, .wav, .flac, .mp3, .ogg, .oga, and .opus files"};
        error.addContext("sourcePath", sourcePathUtf8);
        return Core::failure(std::move(error));
    } catch (const std::bad_alloc&) {
        return Core::failure(Core::CoreErrorCode::OutOfMemory,
                             "Editor source import extension inspection allocation failed");
    } catch (const std::filesystem::filesystem_error& exception) {
        Core::Error error{Core::CoreErrorCode::Io,
                          "Editor source import extension could not be inspected"};
        error.setNativeCode(exception.code().value());
        return Core::failure(std::move(error));
    }
}

Core::Result<std::vector<EditorSourceImportUnit>>
validateEditorSourceImportIntendedSet(
    std::string_view sourceRootUtf8,
    std::span<const EditorSourceImportUnit> intendedUnits,
    Core::u32 maxUnits)
{
    if (maxUnits == 0U || maxUnits > EditorSourceImportUnitCapacity) {
        return Core::failure(Core::CoreErrorCode::InvalidArgument,
                             "Editor source import unit capacity is invalid");
    }
    if (intendedUnits.size() > maxUnits) {
        return Core::failure(Core::CoreErrorCode::CapacityExceeded,
                             "Editor source import intended unit capacity exceeded");
    }

    try {
        if (intendedUnits.empty()) return std::vector<EditorSourceImportUnit>{};
        auto root = resolveSourceRoot(sourceRootUtf8);
        if (!root) return Core::failure(std::move(root.error()));
        UnitIndex paths;
        return indexIntendedUnits(*root, intendedUnits, paths);
    } catch (const std::bad_alloc&) {
        return Core::failure(Core::CoreErrorCode::OutOfMemory,
                             "Editor could not validate the source import intended set");
    }
}

Core::Result<EditorSourceImportSelectionResult>
mergeEditorSourceImportSelection(
    std::string_view sourceRootUtf8,
    std::span<const EditorSourceImportUnit> currentIntendedUnits,
    std::span<const std::string> selectedPathsUtf8,
    Core::u32 maxUnits,
    std::span<const AssetFormat::AudioClipStorage> selectedAudioStorage)
{
    if (maxUnits == 0U || maxUnits > EditorSourceImportUnitCapacity) {
        return Core::failure(Core::CoreErrorCode::InvalidArgument,
                             "Editor source import unit capacity is invalid");
    }
    if (selectedPathsUtf8.empty()) {
        return Core::failure(Core::CoreErrorCode::InvalidArgument,
                             "Editor source import selection must not be empty");
    }
    if (!selectedAudioStorage.empty() && selectedAudioStorage.size() != selectedPathsUtf8.size()) {
        return Core::failure(Core::CoreErrorCode::InvalidArgument,
                             "Audio storage choices must match the selected file count");
    }
    if (selectedPathsUtf8.size() > maxUnits || currentIntendedUnits.size() > maxUnits) {
        return Core::failure(Core::CoreErrorCode::CapacityExceeded,
                             "Editor source import selection capacity exceeded");
    }

    try {
        auto root = resolveSourceRoot(sourceRootUtf8);
        if (!root) return Core::failure(std::move(root.error()));
        UnitIndex paths;
        auto intendedUnits = indexIntendedUnits(*root, currentIntendedUnits, paths);
        if (!intendedUnits) return Core::failure(std::move(intendedUnits.error()));
        intendedUnits->reserve((std::min)(static_cast<Core::usize>(maxUnits),
                                          intendedUnits->size() + selectedPathsUtf8.size()));
        Core::u32 addedUnitCount = 0;
        for (Tina::Core::usize index = 0; index < selectedPathsUtf8.size(); ++index) {
            const auto storage = selectedAudioStorage.empty()
                                     ? AssetFormat::AudioClipStorage::MemoryPcm
                                     : selectedAudioStorage[index];
            auto candidate = unitFromSelectedPath(selectedPathsUtf8[index], storage);
            if (!candidate) {
                return Core::failure(std::move(candidate.error()));
            }
            if (storage != AssetFormat::AudioClipStorage::MemoryPcm &&
                (storage != AssetFormat::AudioClipStorage::EncodedStream ||
                 candidate->kind != EditorSourceImportUnitKind::Audio)) {
                return Core::failure(Core::CoreErrorCode::InvalidArgument,
                                     "Stream audio import requires an audio file");
            }
            auto validated = validateUnit(*root, *candidate);
            if (!validated) {
                return Core::failure(std::move(validated.error()));
            }
            const auto [entry, inserted] = paths.try_emplace(
                pathFromUtf8Bytes(validated->sourcePathUtf8), intendedUnits->size());
            if (!inserted) {
                auto& existing = (*intendedUnits)[entry->second];
                if (!selectedAudioStorage.empty() && existing.kind == EditorSourceImportUnitKind::Audio &&
                    existing.audioStorage != validated->audioStorage) {
                    existing.audioStorage = validated->audioStorage;
                    ++addedUnitCount;
                }
                continue;
            }
            if (intendedUnits->size() >= maxUnits) {
                return Core::failure(Core::CoreErrorCode::CapacityExceeded,
                                     "Editor source import intended unit capacity exceeded");
            }
            intendedUnits->push_back(std::move(*validated));
            ++addedUnitCount;
        }
        return EditorSourceImportSelectionResult{
            .intendedUnits = std::move(*intendedUnits),
            .selectedPathCount = static_cast<Core::u32>(selectedPathsUtf8.size()),
            .addedUnitCount = addedUnitCount,
        };
    } catch (const std::bad_alloc&) {
        return Core::failure(Core::CoreErrorCode::OutOfMemory,
                             "Editor could not retain the source import selection");
    }
}

Core::Result<std::vector<EditorSourceImportUnit>>
removeEditorSourceImportUnit(
    std::span<const EditorSourceImportUnit> currentIntendedUnits,
    Core::usize logicalIndex)
{
    if (logicalIndex >= currentIntendedUnits.size()) {
        return Core::failure(Core::CoreErrorCode::InvalidArgument,
                             "Editor source import removal index is out of range");
    }

    try {
        std::vector<EditorSourceImportUnit> intendedUnits;
        intendedUnits.reserve(currentIntendedUnits.size() - 1U);
        intendedUnits.insert(intendedUnits.end(), currentIntendedUnits.begin(),
                             currentIntendedUnits.begin() +
                                 static_cast<Tina::Core::isize>(logicalIndex));
        intendedUnits.insert(intendedUnits.end(),
                             currentIntendedUnits.begin() +
                                 static_cast<Tina::Core::isize>(logicalIndex + 1U),
                             currentIntendedUnits.end());
        return intendedUnits;
    } catch (const std::bad_alloc&) {
        return Core::failure(Core::CoreErrorCode::OutOfMemory,
                             "Editor could not remove the source import unit");
    }
}

} // namespace Tina::EditorApp::Detail
