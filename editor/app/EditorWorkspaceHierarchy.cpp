#include "EditorWorkspaceState.hpp"
#include <tina/core/base/Types.hpp>

#include <cmath>
#include <numeric>

namespace Tina::EditorApp::WorkspaceInternal {

std::chrono::milliseconds editorDoubleClickInterval() noexcept
{
#if defined(_WIN32)
    return std::chrono::milliseconds{::GetDoubleClickTime()};
#else
    return std::chrono::milliseconds{400};
#endif
}

namespace {

[[nodiscard]] bool pointInRect(const UI::UILogicalRect& rect,
                               UI::UILogicalPoint point) noexcept
{
    return std::isfinite(point.x) && std::isfinite(point.y) &&
           point.x >= rect.x && point.y >= rect.y &&
           point.x < rect.x + rect.width &&
           point.y < rect.y + rect.height;
}

[[nodiscard]] constexpr char hierarchyAsciiLower(char value) noexcept
{
    return value >= 'A' && value <= 'Z'
               ? static_cast<char>(value + ('a' - 'A'))
               : value;
}

[[nodiscard]] bool hierarchyLabelContains(
    std::string_view label, std::string_view filter) noexcept
{
    if (filter.empty()) {
        return true;
    }
    if (filter.size() > label.size()) {
        return false;
    }
    for (Tina::Core::usize offset = 0;
         offset + filter.size() <= label.size(); ++offset) {
        bool matches = true;
        for (Tina::Core::usize index = 0; index < filter.size(); ++index) {
            if (hierarchyAsciiLower(label[offset + index]) !=
                hierarchyAsciiLower(filter[index])) {
                matches = false;
                break;
            }
        }
        if (matches) {
            return true;
        }
    }
    return false;
}

// Same indexing as the creation registries. The display name and icon must
// follow the template even when the user gives a node an unrelated name.
constexpr std::array World2DIcons{
    EditorIcon::Node2D, EditorIcon::Marker, EditorIcon::Sprite, EditorIcon::AnimatedSprite,
    EditorIcon::TileMap, EditorIcon::Emitter, EditorIcon::Camera, EditorIcon::PointLight,
    EditorIcon::Occluder, EditorIcon::StaticBody, EditorIcon::RigidBody, EditorIcon::CharacterBody,
    EditorIcon::Area, EditorIcon::CollisionShape, EditorIcon::Navigation, EditorIcon::AudioPlayer,
    EditorIcon::Prefab,
};
constexpr std::array World3DIcons{
    EditorIcon::Node3D, EditorIcon::Marker, EditorIcon::Mesh, EditorIcon::SkinnedMesh,
    EditorIcon::Camera, EditorIcon::DirectionalLight, EditorIcon::PointLight, EditorIcon::SpotLight,
};
static_assert(World2DIcons.size() == Editor::World2DNodeTemplateCount);
static_assert(World3DIcons.size() == Editor::World3DNodeTemplateCount);

struct HierarchyKind final {
    std::string_view name;
    EditorIcon icon;
};

template <typename Kind>
[[nodiscard]] Core::Result<HierarchyKind> hierarchyKind(
    Core::Result<Kind> nodeKind, std::span<const Editor::EditorNodeTemplateInfo> registry,
    std::span<const EditorIcon> icons)
{
    if (!nodeKind) {
        return Tina::Core::failure(std::move(nodeKind.error()));
    }
    const auto index = static_cast<Tina::Core::usize>(*nodeKind);
    if (index >= registry.size() || index >= icons.size()) {
        return Tina::Core::failure(
            Tina::Editor::EditorErrorCode::InvalidAuthoringOperation,
            "Hierarchy node kind is outside the creation registry");
    }
    return HierarchyKind{registry[index].displayName, icons[index]};
}

} // namespace

auto EditorWorkspaceState::automaticHierarchyStableId(
    bool preferLast) const noexcept -> std::optional<u32>{
    if (!previewWorld_.has_value()) {
        return std::nullopt;
    }
    const auto transformable = [this](const EditorHierarchyRow& row) noexcept {
        if (row.stableId == 0U || !row.visibleIndex) {
            return false;
        }
        const Tina::Scene::EntityId entity = findPreviewEntity(row.stableId);
        return entity.hasValue() && previewWorld_->worldTransform(entity) != nullptr;
    };
    if (preferLast) {
        const auto row = std::find_if(hierarchyRows_.rbegin(),
                                      hierarchyRows_.rend(), transformable);
        return row == hierarchyRows_.rend()
                   ? std::nullopt
                   : std::optional<u32>{row->stableId};
    }
    const auto row = std::find_if(hierarchyRows_.begin(), hierarchyRows_.end(),
                                  transformable);
    return row == hierarchyRows_.end()
               ? std::nullopt
               : std::optional<u32>{row->stableId};
}

auto EditorWorkspaceState::synchronizeViewportSelectionFromHierarchy() noexcept -> void{
    const Tina::Core::usize previousCount = viewportSelectedEntityCount_;
    const auto previousSelection = std::span<const u64>(
        viewportSelectedEntityIds_.data(), previousCount);
    std::array<u64, Tina::Editor::EditorMarqueeSelectionCapacity> next{};
    Tina::Core::usize nextCount = 0;
    viewportSelectedEntityCount_ = 0;
    if (assetInspectorActive_) {
        if (!previousSelection.empty()) {
            ++viewportSelectionRevision_;
        }
        return;
    }
    const u64 stableId = stableEntityIdForHierarchyItem(selectionKey_);
    if (stableId != 0U) {
        next[0] = stableId;
        nextCount = 1;
    }
    const bool changed = previousSelection.size() != nextCount ||
                         !std::equal(previousSelection.begin(),
                                     previousSelection.end(), next.begin());
    if (changed) {
        std::copy_n(next.begin(), nextCount,
                    viewportSelectedEntityIds_.begin());
        ++viewportSelectionRevision_;
    }
    viewportSelectedEntityCount_ = nextCount;
}

auto EditorWorkspaceState::hierarchyRowIndex(u32 stableId) const noexcept -> std::optional<u32>
{
    const auto it = std::lower_bound(hierarchyById_.begin(), hierarchyById_.end(), stableId,
        [this](u32 index, u32 id) { return hierarchyRows_[index].stableId < id; });
    if (it == hierarchyById_.end() || hierarchyRows_[*it].stableId != stableId) {
        return std::nullopt;
    }
    return *it;
}

auto EditorWorkspaceState::hierarchyRow(u32 stableId) const noexcept -> const EditorHierarchyRow*
{
    const auto index = hierarchyRowIndex(stableId);
    return index ? &hierarchyRows_[*index] : nullptr;
}

auto EditorWorkspaceState::hierarchyDisplayLabel(
    UI::UITreeViewItemKey key) const noexcept -> std::string_view{
    const u32 stableId = stableEntityIdForHierarchyItem(key);
    const EditorHierarchyRow* row = hierarchyRow(stableId);
    if (row != nullptr) {
        return row->label;
    }
    return stableId == 0U
               ? (workspaceMode_ == WorkspaceMode::World2D
                      ? std::string_view{"World2D Scene"}
                      : std::string_view{"World3D Scene"})
               : std::string_view{"Unavailable scene item"};
}

auto EditorWorkspaceState::hierarchyDisplayKind(
    UI::UITreeViewItemKey key) const noexcept -> std::string_view{
    const u32 stableId = stableEntityIdForHierarchyItem(key);
    if (stableId == 0U) {
        return workspaceMode_ == WorkspaceMode::World2D
                   ? std::string_view{"World2D document"}
                   : std::string_view{"Prefab document"};
    }
    // Reports the node template so the Inspector header agrees with both the
    // hierarchy label and the kind the user picked at creation time.
    const EditorHierarchyRow* row = hierarchyRow(stableId);
    if (row != nullptr && !row->kindName.empty()) {
        return row->kindName;
    }
    return workspaceMode_ == WorkspaceMode::World2D
               ? std::string_view{"Node2D"}
               : std::string_view{"Node3D"};
}

auto EditorWorkspaceState::hierarchyDisplayNote(
    UI::UITreeViewItemKey key) const noexcept -> std::string_view{
    if (stableEntityIdForHierarchyItem(key) == 0U) {
        return workspaceMode_ == WorkspaceMode::World2D
                   ? std::string_view{"Canonical World2D scene root."}
                   : std::string_view{"Canonical Prefab scene root."};
    }
        return workspaceMode_ == WorkspaceMode::World2D
               ? std::string_view{"Stable Node2D identity in the scene hierarchy."}
               : std::string_view{"Stable Node3D identity in the scene hierarchy."};
}

void EditorWorkspaceState::updateHierarchyVisibility() noexcept
{
    // The model reserves one slot per row. TreeView callbacks never grow this vector.
    visibleHierarchyRows_.clear();
    hierarchyMatchCount_ = 0;
    hierarchyFirstMatchStableId_ = 0U;
    const bool filtered = !hierarchyFilterUtf8_.empty();
    if (filtered) {
        for (auto& row : hierarchyRows_) {
            row.filterVisible = row.stableId != 0U &&
                (hierarchyLabelContains(row.label, hierarchyFilterUtf8_) ||
                 hierarchyLabelContains(row.kindName, hierarchyFilterUtf8_));
            if (row.filterVisible) {
                if (hierarchyMatchCount_ == 0U) {
                    hierarchyFirstMatchStableId_ = row.stableId;
                }
                ++hierarchyMatchCount_;
            }
        }
        // Preorder puts every parent before its descendants. Traverse backwards once
        // to include the path to a direct match, without counting its ancestors again.
        for (auto it = hierarchyRows_.rbegin(); it != hierarchyRows_.rend(); ++it) {
            if (it->filterVisible && it->stableId != 0U) {
                hierarchyRows_[it->parentRow].filterVisible = true;
            }
        }
    }
    for (u32 index = 0; index < hierarchyRows_.size(); ++index) {
        auto& row = hierarchyRows_[index];
        const auto& parent = hierarchyRows_[row.parentRow];
        const bool visible = index == 0U || (filtered ? row.filterVisible
            : parent.visibleIndex.has_value() && !parent.collapsed);
        if (visible) {
            row.visibleIndex = static_cast<u32>(visibleHierarchyRows_.size());
            visibleHierarchyRows_.push_back(index);
        } else {
            row.visibleIndex.reset();
        }
    }
}

auto EditorWorkspaceState::hierarchyCountText() const -> std::string
{
    const auto count = hierarchyRows_.empty() ? 0U : hierarchyRows_.size() - 1U;
    if (hierarchyFilterUtf8_.empty()) return std::to_string(count);
    return std::to_string(hierarchyMatchCount_) + "/" + std::to_string(count);
}

auto EditorWorkspaceState::visibleHierarchyIndex(u64 stableId) const noexcept -> std::optional<u64>
{
    if (stableId > (std::numeric_limits<u32>::max)()) return std::nullopt;
    const auto* row = hierarchyRow(static_cast<u32>(stableId));
    if (!row || !row->visibleIndex) return std::nullopt;
    return *row->visibleIndex;
}

auto EditorWorkspaceState::hierarchyEntityLabel(
    std::string_view kindName, u32 stableId) -> std::string{
    std::string label{kindName};
    label += " #";
    label += std::to_string(stableId);
    return label;
}

auto EditorWorkspaceState::hierarchyLabelForStableId(
    std::string_view kindName, u32 stableId,
    std::string_view authoredName) const -> std::string
{
    if (!authoredName.empty()) {
        return std::string{authoredName};
    }
    return hierarchyEntityLabel(kindName, stableId);
}

auto EditorWorkspaceState::rebuildHierarchyModel() -> Tina::Core::Status{
    try {
        std::vector<EditorHierarchyRow> candidate;
        const auto contentCount = workspaceMode_ == WorkspaceMode::World2D
            ? document_.entityCount() : document3D_.nodeCount();
        candidate.reserve(contentCount + 1U);
        std::vector<u32> byId;
        byId.reserve(contentCount + 1U);
        candidate.push_back({
            .key = HierarchyDocumentRootKey,
            .stableId = 0,
            .parentStableId = 0,
            .level = 0,
            .expandable = true,
            .label = workspaceMode_ == WorkspaceMode::World2D
                         ? "World2D Scene"
                         : "World3D Scene",
        });

        struct PendingHierarchyNode final {
            Tina::Core::usize index = 0;
            u32 level = 0;
            u32 parentRow = 0;
        };

        if (workspaceMode_ == WorkspaceMode::World2D) {
            std::vector<Tina::AssetFormat::World2DEntityDesc> entities;
            auto snapshot = document_.parseCurrentSnapshot(entities);
            if (!snapshot) {
                return Tina::Core::failure(std::move(snapshot.error()));
            }

            // Reuse this buffer for the final ID index once source indices are no longer needed.
            byId.resize(entities.size());
            std::iota(byId.begin(), byId.end(), 0U);
            const auto entityId = [&](u32 i) { return entities[i].stableEntityId; };
            std::ranges::sort(byId, {}, entityId);
            if ((!byId.empty() && entityId(byId.front()) == 0U) ||
                std::ranges::adjacent_find(byId, {}, entityId) != byId.end()) {
                return Tina::Core::failure(
                    Tina::Editor::EditorErrorCode::InvalidAuthoringOperation,
                    "World2D hierarchy contains a duplicate or zero stable ID");
            }

            const Tina::Core::usize documentRootIndex = entities.size();
            std::vector<std::vector<Tina::Core::usize>> children(
                entities.size() + 1U);
            for (Tina::Core::usize index = 0; index < entities.size(); ++index) {
                Tina::Core::usize parentIndex = documentRootIndex;
                if (entities[index].parentStableEntityId != 0U) {
                    const auto id = entities[index].parentStableEntityId;
                    const auto parent = std::ranges::lower_bound(byId, id, {}, entityId);
                    if (parent == byId.end() || entityId(*parent) != id) {
                        return Tina::Core::failure(
                            Tina::Editor::EditorErrorCode::InvalidAuthoringOperation,
                            "World2D hierarchy contains a missing parent");
                    }
                    parentIndex = *parent;
                }
                children[parentIndex].push_back(index);
            }

            std::vector<PendingHierarchyNode> pending;
            pending.reserve(entities.size());
            for (auto root = children[documentRootIndex].rbegin();
                 root != children[documentRootIndex].rend(); ++root) {
                pending.push_back({.index = *root, .level = 1U});
            }
            std::vector<u8> published(entities.size(), 0U);
            Tina::Core::usize publishedCount = 0;
            while (!pending.empty()) {
                const PendingHierarchyNode current = pending.back();
                pending.pop_back();
                if (published[current.index] != 0U) {
                    return Tina::Core::failure(
                        Tina::Editor::EditorErrorCode::InvalidAuthoringOperation,
                        "World2D hierarchy would publish an entity more than once");
                }
                published[current.index] = 1U;
                ++publishedCount;
                const auto& entity = entities[current.index];
                auto kind = hierarchyKind(Editor::classifyWorld2DNodeTemplate(entity),
                                          Editor::world2DNodeTemplateRegistry(), World2DIcons);
                if (!kind) {
                    return Tina::Core::failure(std::move(kind.error()));
                }
                candidate.push_back({
                    .key = entity.stableEntityId,
                    .stableId = entity.stableEntityId,
                    .parentStableId = entity.parentStableEntityId,
                    .level = current.level,
                    .expandable = !children[current.index].empty(),
                    .icon = kind->icon,
                    .parentRow = current.parentRow,
                    .label = hierarchyLabelForStableId(kind->name,
                                                       entity.stableEntityId,
                                                       entity.name),
                    .kindName = kind->name,
                });
                for (auto child = children[current.index].rbegin();
                     child != children[current.index].rend(); ++child) {
                    pending.push_back({
                        .index = *child,
                        .level = current.level + 1U,
                        .parentRow = static_cast<u32>(candidate.size() - 1U),
                    });
                }
            }
            if (publishedCount != entities.size()) {
                return Tina::Core::failure(
                    Tina::Editor::EditorErrorCode::InvalidAuthoringOperation,
                    "World2D hierarchy contains a parent cycle");
            }
        } else {
            std::vector<Tina::AssetFormat::PrefabNodeView> nodes;
            auto prefab = document3D_.parseCurrentPrefab(nodes);
            if (!prefab) {
                return Tina::Core::failure(std::move(prefab.error()));
            }

            for (Tina::Core::usize index = 0; index < nodes.size(); ++index) {
                if (nodes[index].parentIndex < -1 ||
                    (nodes[index].parentIndex >= 0 &&
                     static_cast<Tina::Core::usize>(nodes[index].parentIndex) >=
                         nodes.size())) {
                    return Tina::Core::failure(
                        Tina::Editor::EditorErrorCode::InvalidAuthoringOperation,
                        "World3D hierarchy contains an out-of-range parent index");
                }
            }

            const Tina::Core::usize documentRootIndex = nodes.size();
            std::vector<std::vector<Tina::Core::usize>> children(nodes.size() + 1U);
            for (Tina::Core::usize index = 0; index < nodes.size(); ++index) {
                const Tina::Core::usize parentIndex = nodes[index].parentIndex < 0
                    ? documentRootIndex
                    : static_cast<Tina::Core::usize>(nodes[index].parentIndex);
                children[parentIndex].push_back(index);
            }

            std::vector<PendingHierarchyNode> pending;
            pending.reserve(nodes.size());
            for (auto root = children[documentRootIndex].rbegin();
                 root != children[documentRootIndex].rend(); ++root) {
                pending.push_back({.index = *root, .level = 1U});
            }
            std::vector<u8> published(nodes.size(), 0U);
            Tina::Core::usize publishedCount = 0;
            while (!pending.empty()) {
                const PendingHierarchyNode current = pending.back();
                pending.pop_back();
                if (published[current.index] != 0U) {
                    return Tina::Core::failure(
                        Tina::Editor::EditorErrorCode::InvalidAuthoringOperation,
                        "World3D hierarchy would publish a node more than once");
                }
                published[current.index] = 1U;
                ++publishedCount;
                const auto& node = nodes[current.index];
                const u32 parentStableId = node.parentIndex < 0
                    ? 0U
                    : nodes[static_cast<Tina::Core::usize>(node.parentIndex)]
                          .stableNodeId;
                auto kind = hierarchyKind(Editor::classifyWorld3DNodeTemplate(node),
                                          Editor::world3DNodeTemplateRegistry(), World3DIcons);
                if (!kind) {
                    return Tina::Core::failure(std::move(kind.error()));
                }
                candidate.push_back({
                    .key = node.stableNodeId,
                    .stableId = node.stableNodeId,
                    .parentStableId = parentStableId,
                    .level = current.level,
                    .expandable = !children[current.index].empty(),
                    .icon = kind->icon,
                    .parentRow = current.parentRow,
                    .label = hierarchyLabelForStableId(kind->name, node.stableNodeId,
                                                       node.name),
                    .kindName = kind->name,
                });
                for (auto child = children[current.index].rbegin();
                     child != children[current.index].rend(); ++child) {
                    pending.push_back({
                        .index = *child,
                        .level = current.level + 1U,
                        .parentRow = static_cast<u32>(candidate.size() - 1U),
                    });
                }
            }
            if (publishedCount != nodes.size()) {
                return Tina::Core::failure(
                    Tina::Editor::EditorErrorCode::InvalidAuthoringOperation,
                    "World3D hierarchy contains a parent cycle");
            }
        }

        candidate.front().expandable = candidate.size() > 1U;
        byId.resize(candidate.size());
        std::iota(byId.begin(), byId.end(), 0U);
        const auto stableId = [&](u32 i) { return candidate[i].stableId; };
        std::ranges::sort(byId, {}, stableId);
        // Includes the synthetic document root, so a zero content ID also fails.
        if (std::ranges::adjacent_find(byId, {}, stableId) != byId.end()) {
            return Tina::Core::failure(Tina::Editor::EditorErrorCode::InvalidAuthoringOperation,
                                       "Scene hierarchy contains a duplicate or zero stable ID");
        }
        const auto owner = workspaceMode_ == WorkspaceMode::World2D
            ? world2DDocumentOwnerKey_ : world3DDocumentOwnerKey_;
        if (hierarchyOwner_ && *hierarchyOwner_ == owner) {
            for (auto& row : candidate) {
                const auto* previous = hierarchyRow(row.stableId);
                row.collapsed = row.expandable && previous && previous->collapsed;
            }
        }
        // Last fallible allocation. Publish the row table and ID index together.
        visibleHierarchyRows_.reserve(candidate.size());
        hierarchyRows_.swap(candidate);
        hierarchyById_.swap(byId);
        hierarchyOwner_ = owner;
        updateHierarchyVisibility();
        return Tina::Core::success();
    } catch (const std::bad_alloc&) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::OutOfMemory,
            "Editor hierarchy model allocation failed");
    }
}

auto EditorWorkspaceState::refreshHierarchyTree(
    Tina::PrimaryWindowUITreeUpdater& tree, u32 preferredStableId) -> Tina::Core::Status{
    if (auto status = rebuildHierarchyModel(); !status) {
        return status;
    }
    if (auto status = tree.invalidateTreeViewItems(hierarchyTree_); !status) {
        return status;
    }
    const auto countText = hierarchyCountText();
    if (auto status = tree.setText(hierarchyCount_, countText); !status) {
        return status;
    }
    const u64 index = visibleHierarchyIndex(preferredStableId).value_or(0U);
    if (auto status = tree.setTreeViewSelectedIndex(hierarchyTree_, index); !status) {
        return status;
    }
    UI::UITreeViewItemDescriptor selected{};
    if (!resolveHierarchyItem(this, index, selected)) {
        return Tina::Core::failure(
            Tina::Editor::EditorErrorCode::EntityNotFound,
            "Editor hierarchy could not resolve its selected item");
    }
    selectionKey_ = selected.key;
    synchronizeViewportSelectionFromHierarchy();
    counters_.hierarchyLogicalItems = hierarchyItemCount(this);
    return Tina::Core::success();
}

auto EditorWorkspaceState::processInspectorNavigation(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    if (!pendingInspectorNavigation_) {
        return Tina::Core::success();
    }
    const auto request = *pendingInspectorNavigation_;
    pendingInspectorNavigation_.reset();
    const auto* tab = documentTabs_.activeTab();
    if (!tab || tab->key != request.documentKey || hierarchyOwner_ != request.documentKey ||
        !sceneDocumentActive() || assetInspectorActive_ || viewportSelectedEntityCount_ > 1U ||
        pendingSelectionStableId_ || hierarchyRefreshPending_ ||
        stableEntityIdForHierarchyItem(selectionKey_) != request.sourceStableId) {
        return Tina::Core::success();
    }
    const auto* source = hierarchyRow(request.sourceStableId);
    const auto* target = hierarchyRow(request.targetStableId);
    if (!source || !target || (target->stableId != 0U && target->stableId != source->parentStableId)) {
        return Tina::Core::success();
    }
    auto selection = tree.treeViewSelection(hierarchyTree_);
    if (!selection) {
        return Tina::Core::failure(std::move(selection.error()));
    }
    if (selection->key != source->key) {
        return Tina::Core::success();
    }
    // A search already includes every ancestor of a match. Keep the query and
    // its saved collapse state intact. Outside search only open the target path.
    if (!target->visibleIndex && hierarchyFilterUtf8_.empty()) {
        for (const auto* row = target; row->stableId != 0U;) {
            auto& ancestor = hierarchyRows_[row->parentRow];
            ancestor.collapsed = false;
            row = &ancestor;
        }
        updateHierarchyVisibility();
        if (auto status = tree.invalidateTreeViewItems(hierarchyTree_); !status) {
            return status;
        }
    }
    if (!target->visibleIndex) {
        return Tina::Core::success();
    }
    return selectAndRevealHierarchyItem(tree, *target->visibleIndex);
}

auto EditorWorkspaceState::selectAndRevealHierarchyItem(
    Tina::PrimaryWindowUITreeUpdater& tree, u64 index) -> Tina::Core::Status
{
    if (auto status = tree.setTreeViewSelectedIndex(hierarchyTree_, index); !status) {
        return status;
    }
    return tree.scrollTreeViewToIndex(hierarchyTree_, index, UI::UITreeViewScrollAlignment::Nearest);
}

auto EditorWorkspaceState::hierarchyDataSource() noexcept -> UI::UITreeViewDataSource{
    return UI::UITreeViewDataSource{
        .state = this,
        .itemCount = &EditorWorkspaceState::hierarchyItemCount,
        .resolveItem = &EditorWorkspaceState::resolveHierarchyItem,
        .setItemExpanded = &EditorWorkspaceState::setHierarchyExpanded,
        .findVisibleIndex = [](const void* state, UI::UITreeViewItemKey key) noexcept -> std::optional<u64> {
            const auto* self = static_cast<const EditorWorkspaceState*>(state);
            if (!self || key == UI::InvalidUITreeViewItemKey) return std::nullopt;
            return self->visibleHierarchyIndex(key == HierarchyDocumentRootKey ? 0U : key);
        },
    };
}

auto EditorWorkspaceState::hierarchyItemCount(const void* state) noexcept -> u64{
    const auto* self = static_cast<const EditorWorkspaceState*>(state);
    return self ? static_cast<u64>(self->visibleHierarchyRows_.size()) : 0U;
}

auto EditorWorkspaceState::resolveHierarchyItem(const void* state, u64 logicalIndex,
                                 UI::UITreeViewItemDescriptor& output) noexcept -> bool{
    const auto* self = static_cast<const EditorWorkspaceState*>(state);
    if (self == nullptr) {
        return false;
    }
    if (logicalIndex >= self->visibleHierarchyRows_.size()) return false;
    const auto index = self->visibleHierarchyRows_[static_cast<Tina::Core::usize>(logicalIndex)];
    const auto& row = self->hierarchyRows_[index];
    output = UI::UITreeViewItemDescriptor{
        .key = row.key,
        .label = row.label,
        .level = row.level,
        .enabled = true,
        .expandable = row.expandable,
        .expanded = row.expandable && (!self->hierarchyFilterUtf8_.empty() || !row.collapsed),
        .icon = editorIconContent(row.icon).source,
    };
    return true;
}

auto EditorWorkspaceState::setHierarchyExpanded(void* state, UI::UITreeViewItemKey key, bool expanded) noexcept -> bool
{
    auto* self = static_cast<EditorWorkspaceState*>(state);
    if (!self) return false;
    const auto index = self->hierarchyRowIndex(stableEntityIdForHierarchyItem(key));
    if (!index) return false;
    auto& row = self->hierarchyRows_[*index];
    if (row.key != key || !row.expandable) return false;
    // Search temporarily forces ancestors open. Ignore toggles until the filter clears.
    if (self->hierarchyFilterUtf8_.empty() && row.collapsed == expanded) {
        row.collapsed = !expanded;
        self->updateHierarchyVisibility();
    }
    return true;
}

auto EditorWorkspaceState::hierarchyStableIdAtPosition(
    UI::UILogicalPoint position) const noexcept -> std::optional<u32>
{
    // The scroll bar is part of the tree bounds, outside the row viewport.
    if (!pointInRect(hierarchyTreeRect_, position) ||
        position.x >= hierarchyTreeRect_.x + hierarchyTreeMetrics_.viewportSize.width ||
        hierarchyTreeStyle_.rowHeight <= 0.0F) {
        return std::nullopt;
    }
    const float localY = position.y - hierarchyTreeRect_.y +
                         hierarchyTreeMetrics_.scrollOffset;
    if (localY < 0.0F) {
        return std::nullopt;
    }
    const u64 logicalIndex = static_cast<u64>(localY / hierarchyTreeStyle_.rowHeight);
    if (logicalIndex >= hierarchyTreeMetrics_.logicalItemCount || logicalIndex >= visibleHierarchyRows_.size()) {
        return std::nullopt;
    }
    return hierarchyRows_[visibleHierarchyRows_[static_cast<Core::usize>(logicalIndex)]].stableId;
}

auto EditorWorkspaceState::hierarchyDropRequestAtPosition(
    UI::UILogicalPoint position) const noexcept
    -> std::optional<HierarchyDropRequest>
{
    if (hierarchyDragStableId_ == 0U) {
        return std::nullopt;
    }
    const auto targetStableId = hierarchyStableIdAtPosition(position);
    if (!targetStableId.has_value() || *targetStableId == hierarchyDragStableId_) {
        return std::nullopt;
    }
    const float localY = position.y - hierarchyTreeRect_.y +
                         hierarchyTreeMetrics_.scrollOffset;
    const float rowHeight = hierarchyTreeStyle_.rowHeight;
    const float rowFraction = std::fmod(localY, rowHeight) / rowHeight;
    HierarchyDropIntent intent = HierarchyDropIntent::Reparent;
    if (*targetStableId != 0U && rowFraction < 0.25F) {
        intent = HierarchyDropIntent::ReorderBefore;
    } else if (*targetStableId != 0U && rowFraction > 0.75F) {
        intent = HierarchyDropIntent::ReorderAfter;
    }
    return HierarchyDropRequest{
        .sourceStableId = hierarchyDragStableId_,
        .targetStableId = *targetStableId,
        .intent = intent,
    };
}

auto EditorWorkspaceState::refreshHierarchyDropIndicator(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    const auto hideIndicator = [&]() -> Tina::Core::Status {
        hierarchyDropIndicatorStableId_ = 0U;
        hierarchyPublishedDrop_.reset();
        hierarchyDropIndicatorIntent_ = HierarchyDropIntent::Reparent;
        hierarchyDropIndicatorLayout_ =
            hierarchyRenameLayout(UI::UIVisibility::Collapsed);
        return hierarchyDropIndicator_.hasValue()
                   ? tree.setLayoutStyle(
                         hierarchyDropIndicator_, hierarchyDropIndicatorLayout_)
                   : Tina::Core::success();
    };
    if (!hierarchyDropIndicator_.hasValue() || !hierarchyDragActive_ ||
        hierarchyDragStableId_ == 0U) {
        return hideIndicator();
    }

    const auto dropRequest =
        hierarchyDropRequestAtPosition(hierarchyDragCurrentPosition_);
    if (!dropRequest.has_value()) {
        return hideIndicator();
    }
    const u32 targetStableId = dropRequest->targetStableId;
    const auto logicalIndex = visibleHierarchyIndex(targetStableId);
    if (!logicalIndex.has_value()) {
        return hideIndicator();
    }
    auto rowNode = tree.treeViewMaterializedItemNode(
        hierarchyTree_, *logicalIndex);
    if (!rowNode) {
        return Tina::Core::failure(std::move(rowNode.error()));
    }
    if (!rowNode->hasValue()) {
        return hideIndicator();
    }
    auto rowRect = tree.committedLayoutRect(*rowNode);
    if (!rowRect) {
        return Tina::Core::failure(std::move(rowRect.error()));
    }
    auto dockRect = tree.committedLayoutRect(leftDock_);
    if (!dockRect) {
        return Tina::Core::failure(std::move(dockRect.error()));
    }

    const HierarchyDropIntent intent = dropRequest->intent;
    std::string_view indicatorText = "[Inside]";
    if (intent == HierarchyDropIntent::ReorderBefore) {
        indicatorText = "[Before]";
    } else if (intent == HierarchyDropIntent::ReorderAfter) {
        indicatorText = "[After]";
    }

    constexpr float IndicatorWidth = 96.0F;
    constexpr float IndicatorHeight = 22.0F;
    constexpr float IndicatorInset = 6.0F;
    const float contentOriginX = dockRect->x + leftDockLayout_.padding.left;
    const float contentOriginY = dockRect->y + leftDockLayout_.padding.top;
    const float offsetX =
        (std::max)(rowRect->x + IndicatorInset,
                   rowRect->right() - IndicatorWidth - IndicatorInset) -
        contentOriginX;
    float indicatorY = rowRect->y +
                       (rowRect->height - IndicatorHeight) * 0.5F;
    if (intent == HierarchyDropIntent::ReorderBefore) {
        indicatorY = rowRect->y;
    } else if (intent == HierarchyDropIntent::ReorderAfter) {
        indicatorY = rowRect->bottom() - IndicatorHeight;
    }
    hierarchyDropIndicatorStableId_ = targetStableId;
    hierarchyDropIndicatorIntent_ = intent;
    hierarchyPublishedDrop_ = *dropRequest;
    hierarchyDropIndicatorLayout_ = hierarchyRenameLayout(
        UI::UIVisibility::Visible, offsetX, indicatorY - contentOriginY,
        IndicatorWidth, IndicatorHeight);
    if (auto status = tree.setText(hierarchyDropIndicator_, indicatorText);
        !status) {
        return status;
    }
    return tree.setLayoutStyle(
        hierarchyDropIndicator_, hierarchyDropIndicatorLayout_);
}

auto EditorWorkspaceState::updateHierarchyPreselectionVisual(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    UI::UILayoutStyle collapsed =
        hierarchyRenameLayout(UI::UIVisibility::Collapsed);
    if (!hierarchyPreselectionNode_.hasValue() ||
        hierarchyPreselectionStableId_ == 0U || hierarchyDragActive_) {
        return tree.setLayoutStyle(hierarchyPreselectionNode_, collapsed);
    }
    const auto logicalIndex =
        visibleHierarchyIndex(hierarchyPreselectionStableId_);
    if (!logicalIndex.has_value()) {
        hierarchyPreselectionStableId_ = 0U;
        return tree.setLayoutStyle(hierarchyPreselectionNode_, collapsed);
    }
    auto rowNode = tree.treeViewMaterializedItemNode(
        hierarchyTree_, *logicalIndex);
    if (!rowNode) {
        return Tina::Core::failure(std::move(rowNode.error()));
    }
    if (!rowNode->hasValue()) {
        return tree.setLayoutStyle(hierarchyPreselectionNode_, collapsed);
    }
    auto rowRect = tree.committedLayoutRect(*rowNode);
    if (!rowRect) {
        return Tina::Core::failure(std::move(rowRect.error()));
    }
    auto dockRect = tree.committedLayoutRect(leftDock_);
    if (!dockRect) {
        return Tina::Core::failure(std::move(dockRect.error()));
    }
    const float contentOriginX = dockRect->x + leftDockLayout_.padding.left;
    const float contentOriginY = dockRect->y + leftDockLayout_.padding.top;
    // The hover overlay is a sibling of the tree, so it does not inherit the
    // row clip. Never paint an overscan row across the search or Assets bar.
    const float top = (std::max)(rowRect->y, hierarchyTreeRect_.y);
    const float bottom = (std::min)(rowRect->bottom(), hierarchyTreeRect_.bottom());
    if (bottom <= top || rowRect->width <= 0.0F) {
        return tree.setLayoutStyle(hierarchyPreselectionNode_, collapsed);
    }
    UI::UILayoutStyle layout = hierarchyRenameLayout(
        UI::UIVisibility::Visible, rowRect->x - contentOriginX, top - contentOriginY,
        rowRect->width, bottom - top);
    return tree.setLayoutStyle(hierarchyPreselectionNode_, layout);
}

auto EditorWorkspaceState::projectAssetAtPosition(
    PrimaryWindowUITreeUpdater& tree, UI::UILogicalPoint position,
    UI::UINodeId pressedItem) const -> Core::Result<Core::AssetId>
{
    if (pressedItem == projectAssetList_ || !pointInRect(projectAssetListRect_, position)) {
        return Core::AssetId{};
    }
    auto metrics = tree.virtualGridViewMetrics(projectAssetList_);
    if (!metrics) return Core::failure(std::move(metrics.error()));
    const float x = position.x - projectAssetListRect_.x;
    const float y = position.y - projectAssetListRect_.y;
    if (x >= metrics->viewportSize.width || y >= metrics->viewportSize.height ||
        metrics->logicalColumnCount == 0U || metrics->itemWidth <= 0.0F) {
        return Core::AssetId{};
    }

    // Pick one candidate, splitting each gap in half so rounding at the
    // leading edge of a fractional-width card cannot select its neighbour.
    // The actual committed node and its half-open bounds decide the hit.
    const auto& style = projectAssetListStyle_;
    const auto column = static_cast<u32>((x + style.columnGap * 0.5F) /
                                         (metrics->itemWidth + style.columnGap));
    const auto row = static_cast<u64>((y + metrics->scrollOffset + style.rowGap * 0.5F) /
                                      (style.itemHeight + style.rowGap));
    if (column >= metrics->logicalColumnCount || row >= metrics->logicalRowCount) {
        return Core::AssetId{};
    }
    const u64 index = row * metrics->logicalColumnCount + column;
    if (index >= metrics->logicalItemCount) return Core::AssetId{};
    auto node = tree.virtualGridViewMaterializedItemNode(projectAssetList_, index);
    if (!node) return Core::failure(std::move(node.error()));
    if (!node->hasValue() || (pressedItem.hasValue() && pressedItem != *node)) {
        return Core::AssetId{};
    }
    auto rect = tree.committedLayoutRect(*node);
    if (!rect) return Core::failure(std::move(rect.error()));
    if (!pointInRect(*rect, position)) return Core::AssetId{};
    const auto* asset = projectAssets_.visibleItem(static_cast<Core::usize>(index));
    return asset ? asset->assetId : Core::AssetId{};
}

void EditorWorkspaceState::handleHierarchyPointerDown(
    UI::UIRoutedPointerEvent& event) noexcept
{
    const auto& input = event.input();
    const auto stableId = hierarchyStableIdAtPosition(input.position);
    hierarchyPreselectionStableId_ = stableId.value_or(0U);
    if (input.button != Tina::Platform::PointerButton::Primary || !hierarchyPreselectionStableId_) {
        hierarchyClick_.reset();
    }
    if (input.button == Tina::Platform::PointerButton::Secondary) {
        hierarchyContextStableId_ = stableId.value_or(0U);
        if (stableId.has_value() && *stableId != 0U) {
            pendingSelectionStableId_ = *stableId;
        } else {
            // The context menu belongs to a node, not to empty tree chrome.
            // Prevent the UI menu fallback from opening a disabled menu for
            // blank space below the last hierarchy row.
            event.preventDefaultAction();
            event.consumeInputTransition();
        }
        return;
    }
    if (input.button != Tina::Platform::PointerButton::Primary) {
        return;
    }
    hierarchyContextStableId_ = 0U;
    if (!stableId.has_value() || *stableId == 0U ||
        (hierarchyDragStableId_ != 0U && input.pointer != hierarchyDragPointer_)) {
        return;
    }
    // Let TreeView own the expand/collapse button. Repeated clicks there
    // must never arm the editor's double-click rename or drag gesture.
    if (const auto* row = hierarchyRow(*stableId); row && row->expandable && row->visibleIndex) {
        const auto& style = hierarchyTreeStyle_;
        const float top = hierarchyTreeRect_.y + static_cast<float>(*row->visibleIndex) * style.rowHeight -
                          hierarchyTreeMetrics_.scrollOffset;
        const UI::UILogicalRect disclosure{
            .x = hierarchyTreeRect_.x + hierarchyDisclosureInset(style, row->level),
            .y = top + (style.rowHeight - style.disclosureExtent) * 0.5F,
            .width = style.disclosureExtent,
            .height = style.disclosureExtent,
        };
        if (pointInRect(disclosure, input.position)) {
            hierarchyClick_.reset();
            return;
        }
    }
    hierarchyClick_.press(input, *stableId);
    hierarchyDragPointer_ = input.pointer;
    hierarchyDragStableId_ = *stableId;
    hierarchyDragStartPosition_ = input.position;
    hierarchyDragCurrentPosition_ = input.position;
    hierarchyDragActive_ = false;
    event.capturePointer();
}

void EditorWorkspaceState::handleHierarchyPointerMove(
    UI::UIRoutedPointerEvent& event) noexcept
{
    hierarchyPreselectionStableId_ =
        hierarchyStableIdAtPosition(event.input().position).value_or(0U);
    if (!hierarchyDragStableId_ || event.input().pointer != hierarchyDragPointer_) {
        return;
    }
    const auto& position = event.input().position;
    hierarchyDragCurrentPosition_ = position;
    if (!hierarchyDragActive_ && reachedDragThreshold(hierarchyDragStartPosition_, position)) {
        hierarchyDragActive_ = true;
        hierarchyClick_.reset();
    }
    if (hierarchyDragActive_) {
        hierarchyPublishedDrop_ = hierarchyDropRequestAtPosition(position);
        event.consumeInputTransition();
        event.preventDefaultAction();
    }
}

void EditorWorkspaceState::handleHierarchyPointerUp(
    UI::UIRoutedPointerEvent& event) noexcept
{
    hierarchyPreselectionStableId_ =
        hierarchyStableIdAtPosition(event.input().position).value_or(0U);
    if (!hierarchyDragStableId_ || event.input().pointer != hierarchyDragPointer_ ||
        event.input().button != Tina::Platform::PointerButton::Primary) {
        return;
    }
    if (hierarchyDragActive_) {
        if (hierarchyPublishedDrop_.has_value() &&
            hierarchyPublishedDrop_->sourceStableId == hierarchyDragStableId_ &&
            hierarchyPublishedDrop_->sourceStableId !=
                hierarchyPublishedDrop_->targetStableId) {
            pendingHierarchyDrop_ = *hierarchyPublishedDrop_;
        }
        event.consumeInputTransition();
        event.preventDefaultAction();
    } else if (hierarchyClick_.release(event.input(), hierarchyPreselectionStableId_)) {
        requestHierarchyRename(hierarchyDragStableId_);
    }
    event.releasePointerCapture();
    hierarchyDragStableId_ = 0;
    hierarchyDragActive_ = false;
    hierarchyDropIndicatorStableId_ = 0U;
    hierarchyPublishedDrop_.reset();
    hierarchyDropIndicatorIntent_ = HierarchyDropIntent::Reparent;
}

void EditorWorkspaceState::handleHierarchyPointerCancel(
    UI::UIRoutedPointerEvent& event) noexcept
{
    if (hierarchyDragStableId_ == 0U ||
        event.input().pointer != hierarchyDragPointer_) {
        return;
    }
    event.releasePointerCapture();
    event.consumeInputTransition();
    event.preventDefaultAction();
    hierarchyDragStableId_ = 0U;
    hierarchyDragActive_ = false;
    hierarchyPreselectionStableId_ = 0U;
    hierarchyDragCurrentPosition_ = {};
    hierarchyDropIndicatorStableId_ = 0U;
    hierarchyDropIndicatorIntent_ = HierarchyDropIntent::Reparent;
    hierarchyPublishedDrop_.reset();
    hierarchyClick_.reset();
}

void EditorWorkspaceState::routeProjectAssetPointer(
    UI::UIRoutedPointerEvent& event) noexcept
{
    using Button = Platform::PointerButton;
    using Kind = UI::UIRoutedPointerEventKind;
    const auto& input = event.input();
    ProjectAssetPointerSample sample{.input = input};
    if (input.kind == Kind::ButtonDown) {
        sample.pressedItem = event.targetNode();
        const bool onCard = sample.pressedItem != projectAssetList_;
        if (input.button == Button::Secondary) {
            // An action from an older menu must not run before this new hit
            // is resolved. Keyboard invocations still use the grid selection.
            projectAssetMenuTarget_.reset();
            if (!onCard) {
                event.preventDefaultAction();
                event.consumeInputTransition();
            }
        } else if (input.button == Button::Primary && onCard) {
            if (projectAssetCapture_ && input.pointer != projectAssetCapture_->pointer) return;
            projectAssetCapture_ = ProjectAssetPointerCapture{input.pointer, input.position};
            sample.pressedAt = Core::MonotonicNativeClock::now();
            event.capturePointer();
        }
    } else {
        if (!projectAssetCapture_ || input.pointer != projectAssetCapture_->pointer) return;
        if (input.kind == Kind::Move) {
            if (!projectAssetCapture_->dragging &&
                !reachedDragThreshold(projectAssetCapture_->start, input.position)) return;
            projectAssetCapture_->dragging = true;
            sample.dragging = true;
        } else {
            if (input.kind == Kind::ButtonUp && input.button != Button::Primary) return;
            sample.dragging = projectAssetCapture_->dragging;
            event.releasePointerCapture();
            projectAssetCapture_.reset();
        }
        if (sample.dragging || input.kind == Kind::PointerCancel) {
            event.preventDefaultAction();
            event.consumeInputTransition();
        }
    }

    // Input routing runs before updateUI. Only updateUI can read the layout
    // that was hit, so keep the transitions in order until then. Hover feedback
    // only needs the last drag position between button transitions.
    if (input.kind == Kind::Move && projectAssetPointerCount_ != 0U &&
        projectAssetPointerSamples_[projectAssetPointerCount_ - 1U].input.kind == Kind::Move) {
        projectAssetPointerSamples_[projectAssetPointerCount_ - 1U] = sample;
        return;
    }
    if (projectAssetPointerCount_ == projectAssetPointerSamples_.size()) {
        projectAssetPointerCount_ = 0;
        projectAssetClick_.reset();
        clearProjectAssetDrag();
        dismissProjectAssetMenu_ = true;
        return;
    }
    projectAssetPointerSamples_[projectAssetPointerCount_++] = sample;
}

Core::Status EditorWorkspaceState::processProjectAssetPointerInput(PrimaryWindowUITreeUpdater& tree)
{
    using Button = Platform::PointerButton;
    using Kind = UI::UIRoutedPointerEventKind;
    const auto count = std::exchange(projectAssetPointerCount_, 0U);
    for (const auto& sample : std::span(projectAssetPointerSamples_).first(count)) {
        const auto& input = sample.input;
        if (input.kind == Kind::ButtonDown) {
            if (input.button != Button::Primary) projectAssetClick_.reset();
            if (input.button != Button::Primary && input.button != Button::Secondary) continue;
            auto id = projectAssetAtPosition(tree, input.position, sample.pressedItem);
            if (!id) return Core::failure(std::move(id.error()));
            if (input.button == Button::Secondary) {
                pendingProjectAssetContextHit_ = *id;
                dismissProjectAssetMenu_ = !*id;
            } else if (*id) {
                projectAssetClick_.press(input, *id, sample.pressedAt);
                projectAssetDragAssetId_ = *id;
                // Keep the selected node's resource slot reachable for assignment.
                projectAssetPointerDownPreservedNodeInspector_ = sceneDocumentActive() &&
                    stableEntityIdForHierarchyItem(selectionKey_) != 0U;
                preserveNodeInspectorOnProjectAssetSelection_ = projectAssetPointerDownPreservedNodeInspector_;
            } else {
                projectAssetClick_.reset();
            }
        } else if (input.kind == Kind::PointerCancel) {
            projectAssetClick_.reset();
            preserveNodeInspectorOnProjectAssetSelection_ = false;
            clearProjectAssetDrag();
        } else if (input.kind == Kind::Move) {
            projectAssetClick_.reset();
            if (projectAssetDragAssetId_) updateProjectAssetDrag(input.position);
        } else if (projectAssetDragAssetId_) {
            if (sample.dragging) {
                finishProjectAssetDrag(input.position);
            } else {
                auto id = projectAssetAtPosition(tree, input.position);
                if (!id) return Core::failure(std::move(id.error()));
                if (projectAssetClick_.release(input, *id)) {
                    queueEditorCommand(EditorCommand::OpenSelectedProjectAsset, *id);
                }
            }
            if (!sample.dragging && projectAssetPointerDownPreservedNodeInspector_) {
                preserveNodeInspectorOnProjectAssetSelection_ = true;
                assetInspectorActive_ = false;
            } else if (!pendingProjectAssetDrop_) {
                preserveNodeInspectorOnProjectAssetSelection_ = false;
            }
            clearProjectAssetDrag();
        }
    }
    return Core::success();
}

void EditorWorkspaceState::updateProjectAssetDrag(UI::UILogicalPoint position)
{
    preserveNodeInspectorOnProjectAssetSelection_ = true;
    assetInspectorActive_ = false;
    const auto* draggedAsset =
        projectAssets_.inspectorSnapshot(projectAssetDragAssetId_);
    const bool compatibleSpriteAsset = draggedAsset != nullptr &&
        (draggedAsset->assetKind == Tina::AssetFormat::AssetKind::Sprite ||
         draggedAsset->assetKind == Tina::AssetFormat::AssetKind::Texture2D);
    const bool pointerOverSpriteResource = pointInRect(inspectorSpriteResourceRect_, position);
    projectAssetDragOverSpriteResource_ =
        pointerOverSpriteResource && compatibleSpriteAsset;
    const bool pointerOverViewport = pointInRect(viewportLogicalRect_, position);
    projectAssetDragOverViewport_ =
        workspaceMode_ == WorkspaceMode::World2D &&
        compatibleSpriteAsset && pointerOverViewport;
    hierarchyPreselectionStableId_ = 0U;
    if (compatibleSpriteAsset) {
        const u32 targetStableId = hierarchyStableIdAtPosition(position).value_or(0U);
        const EditorHierarchyRow* target = hierarchyRow(targetStableId);
        if (target != nullptr &&
            (target->kindName == "Sprite2D" ||
             target->kindName == "AnimatedSprite2D")) {
            hierarchyPreselectionStableId_ = targetStableId;
        }
    }
    if (projectAssetDragOverViewport_ && !projectAssetDragOverSpriteResource_) {
        authoringFeedback_ = "Drop to create a Sprite2D at the viewport position";
    } else if (projectAssetDragOverSpriteResource_) {
        authoringFeedback_ = "Drop to assign this resource in the Sprite Inspector";
    } else if (hierarchyPreselectionStableId_ != 0U) {
        authoringFeedback_ = "Drop to assign this resource to the Sprite node";
    } else if ((pointerOverViewport || pointerOverSpriteResource) && !compatibleSpriteAsset) {
        authoringFeedback_ = "This drop target requires a Sprite or Texture2D Project Asset";
    }
}

void EditorWorkspaceState::finishProjectAssetDrag(UI::UILogicalPoint position)
{
    if (pointInRect(inspectorSpriteResourceRect_, position)) {
        const u32 selectedStableId = stableEntityIdForHierarchyItem(selectionKey_);
        const auto* selectedRow = hierarchyRow(selectedStableId);
        if (selectedStableId != 0U && selectedRow != nullptr &&
            (selectedRow->kindName == "Sprite2D" || selectedRow->kindName == "AnimatedSprite2D")) {
            pendingProjectAssetDrop_ = ProjectAssetDropRequest{
                .assetId = projectAssetDragAssetId_,
                .target = ProjectAssetDropTarget::InspectorResourceSlot,
                .targetStableId = selectedStableId,
            };
        } else {
            authoringFeedback_ = "Resource drag cancelled: select a Sprite node before dropping";
        }
    } else if (workspaceMode_ == WorkspaceMode::World2D && pointInRect(viewportLogicalRect_, position)) {
        pendingProjectAssetDrop_ = ProjectAssetDropRequest{
            .assetId = projectAssetDragAssetId_,
            .target = ProjectAssetDropTarget::Viewport,
            .viewportPosition = position,
        };
    } else if (const auto target = hierarchyStableIdAtPosition(position); target.value_or(0U) != 0U) {
        pendingProjectAssetDrop_ = ProjectAssetDropRequest{
            .assetId = projectAssetDragAssetId_,
            .target = ProjectAssetDropTarget::HierarchyNode,
            .targetStableId = *target,
        };
    } else {
        authoringFeedback_ = "Resource drag cancelled: release over a Sprite node in Hierarchy";
    }
}

void EditorWorkspaceState::clearProjectAssetDrag() noexcept
{
    projectAssetDragAssetId_ = {};
    projectAssetDragOverSpriteResource_ = false;
    projectAssetDragOverViewport_ = false;
    hierarchyPreselectionStableId_ = 0U;
    projectAssetPointerDownPreservedNodeInspector_ = false;
}

} // namespace Tina::EditorApp::WorkspaceInternal
