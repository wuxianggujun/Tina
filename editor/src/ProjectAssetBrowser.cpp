#include <tina/editor/ProjectAssetBrowser.hpp>

#include <tina/core/text/Utf8.hpp>
#include <tina/editor/EditorErrors.hpp>

#include <algorithm>
#include <format>
#include <new>
#include <unordered_map>
#include <utility>

namespace Tina::Editor {
namespace {

constexpr Core::usize MaxProjectAssetFolderPathBytes = 4096U;

[[nodiscard]] Core::Result<std::string>
normalizeFolderPath(std::string_view folderPathUtf8)
{
    if (folderPathUtf8.empty()) {
        return std::string{};
    }
    if (folderPathUtf8.size() > MaxProjectAssetFolderPathBytes ||
        !Core::isStrictUtf8WithoutNul(folderPathUtf8) ||
        folderPathUtf8.front() == '/' || folderPathUtf8.front() == '\\' ||
        folderPathUtf8.back() == '/' || folderPathUtf8.back() == '\\') {
        return Core::failure(EditorErrorCode::InvalidConfiguration,
                             "Project asset folder path is invalid");
    }
    try {
        std::string normalized;
        normalized.reserve(folderPathUtf8.size());
        Core::usize begin = 0U;
        while (begin < folderPathUtf8.size()) {
            const Core::usize separator = folderPathUtf8.find_first_of("/\\", begin);
            const Core::usize end = separator == std::string_view::npos
                ? folderPathUtf8.size() : separator;
            const std::string_view component = folderPathUtf8.substr(begin, end - begin);
            if (component.empty() || component == "." || component == ".." ||
                component.find(':') != std::string_view::npos ||
                component.find_first_of("\t\r\n") != std::string_view::npos) {
                return Core::failure(EditorErrorCode::InvalidConfiguration,
                                     "Project asset folder path has an invalid component");
            }
            if (!normalized.empty()) {
                normalized.push_back('/');
            }
            normalized.append(component);
            if (separator == std::string_view::npos) {
                break;
            }
            begin = separator + 1U;
        }
        return normalized;
    } catch (const std::bad_alloc&) {
        return Core::failure(Core::CoreErrorCode::OutOfMemory,
                             "Project asset folder normalization allocation failed");
    }
}


[[nodiscard]] bool validTypeFilter(ProjectAssetTypeFilter filter) noexcept
{
    switch (filter)
    {
    case ProjectAssetTypeFilter::All:
    case ProjectAssetTypeFilter::Images:
    case ProjectAssetTypeFilter::Models:
    case ProjectAssetTypeFilter::Scenes:
    case ProjectAssetTypeFilter::Audio:
    case ProjectAssetTypeFilter::Animation:
    case ProjectAssetTypeFilter::Other:
        return true;
    default:
        return false;
    }
}

[[nodiscard]] bool validDependencyFlags(AssetFormat::DependencyFlags flags) noexcept
{
    constexpr auto Required = static_cast<Core::u16>(AssetFormat::DependencyFlags::Required);
    constexpr auto Deferred = static_cast<Core::u16>(AssetFormat::DependencyFlags::Deferred);
    const auto value = static_cast<Core::u16>(flags);
    return (value & Required) != 0U && (value & ~(Required | Deferred)) == 0U;
}

[[nodiscard]] char asciiFold(char value) noexcept
{
    return value >= 'A' && value <= 'Z' ? static_cast<char>(value - 'A' + 'a') : value;
}

[[nodiscard]] bool containsAsciiInsensitive(std::string_view text,
                                            std::string_view query) noexcept
{
    if (query.empty())
    {
        return true;
    }
    if (query.size() > text.size())
    {
        return false;
    }
    for (Core::usize start = 0; start + query.size() <= text.size(); ++start)
    {
        bool match = true;
        for (Core::usize offset = 0; offset < query.size(); ++offset)
        {
            if (asciiFold(text[start + offset]) != asciiFold(query[offset]))
            {
                match = false;
                break;
            }
        }
        if (match)
        {
            return true;
        }
    }
    return false;
}

// Build once per catalog or rename. The grid borrows these strings during
// layout, so scrolling and filtering must not reformat or renumber them.
[[nodiscard]] std::vector<std::string> duplicateLabels(
    std::span<const ProjectAssetDescriptor> assets,
    const ProjectAssetDescriptor* renamed = nullptr, std::string_view replacement = {})
{
    struct Group { Core::usize first, count; };
    std::unordered_map<std::string_view, Group> groups;
    groups.reserve(assets.size());
    std::vector<std::string> labels;
    for (Core::usize index = 0; index < assets.size(); ++index) {
        const std::string_view name = &assets[index] == renamed ? replacement : assets[index].displayName;
        auto [entry, inserted] = groups.try_emplace(name, Group{index, 1U});
        if (inserted) continue;
        if (labels.empty()) labels.resize(assets.size());
        auto& group = entry->second;
        if (group.count == 1U) labels[group.first] = std::format("01 · {}", name);
        labels[index] = std::format("{:02} · {}", ++group.count, name);
    }
    return labels;
}

} // namespace

std::string_view projectAssetKindLabel(AssetFormat::AssetKind kind) noexcept
{
    switch (kind)
    {
    case AssetFormat::AssetKind::Texture2D:
        return "Texture2D";
    case AssetFormat::AssetKind::Shader:
        return "Shader";
    case AssetFormat::AssetKind::Font:
        return "Font";
    case AssetFormat::AssetKind::Sprite:
        return "Sprite";
    case AssetFormat::AssetKind::Tileset:
        return "Tileset";
    case AssetFormat::AssetKind::TileMap:
        return "TileMap";
    case AssetFormat::AssetKind::StaticMesh:
        return "StaticMesh";
    case AssetFormat::AssetKind::SkinnedMesh:
        return "SkinnedMesh";
    case AssetFormat::AssetKind::AnimationClip3D:
        return "Animation3D";
    case AssetFormat::AssetKind::Material:
        return "Material";
    case AssetFormat::AssetKind::Prefab:
        return "Prefab";
    case AssetFormat::AssetKind::AudioClip:
        return "AudioClip";
    case AssetFormat::AssetKind::SpriteAnimationClip:
        return "Animation";
    case AssetFormat::AssetKind::TileMapChunk:
        return "TileChunk";
    case AssetFormat::AssetKind::EnvironmentMap:
        return "Environment";
    case AssetFormat::AssetKind::NavigationGrid2D:
        return "Navigation2D";
    case AssetFormat::AssetKind::Fx2D:
        return "FX2D";
    case AssetFormat::AssetKind::Prefab2D:
        return "Prefab2D";
    case AssetFormat::AssetKind::Invalid:
    default:
        return "Invalid";
    }
}

ProjectAssetOpenKind projectAssetOpenKind(AssetFormat::AssetKind kind) noexcept
{
    switch (kind)
    {
    case AssetFormat::AssetKind::Prefab:
        return ProjectAssetOpenKind::World3D;
    case AssetFormat::AssetKind::Prefab2D:
        return ProjectAssetOpenKind::World2D;
    case AssetFormat::AssetKind::TileMap:
        return ProjectAssetOpenKind::TileMap2D;
    case AssetFormat::AssetKind::SpriteAnimationClip:
        return ProjectAssetOpenKind::SpriteAnimation2D;
    case AssetFormat::AssetKind::Fx2D:
        return ProjectAssetOpenKind::Fx2D;
    default:
        return ProjectAssetOpenKind::AssetInspector;
    }
}

std::string_view projectAssetTypeFilterLabel(ProjectAssetTypeFilter filter) noexcept
{
    switch (filter)
    {
    case ProjectAssetTypeFilter::All:
        return "All Types";
    case ProjectAssetTypeFilter::Images:
        return "Images";
    case ProjectAssetTypeFilter::Models:
        return "Models";
    case ProjectAssetTypeFilter::Scenes:
        return "Scenes & Maps";
    case ProjectAssetTypeFilter::Audio:
        return "Audio";
    case ProjectAssetTypeFilter::Animation:
        return "Animation";
    case ProjectAssetTypeFilter::Other:
        return "Other";
    default:
        return "Invalid";
    }
}

bool projectAssetMatchesTypeFilter(AssetFormat::AssetKind kind,
                                   ProjectAssetTypeFilter filter) noexcept
{
    switch (filter)
    {
    case ProjectAssetTypeFilter::All:
        return kind != AssetFormat::AssetKind::Invalid;
    case ProjectAssetTypeFilter::Images:
        return kind == AssetFormat::AssetKind::Texture2D ||
               kind == AssetFormat::AssetKind::Sprite ||
               kind == AssetFormat::AssetKind::Tileset ||
               kind == AssetFormat::AssetKind::EnvironmentMap;
    case ProjectAssetTypeFilter::Models:
        return kind == AssetFormat::AssetKind::StaticMesh ||
               kind == AssetFormat::AssetKind::SkinnedMesh;
    case ProjectAssetTypeFilter::Scenes:
        return kind == AssetFormat::AssetKind::TileMap ||
               kind == AssetFormat::AssetKind::TileMapChunk ||
               kind == AssetFormat::AssetKind::NavigationGrid2D ||
               kind == AssetFormat::AssetKind::Prefab ||
               kind == AssetFormat::AssetKind::Prefab2D;
    case ProjectAssetTypeFilter::Audio:
        return kind == AssetFormat::AssetKind::AudioClip;
    case ProjectAssetTypeFilter::Animation:
        return kind == AssetFormat::AssetKind::AnimationClip3D ||
               kind == AssetFormat::AssetKind::SpriteAnimationClip;
    case ProjectAssetTypeFilter::Other:
        return kind == AssetFormat::AssetKind::Shader ||
               kind == AssetFormat::AssetKind::Font ||
               kind == AssetFormat::AssetKind::Material ||
               kind == AssetFormat::AssetKind::Fx2D;
    default:
        return false;
    }
}

Core::Result<ProjectAssetBrowserModel> ProjectAssetBrowserModel::Create(
    std::span<const ProjectAssetDescriptor> assets,
    ProjectAssetBrowserConfig config)
{
    if (config.itemCapacity == 0U ||
        config.itemCapacity > AssetFormat::Wire::MaxManifestEntries ||
        config.dependencyCapacity > AssetFormat::Wire::MaxManifestDependencies ||
        config.dependencyCapacityPerAsset > AssetFormat::Wire::MaxDependenciesPerAsset ||
        config.dependencyCapacityPerAsset > config.dependencyCapacity)
    {
        return Core::failure(EditorErrorCode::InvalidConfiguration,
                             "Project asset browser capacities are invalid");
    }
    if (assets.size() > config.itemCapacity)
    {
        return Core::failure(EditorErrorCode::ProjectAssetCapacityExceeded,
                             "Project Catalog exceeds the asset browser capacity");
    }
    try
    {
        std::vector<ProjectAssetDescriptor> ownedAssets(assets.begin(), assets.end());
        std::sort(ownedAssets.begin(), ownedAssets.end(),
                  [](const auto& left, const auto& right) {
                      return left.assetId < right.assetId;
                  });
        if (std::adjacent_find(ownedAssets.begin(), ownedAssets.end(),
                               [](const auto& left, const auto& right) {
                                   return left.assetId == right.assetId;
                               }) != ownedAssets.end())
        {
            return Core::failure(EditorErrorCode::InvalidConfiguration,
                                 "Project asset browser received duplicate AssetIds");
        }

        Core::usize dependencyCount = 0U;
        for (auto& asset : ownedAssets)
        {
            if (!asset.assetId || asset.assetKind == AssetFormat::AssetKind::Invalid ||
                asset.assetTypeVersion == 0U || asset.cookedFileBytes == 0U ||
                asset.cookedFileBytes > AssetFormat::Wire::MaxCookedFileBytes ||
                asset.displayName.empty() || !Core::isStrictUtf8WithoutNul(asset.displayName) ||
                !Core::isStrictUtf8WithoutNul(asset.sourcePathUtf8) ||
                !Core::isStrictUtf8WithoutNul(asset.folderPathUtf8) ||
                asset.dependencyCount != asset.dependencies.size())
            {
                return Core::failure(
                    EditorErrorCode::InvalidConfiguration,
                    "Project asset descriptor has invalid identity, metadata, or display name");
            }
            auto normalizedFolder = normalizeFolderPath(asset.folderPathUtf8);
            if (!normalizedFolder)
            {
                return Core::failure(std::move(normalizedFolder.error()));
            }
            asset.folderPathUtf8 = std::move(*normalizedFolder);
            if (asset.dependencies.size() > config.dependencyCapacityPerAsset ||
                asset.dependencies.size() > config.dependencyCapacity - dependencyCount)
            {
                return Core::failure(EditorErrorCode::ProjectAssetCapacityExceeded,
                                     "Project Catalog exceeds the asset dependency capacity");
            }
            dependencyCount += asset.dependencies.size();

            auto canonicalPath =
                AssetFormat::makeCookedArtifactPath(asset.assetKind, asset.assetId);
            if (!canonicalPath)
            {
                return Core::failure(EditorErrorCode::InvalidConfiguration,
                                     "Project asset descriptor has an unsupported asset kind");
            }
            asset.canonicalRelativeCookedPath.assign(canonicalPath->view());

            std::stable_sort(asset.dependencies.begin(), asset.dependencies.end(),
                             [](const auto& left, const auto& right) {
                                 return left.assetId < right.assetId;
                             });
            std::optional<Core::AssetId> previousDependency;
            for (const auto& dependency : asset.dependencies)
            {
                if (!dependency.assetId ||
                    dependency.expectedKind == AssetFormat::AssetKind::Invalid ||
                    !validDependencyFlags(dependency.flags) ||
                    dependency.assetId == asset.assetId ||
                    (previousDependency && dependency.assetId == *previousDependency))
                {
                    return Core::failure(EditorErrorCode::InvalidConfiguration,
                                         "Project asset descriptor has an invalid dependency");
                }
                previousDependency = dependency.assetId;
            }
        }

        for (const auto& asset : ownedAssets)
        {
            for (const auto& dependency : asset.dependencies)
            {
                const auto target = std::lower_bound(
                    ownedAssets.begin(), ownedAssets.end(), dependency.assetId,
                    [](const auto& candidate, Core::AssetId assetId) {
                        return candidate.assetId < assetId;
                    });
                if (target == ownedAssets.end() || target->assetId != dependency.assetId)
                {
                    return Core::failure(EditorErrorCode::InvalidConfiguration,
                                         "Project asset dependency target is missing");
                }
                if (target->assetKind != dependency.expectedKind)
                {
                    return Core::failure(EditorErrorCode::InvalidConfiguration,
                                         "Project asset dependency kind does not match its target");
                }
            }
        }

        std::vector<Core::usize> visibleIndices;
        visibleIndices.reserve(ownedAssets.size());
        for (Core::usize index = 0; index < ownedAssets.size(); ++index)
        {
            visibleIndices.push_back(index);
        }
        ProjectAssetBrowserModel model{config, std::move(ownedAssets), std::move(visibleIndices)};
        model.m_duplicateLabels = duplicateLabels(model.m_assets);
        return model;
    }
    catch (const std::bad_alloc&)
    {
        return Core::failure(Core::CoreErrorCode::OutOfMemory,
                             "Project asset browser allocation failed");
    }
}

ProjectAssetBrowserModel::ProjectAssetBrowserModel(
    ProjectAssetBrowserConfig config,
    std::vector<ProjectAssetDescriptor> assets,
    std::vector<Core::usize> visibleIndices) noexcept
    : m_config(config), m_assets(std::move(assets)),
      m_visibleIndices(std::move(visibleIndices))
{
    if (!m_visibleIndices.empty())
    {
        m_selectedVisibleIndex = 0U;
        m_selectedAssetId = m_assets[m_visibleIndices.front()].assetId;
    }
}

const ProjectAssetDescriptor* ProjectAssetBrowserModel::visibleItem(
    Core::usize visibleIndex) const noexcept
{
    if (visibleIndex >= m_visibleIndices.size())
    {
        return nullptr;
    }
    return &m_assets[m_visibleIndices[visibleIndex]];
}

std::string_view ProjectAssetBrowserModel::visibleItemLabel(Core::usize visibleIndex) const noexcept
{
    if (visibleIndex >= m_visibleIndices.size()) return {};
    const auto index = m_visibleIndices[visibleIndex];
    if (!m_duplicateLabels.empty() && !m_duplicateLabels[index].empty()) return m_duplicateLabels[index];
    return m_assets[index].displayName;
}

Core::u64 ProjectAssetBrowserModel::visibleItemStableKey(
    Core::usize visibleIndex) const noexcept
{
    if (visibleIndex >= m_visibleIndices.size())
    {
        return 0U;
    }
    return static_cast<Core::u64>(m_visibleIndices[visibleIndex]) + 1U;
}

const ProjectAssetDescriptor* ProjectAssetBrowserModel::selectedItem() const noexcept
{
    return m_selectedVisibleIndex ? visibleItem(*m_selectedVisibleIndex) : nullptr;
}

const ProjectAssetDescriptor* ProjectAssetBrowserModel::inspectorSnapshot(
    Core::AssetId assetId) const noexcept
{
    const auto asset = std::lower_bound(
        m_assets.begin(), m_assets.end(), assetId,
        [](const auto& candidate, Core::AssetId requestedAssetId) {
            return candidate.assetId < requestedAssetId;
        });
    return asset != m_assets.end() && asset->assetId == assetId ? &*asset : nullptr;
}

const ProjectAssetDescriptor* ProjectAssetBrowserModel::spriteAssetForTexture(
    Core::AssetId textureAssetId) const noexcept
{
    if (!textureAssetId) {
        return nullptr;
    }
    for (const ProjectAssetDescriptor& asset : m_assets) {
        if (asset.assetKind != AssetFormat::AssetKind::Sprite) {
            continue;
        }
        for (const AssetFormat::AssetDependency& dependency : asset.dependencies) {
            if (dependency.assetId == textureAssetId &&
                dependency.expectedKind == AssetFormat::AssetKind::Texture2D) {
                return &asset;
            }
        }
    }
    return nullptr;
}

const ProjectAssetDescriptor*
ProjectAssetBrowserModel::selectedInspectorSnapshot() const noexcept
{
    return m_selectedAssetId ? inspectorSnapshot(*m_selectedAssetId) : nullptr;
}

Core::Status ProjectAssetBrowserModel::setTypeFilter(
    ProjectAssetTypeFilter filter) noexcept
{
    return setFilterAndSearchQuery(filter, m_searchQueryUtf8);
}

Core::Status ProjectAssetBrowserModel::setSearchQuery(std::string_view queryUtf8) noexcept
{
    return setFilterAndSearchQuery(m_typeFilter, queryUtf8);
}

Core::Status ProjectAssetBrowserModel::setFilterAndSearchQuery(
    ProjectAssetTypeFilter filter, std::string_view queryUtf8) noexcept
{
    if (!validTypeFilter(filter))
    {
        return Core::failure(EditorErrorCode::InvalidConfiguration,
                             "Project asset browser type filter is invalid");
    }
    if (m_searchQueryUtf8 != queryUtf8)
    {
        if (!Core::isStrictUtf8WithoutNul(queryUtf8))
        {
            return Core::failure(EditorErrorCode::InvalidConfiguration,
                                 "Project asset browser search query is not strict UTF-8");
        }
        try
        {
            std::string nextQuery(queryUtf8);
            m_searchQueryUtf8.swap(nextQuery);
        }
        catch (const std::bad_alloc&)
        {
            return Core::failure(Core::CoreErrorCode::OutOfMemory,
                                 "Project asset browser search query allocation failed");
        }
    }
    else if (m_typeFilter == filter)
    {
        return Core::success();
    }
    m_typeFilter = filter;
    rebuildVisibleIndices();
    return Core::success();
}

Core::Status ProjectAssetBrowserModel::selectVisibleIndex(
    Core::usize visibleIndex) noexcept
{
    const auto* asset = visibleItem(visibleIndex);
    if (asset == nullptr)
    {
        return Core::failure(EditorErrorCode::ProjectAssetNotFound,
                             "Project asset browser selection is outside the visible range");
    }
    m_selectedVisibleIndex = visibleIndex;
    m_selectedAssetId = asset->assetId;
    return Core::success();
}

std::optional<Core::usize> ProjectAssetBrowserModel::findVisibleIndex(
    Core::AssetId assetId) const noexcept
{
    const auto visible = std::lower_bound(
        m_visibleIndices.begin(), m_visibleIndices.end(), assetId,
        [this](Core::usize index, Core::AssetId requestedAssetId) {
            return m_assets[index].assetId < requestedAssetId;
        });
    if (visible == m_visibleIndices.end() || m_assets[*visible].assetId != assetId) {
        return std::nullopt;
    }
    return static_cast<Core::usize>(visible - m_visibleIndices.begin());
}

Core::Status ProjectAssetBrowserModel::selectAsset(Core::AssetId assetId) noexcept
{
    if (const auto visible = findVisibleIndex(assetId)) return selectVisibleIndex(*visible);
    return Core::failure(EditorErrorCode::ProjectAssetNotFound,
                         "Project asset is not visible in the current filter");
}

Core::Status ProjectAssetBrowserModel::restoreAssetSelection(Core::AssetId assetId) noexcept
{
    if (const auto visible = findVisibleIndex(assetId)) return selectVisibleIndex(*visible);
    if (!inspectorSnapshot(assetId)) {
        return Core::failure(EditorErrorCode::ProjectAssetNotFound,
                             "Project asset browser selection is not in the Catalog snapshot");
    }
    m_selectedAssetId = assetId;
    m_selectedVisibleIndex.reset();
    return Core::success();
}

Core::Status ProjectAssetBrowserModel::renameAsset(
    Core::AssetId assetId, std::string_view displayName) noexcept
{
    if (displayName.empty() || !Core::isStrictUtf8WithoutNul(displayName)) {
        return Core::failure(EditorErrorCode::InvalidConfiguration,
                             "Project asset display name must be non-empty strict UTF-8");
    }
    const auto asset = std::lower_bound(
        m_assets.begin(), m_assets.end(), assetId,
        [](const auto& candidate, Core::AssetId requestedAssetId) {
            return candidate.assetId < requestedAssetId;
        });
    if (asset == m_assets.end() || asset->assetId != assetId) {
        return Core::failure(EditorErrorCode::ProjectAssetNotFound,
                             "Project asset is not in the Catalog snapshot");
    }
    try {
        auto labels = duplicateLabels(m_assets, &*asset, displayName);
        asset->displayName.assign(displayName);
        m_duplicateLabels = std::move(labels);
    } catch (const std::bad_alloc&) {
        return Core::failure(Core::CoreErrorCode::OutOfMemory,
                             "Project asset display name allocation failed");
    }
    rebuildVisibleIndices();
    return Core::success();
}

void ProjectAssetBrowserModel::rebuildVisibleIndices() noexcept
{
    m_visibleIndices.clear();
    m_selectedVisibleIndex.reset();
    for (Core::usize index = 0; index < m_assets.size(); ++index)
    {
        if (!projectAssetMatchesTypeFilter(m_assets[index].assetKind, m_typeFilter))
        {
            continue;
        }
        const auto& label = m_duplicateLabels.empty() || m_duplicateLabels[index].empty()
            ? m_assets[index].displayName : m_duplicateLabels[index];
        if (!containsAsciiInsensitive(label, m_searchQueryUtf8) &&
            !containsAsciiInsensitive(m_assets[index].sourcePathUtf8, m_searchQueryUtf8) &&
            !containsAsciiInsensitive(m_assets[index].folderPathUtf8, m_searchQueryUtf8) &&
            !containsAsciiInsensitive(projectAssetKindLabel(m_assets[index].assetKind),
                                      m_searchQueryUtf8))
        {
            continue;
        }
        if (m_selectedAssetId && m_assets[index].assetId == *m_selectedAssetId)
        {
            m_selectedVisibleIndex = m_visibleIndices.size();
        }
        m_visibleIndices.push_back(index);
    }
    if (!m_selectedVisibleIndex && !m_selectedAssetId && !m_visibleIndices.empty())
    {
        m_selectedVisibleIndex = 0U;
        if (!m_selectedAssetId)
        {
            m_selectedAssetId = m_assets[m_visibleIndices.front()].assetId;
        }
    }
}

} // namespace Tina::Editor
