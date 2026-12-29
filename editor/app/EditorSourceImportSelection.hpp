#pragma once

#include "EditorSourceImportLimits.hpp"
#include "EditorSourceImportService.hpp"
#include <tina/asset_format/AudioClipPayload.hpp>

#include <tina/core/error/Result.hpp>

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Tina::EditorApp::Detail {

struct EditorSourceImportSelectionResult final {
    std::vector<EditorSourceImportUnit> intendedUnits{};
    Core::u32 selectedPathCount = 0;
    Core::u32 addedUnitCount = 0;
};

[[nodiscard]] Core::Result<EditorSourceImportUnitKind>
editorSourceImportUnitKindForPath(std::string_view sourcePathUtf8);

// Discovery already has a native path. Unsupported extensions aren't errors here.
[[nodiscard]] std::optional<EditorSourceImportUnitKind>
classifyEditorSourceImportPath(const std::filesystem::path& path);

[[nodiscard]] Core::Result<std::vector<EditorSourceImportUnit>>
validateEditorSourceImportIntendedSet(
    std::string_view sourceRootUtf8,
    std::span<const EditorSourceImportUnit> intendedUnits,
    Core::u32 maxUnits = EditorSourceImportUnitCapacity);

// Builds a normalized candidate without mutating the current intended set. Existing or repeated
// selections trigger a reimport but are retained only once in the returned complete set.
[[nodiscard]] Core::Result<EditorSourceImportSelectionResult>
mergeEditorSourceImportSelection(
    std::string_view sourceRootUtf8,
    std::span<const EditorSourceImportUnit> currentIntendedUnits,
    std::span<const std::string> selectedPathsUtf8,
    Core::u32 maxUnits = EditorSourceImportUnitCapacity,
    std::span<const AssetFormat::AudioClipStorage> selectedAudioStorage = {});

// Builds a new intended set without the selected logical unit. No source path is opened or
// revalidated, so an intended unit whose physical file disappeared remains removable.
[[nodiscard]] Core::Result<std::vector<EditorSourceImportUnit>>
removeEditorSourceImportUnit(
    std::span<const EditorSourceImportUnit> currentIntendedUnits,
    Core::usize logicalIndex);

} // namespace Tina::EditorApp::Detail
