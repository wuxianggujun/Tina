#include "EditorWorkspaceState.hpp"

#include <tina/asset_format/Fx2DPayload.hpp>
#include <tina/asset_format/SpriteAnimationClipPayload.hpp>
#include <tina/asset_format/TileMapChunkPayload.hpp>
#include <tina/asset_format/TileMapPayload.hpp>

#include <format>
#include <numeric>

namespace Tina::EditorApp::WorkspaceInternal {
namespace {

[[nodiscard]] bool containsAsciiInsensitive(std::string_view text,
                                             std::string_view needle) noexcept
{
    if (needle.empty() || needle.size() > text.size()) {
        return needle.empty();
    }
    for (Tina::Core::usize offset = 0;
         offset + needle.size() <= text.size(); ++offset) {
        bool matches = true;
        for (Tina::Core::usize index = 0; index < needle.size(); ++index) {
            const auto lower = [](char value) noexcept {
                return value >= 'A' && value <= 'Z'
                           ? static_cast<char>(value + ('a' - 'A'))
                           : value;
            };
            if (lower(text[offset + index]) != lower(needle[index])) {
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

[[nodiscard]] OutputFilter outputFilterFor(std::string_view feedback) noexcept
{
    for (const std::string_view word : {"failed", "rejected", "error", "invalid", "cannot"}) {
        if (containsAsciiInsensitive(feedback, word)) {
            return OutputFilter::Error;
        }
    }
    for (const std::string_view word : {"cancel", "unchanged", "preserved", "retry", "stop"}) {
        if (containsAsciiInsensitive(feedback, word)) {
            return OutputFilter::Warning;
        }
    }
    return OutputFilter::Info;
}

[[nodiscard]] bool outputFilterMatches(OutputFilter selected,
                                       OutputFilter message) noexcept
{
    return selected == OutputFilter::All || selected == message;
}

// DataGrid cells must be single-line. Only allocate a preview for messages
// that need one, once on insertion rather than on every scroll or resize.
[[nodiscard]] std::string outputRowPreview(std::string_view message)
{
    const bool shorten = message.size() > OutputMessagePreviewBytes;
    if (!shorten && message.find_first_of("\r\n") == std::string_view::npos) return {};

    auto end = message.size();
    if (shorten) {
        end = OutputMessagePreviewBytes - UI::UITextEllipsisUtf8.size();
        while (end != 0U && (static_cast<unsigned char>(message[end]) & 0xC0U) == 0x80U) --end;
    }
    std::string preview;
    preview.reserve(shorten ? OutputMessagePreviewBytes : end);
    preview.assign(message.substr(0, end));
    for (char& ch : preview) {
        if (ch == '\r' || ch == '\n') ch = ' ';
    }
    if (shorten) preview += UI::UITextEllipsisUtf8;
    return preview;
}

[[nodiscard]] std::string_view outputSeverityLabel(OutputFilter filter) noexcept
{
    switch (filter) {
    case OutputFilter::Info:
        return "[i] Info";
    case OutputFilter::Warning:
        return "[!] Warn";
    case OutputFilter::Error:
        return "[x] Error";
    case OutputFilter::All:
        break;
    }
    return "[i] Info";
}

[[nodiscard]] std::string_view outputContextFor(std::string_view feedback) noexcept
{
    if (containsAsciiInsensitive(feedback, "source import") ||
        containsAsciiInsensitive(feedback, "file drop") ||
        containsAsciiInsensitive(feedback, "dropped file") ||
        containsAsciiInsensitive(feedback, "image import")) {
        return "Source Import";
    }
    if (containsAsciiInsensitive(feedback, "catalog")) {
        return "Catalog";
    }
    if (containsAsciiInsensitive(feedback, "project asset") ||
        containsAsciiInsensitive(feedback, "resource drop") ||
        containsAsciiInsensitive(feedback, "asset inspector")) {
        return "Project Assets";
    }
    if (containsAsciiInsensitive(feedback, "animation") ||
        containsAsciiInsensitive(feedback, "clip") ||
        containsAsciiInsensitive(feedback, "notify")) {
        return "Animation";
    }
    if (containsAsciiInsensitive(feedback, "tile")) {
        return "TileMap";
    }
    if (containsAsciiInsensitive(feedback, "transform") ||
        containsAsciiInsensitive(feedback, "inspector")) {
        return "Inspector";
    }
    if (containsAsciiInsensitive(feedback, "viewport") ||
        containsAsciiInsensitive(feedback, "gizmo") ||
        containsAsciiInsensitive(feedback, "marquee")) {
        return "Viewport";
    }
    if (containsAsciiInsensitive(feedback, "hierarchy") ||
        containsAsciiInsensitive(feedback, "scene node") ||
        containsAsciiInsensitive(feedback, "scene item") ||
        containsAsciiInsensitive(feedback, "subtree") ||
        containsAsciiInsensitive(feedback, "sibling") ||
        containsAsciiInsensitive(feedback, "reparent") ||
        containsAsciiInsensitive(feedback, "rename")) {
        return "Hierarchy";
    }
    if (containsAsciiInsensitive(feedback, "document") ||
        containsAsciiInsensitive(feedback, "save") ||
        containsAsciiInsensitive(feedback, "prefab") ||
        containsAsciiInsensitive(feedback, "world2d") ||
        containsAsciiInsensitive(feedback, "world3d")) {
        return "Document";
    }
    return "Editor";
}

[[nodiscard]] bool outputContextTargetsDocument(std::string_view context) noexcept
{
    return context == "Animation" || context == "TileMap" ||
           context == "Inspector" || context == "Viewport" ||
           context == "Hierarchy" || context == "Document";
}

[[nodiscard]] bool outputContextTargetsSceneNode(std::string_view context) noexcept
{
    return context == "Inspector" || context == "Viewport" ||
           context == "Hierarchy";
}

} // namespace

auto EditorWorkspaceState::tilePaletteDataSource() const noexcept
    -> UI::UIVirtualGridViewDataSource
{
    return {.state = this,
            .itemCount = &EditorWorkspaceState::tilePaletteItemCount,
            .resolveItem = &EditorWorkspaceState::resolveTilePaletteItem};
}

auto EditorWorkspaceState::tilePaletteItemCount(const void* state) noexcept -> u64
{
    const auto* self = static_cast<const EditorWorkspaceState*>(state);
    return self != nullptr ? self->tilePaletteTileCount_ : 0U;
}

bool EditorWorkspaceState::resolveTilePaletteItem(
    const void* state, u64 logicalIndex,
    UI::UIVirtualGridViewItemDescriptor& output) noexcept
{
    const auto* self = static_cast<const EditorWorkspaceState*>(state);
    if (self == nullptr || logicalIndex >= self->tilePaletteTileCount_) {
        return false;
    }
    const auto& tile = self->tilePaletteTiles_[logicalIndex];
    output.key = static_cast<UI::UIVirtualGridViewItemKey>(tile.localId) + 1U;
    output.enabled = self->tileMapEditingContext();
    output.label = self->tilePaletteLabels_[logicalIndex];
    auto image = self->tilePaletteAtlas_;
    if (image.texture) {
        const auto pixel = [](float uv, u32 extent) noexcept {
            return static_cast<u32>(std::lround(static_cast<double>(uv) * extent));
        };
        const u32 x = pixel(tile.u0, image.texturePixelExtent.width);
        const u32 y = pixel(tile.v0, image.texturePixelExtent.height);
        const u32 right = pixel(tile.u1, image.texturePixelExtent.width);
        const u32 bottom = pixel(tile.v1, image.texturePixelExtent.height);
        if (right > x && bottom > y) {
            image.sourcePixels = {.x = x, .y = y, .width = right - x, .height = bottom - y};
            image.intrinsicLogicalSize = {static_cast<float>(right - x), static_cast<float>(bottom - y)};
            output.presentation.preview = image;
            output.presentation.sampling = UI::UIImageSampling::Nearest;
        }
    }
    output.presentation.secondaryLabel =
        (tile.materialFlags & Tina::AssetFormat::TilesetWire::MaterialSolid) != 0U
            ? "Solid" : "Tile";
    return true;
}

std::string EditorWorkspaceState::formatAuthoringFailure(
    std::string_view prefix, const Tina::Core::Error& error)
{
    std::string feedback{prefix};
    feedback += error.message;
    for (const auto& context : error.context) {
        feedback += " [";
        feedback += context.operation;
        if (!context.detail.empty()) {
            feedback += ": ";
            feedback += context.detail;
        }
        feedback += "]";
    }
    if (error.nativeCode.has_value()) {
        feedback += " (native=";
        feedback += std::to_string(*error.nativeCode);
        feedback += ")";
    }
    return feedback;
}

auto EditorWorkspaceState::reportAuthoringFailure(
    std::string_view prefix, const Tina::Core::Error& error) -> Tina::Core::Status{
    try {
        authoringFeedback_ = formatAuthoringFailure(prefix, error);
        return Tina::Core::success();
    } catch (const std::bad_alloc&) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::OutOfMemory,
            "Editor authoring failure feedback allocation failed");
    }
}

auto EditorWorkspaceState::outputGridDataSource() const noexcept
    -> UI::UIDataGridDataSource
{
    return UI::UIDataGridDataSource{
        .state = this,
        .rowCount = &EditorWorkspaceState::outputRowCount,
        .columnCount = &EditorWorkspaceState::outputColumnCount,
        .resolveRow = &EditorWorkspaceState::resolveOutputRow,
        .resolveColumn = &EditorWorkspaceState::resolveOutputColumn,
        .resolveCell = &EditorWorkspaceState::resolveOutputCell,
    };
}

auto EditorWorkspaceState::outputRowCount(const void* state) noexcept -> u64
{
    const auto* self = static_cast<const EditorWorkspaceState*>(state);
    return self != nullptr ? self->outputVisibleHistoryCount_ : 0U;
}

auto EditorWorkspaceState::outputColumnCount(const void* state) noexcept -> u32
{
    return state != nullptr ? OutputColumnCapacity : 0U;
}

auto EditorWorkspaceState::resolveOutputRow(
    const void* state, u64 logicalRow,
    UI::UIDataGridRowDescriptor& output) noexcept -> bool
{
    const auto* self = static_cast<const EditorWorkspaceState*>(state);
    if (self == nullptr || logicalRow >= self->outputVisibleHistoryCount_) {
        return false;
    }
    const u32 historyIndex = self->outputVisibleHistoryIndices_[logicalRow];
    if (historyIndex >= self->outputHistoryCount_) {
        return false;
    }
    output = UI::UIDataGridRowDescriptor{
        .key = self->outputHistory_[historyIndex].sequence,
        .enabled = true,
    };
    return output.key != UI::InvalidUIDataGridRowKey;
}

auto EditorWorkspaceState::resolveOutputColumn(
    const void* state, u32 logicalColumn,
    UI::UIDataGridColumnDescriptor& output) noexcept -> bool
{
    if (state == nullptr || logicalColumn >= OutputColumnCapacity) {
        return false;
    }
    if (logicalColumn == 0U) {
        output = UI::UIDataGridColumnDescriptor{
            .key = 1U,
            .header = "Level",
            .width = OutputSeverityColumnWidth,
        };
    } else if (logicalColumn == 1U) {
        output = UI::UIDataGridColumnDescriptor{
            .key = 2U,
            .header = "Context",
            .width = OutputContextColumnWidth,
        };
    } else {
        output = UI::UIDataGridColumnDescriptor{
            .key = 3U,
            .header = "Message",
            .width = OutputMessageColumnWidth,
        };
    }
    return true;
}

auto EditorWorkspaceState::resolveOutputCell(
    const void* state, u64 logicalRow, u32 logicalColumn,
    UI::UIDataGridCellDescriptor& output) noexcept -> bool
{
    const auto* self = static_cast<const EditorWorkspaceState*>(state);
    if (self == nullptr || logicalRow >= self->outputVisibleHistoryCount_ ||
        logicalColumn >= OutputColumnCapacity) {
        return false;
    }
    const u32 historyIndex = self->outputVisibleHistoryIndices_[logicalRow];
    if (historyIndex >= self->outputHistoryCount_) {
        return false;
    }
    const EditorOutputHistoryEntry& entry = self->outputHistory_[historyIndex];
    if (logicalColumn == 0U) {
        output.text = outputSeverityLabel(entry.filter);
    } else if (logicalColumn == 1U) {
        output.text = entry.context;
    } else {
        output.text = entry.rowPreview.empty() ? entry.message : entry.rowPreview;
    }
    return true;
}

auto EditorWorkspaceState::outputTargetAvailable(
    const EditorOutputHistoryEntry& entry) const noexcept -> bool
{
    if (entry.targetKind == EditorOutputTargetKind::Asset) {
        return entry.targetAssetId.hasValue() &&
               projectAssets_.inspectorSnapshot(entry.targetAssetId) != nullptr;
    }
    if (entry.targetKind == EditorOutputTargetKind::Document ||
        entry.targetKind == EditorOutputTargetKind::SceneNode) {
        return documentTabs_.find(entry.targetDocumentKey).has_value();
    }
    return false;
}

void EditorWorkspaceState::handleOutputPointer(
    UI::UIRoutedPointerEvent& event) noexcept
{
    const UI::UIPointerInputEvent& input = event.input();
    if (input.kind == UI::UIRoutedPointerEventKind::PointerCancel ||
        input.button != Tina::Platform::PointerButton::Primary ||
        outputGridRect_.width <= 0.0F || outputGridRect_.height <= 0.0F ||
        outputGridStyle_.rowHeight <= 0.0F ||
        input.position.x < outputGridRect_.x ||
        input.position.x >= outputGridRect_.right() ||
        input.position.y < outputGridRect_.y +
                               outputGridStyle_.columnHeaderHeight ||
        input.position.y >= outputGridRect_.bottom()) {
        outputClick_.reset();
        return;
    }
    const float contentY =
        input.position.y - outputGridRect_.y -
        outputGridStyle_.columnHeaderHeight + outputGridMetrics_.scrollOffset.y;
    if (!std::isfinite(contentY) || contentY < 0.0F) {
        outputClick_.reset();
        return;
    }
    const u64 logicalRow = static_cast<u64>(
        std::floor(contentY / outputGridStyle_.rowHeight));
    if (logicalRow >= outputVisibleHistoryCount_) {
        outputClick_.reset();
        return;
    }
    const u32 historyIndex = outputVisibleHistoryIndices_[logicalRow];
    if (historyIndex >= outputHistoryCount_) {
        outputClick_.reset();
        return;
    }
    const EditorOutputHistoryEntry& entry = outputHistory_[historyIndex];
    if (input.kind == UI::UIRoutedPointerEventKind::ButtonDown) {
        outputClick_.press(input, entry.sequence);
    } else if (outputClick_.release(input, entry.sequence) && outputTargetAvailable(entry)) {
        pendingOutputLocateSequence_ = entry.sequence;
    }
}

auto EditorWorkspaceState::processPendingOutputLocate(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    if (!pendingOutputLocateSequence_.has_value()) {
        return Tina::Core::success();
    }
    const u64 sequence = *pendingOutputLocateSequence_;
    pendingOutputLocateSequence_.reset();
    const EditorOutputHistoryEntry* target = nullptr;
    for (Tina::Core::usize index = 0U; index < outputHistoryCount_; ++index) {
        if (outputHistory_[index].sequence == sequence) {
            target = &outputHistory_[index];
            break;
        }
    }
    if (target == nullptr || !outputTargetAvailable(*target)) {
        authoringFeedback_ =
            "Output target is no longer available; no selection changed";
        return Tina::Core::success();
    }
    if (target->targetKind == EditorOutputTargetKind::Asset) {
        return revealProjectAsset(tree, target->targetAssetId, "Output target located in Project Assets");
    }

    const auto tabIndex = documentTabs_.find(target->targetDocumentKey);
    if (!tabIndex.has_value()) {
        authoringFeedback_ =
            "Output document target is no longer open; no selection changed";
        return Tina::Core::success();
    }
    if (playSessionActive() && *tabIndex != documentTabs_.activeIndex()) {
        authoringFeedback_ =
            "Stop the isolated play session before locating another document";
        return Tina::Core::success();
    }
    if (auto status = activateDocumentTab(tree, static_cast<u32>(*tabIndex));
        !status) {
        return status;
    }
    if (target->targetKind == EditorOutputTargetKind::SceneNode) {
        if (visibleHierarchyIndex(target->targetStableId).has_value()) {
            pendingSelectionStableId_ = target->targetStableId;
            authoringFeedback_ = "Output target located in the active document";
        } else {
            authoringFeedback_ =
                "Output document located, but its original scene object is unavailable";
        }
    } else {
        authoringFeedback_ = "Output target document activated";
    }
    return Tina::Core::success();
}

auto EditorWorkspaceState::refreshWorkspaceChrome(Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status{
    if (auto status = refreshViewportViewModeUi(tree); !status) {
        return status;
    }
    return refreshOutputAndStatusUi(tree);
}

auto EditorWorkspaceState::refreshOutputAndStatusUi(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    bool historyChanged = false;
    try {
        if (!authoringFeedback_.empty() &&
            authoringFeedback_ != outputHistoryObservedFeedback_) {
            if (outputHistoryCount_ == EditorOutputHistoryCapacity) {
                for (Tina::Core::usize index = 1U;
                     index < outputHistoryCount_; ++index) {
                    outputHistory_[index - 1U] = std::move(outputHistory_[index]);
                }
                --outputHistoryCount_;
            }
            EditorOutputHistoryEntry& entry =
                outputHistory_[outputHistoryCount_];
            entry = EditorOutputHistoryEntry{};
            entry.sequence = outputNextSequence_++;
            entry.filter = outputFilterFor(authoringFeedback_);
            entry.context.assign(outputContextFor(authoringFeedback_));
            entry.message = authoringFeedback_;
            entry.rowPreview = outputRowPreview(entry.message);
            if (entry.context == "Project Assets") {
                if (const auto assetId = projectAssets_.selectedAssetId();
                    assetId.has_value()) {
                    entry.targetKind = EditorOutputTargetKind::Asset;
                    entry.targetAssetId = *assetId;
                }
            } else if (outputContextTargetsDocument(entry.context)) {
                if (const auto* activeTab = documentTabs_.activeTab();
                    activeTab != nullptr) {
                    entry.targetKind = EditorOutputTargetKind::Document;
                    entry.targetDocumentKey = activeTab->key;
                    const u32 stableId =
                        stableEntityIdForHierarchyItem(selectionKey_);
                    if (stableId != 0U &&
                        outputContextTargetsSceneNode(entry.context)) {
                        entry.targetKind = EditorOutputTargetKind::SceneNode;
                        entry.targetStableId = stableId;
                    }
                }
            }
            ++outputHistoryCount_;
            outputHistoryObservedFeedback_ = authoringFeedback_;
            historyChanged = true;
        }
    } catch (const std::bad_alloc&) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::OutOfMemory,
            "Editor Output history allocation failed");
    }

    outputGridRefreshPending_ = outputGridRefreshPending_ || historyChanged;
    if (outputGridRefreshPending_) {
        if (auto status = refreshOutputGrid(tree); !status) {
            return status;
        }
        outputGridRefreshPending_ = false;
    }

    // Selection and geometry can change without a new message or filter.
    auto selection = tree.dataGridSelection(outputGrid_);
    if (!selection) {
        return Tina::Core::failure(std::move(selection.error()));
    }
    const EditorOutputHistoryEntry* selectedEntry = nullptr;
    if (selection->hasValue() && selection->logicalRow < outputVisibleHistoryCount_) {
        selectedEntry = &outputHistory_[outputVisibleHistoryIndices_[selection->logicalRow]];
        outputSelectedSequence_ = selectedEntry->sequence;
    } else {
        outputSelectedSequence_.reset();
    }
    auto outputGridRect = tree.committedLayoutRect(outputGrid_);
    if (!outputGridRect) {
        return Tina::Core::failure(std::move(outputGridRect.error()));
    }
    outputGridRect_ = *outputGridRect;
    auto outputGridMetrics = tree.dataGridMetrics(outputGrid_);
    if (!outputGridMetrics) {
        return Tina::Core::failure(std::move(outputGridMetrics.error()));
    }
    outputGridMetrics_ = *outputGridMetrics;
    if (auto status = refreshOutputDetails(tree, selectedEntry); !status) {
        return status;
    }
    return refreshStatusBar(tree);
}

auto EditorWorkspaceState::refreshOutputGrid(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    outputVisibleHistoryCount_ = 0U;
    std::array<u32, 4> counts{};
    u64 selectedRow = 0U;
    for (Tina::Core::usize reverse = outputHistoryCount_; reverse != 0U;
         --reverse) {
        const u32 historyIndex = static_cast<u32>(reverse - 1U);
        const auto& entry = outputHistory_[historyIndex];
        ++counts[0];
        const auto filterIndex = static_cast<Tina::Core::usize>(entry.filter);
        if (filterIndex != 0U && filterIndex < counts.size()) {
            ++counts[filterIndex];
        }
        if (outputFilterMatches(outputFilter_, entry.filter)) {
            if (outputSelectedSequence_ == entry.sequence) {
                selectedRow = outputVisibleHistoryCount_;
            }
            outputVisibleHistoryIndices_[outputVisibleHistoryCount_++] =
                historyIndex;
        }
    }
    const std::array<std::string_view, 4> labels{"All", "Info", "Warn", "Error"};
    for (u32 index = 0; index < outputFilterButtons_.size(); ++index) {
        std::string label{labels[index]};
        label += " ";
        label += std::to_string(counts[index]);
        if (auto status = tree.setText(outputFilterButtons_[index], label); !status) {
            return status;
        }
        if (auto status = tree.setRadioButtonSelected(
                outputFilterButtons_[index],
                static_cast<OutputFilter>(index) == outputFilter_);
            !status) {
            return status;
        }
    }
    // Rebinding already invalidates layout and clears selection and scroll.
    if (auto status = tree.setDataGridDataSource(outputGrid_, outputGridDataSource()); !status) {
        return status;
    }
    if (outputVisibleHistoryCount_ != 0U) {
        if (auto status = tree.setDataGridSelectedCell(outputGrid_, selectedRow, 0U); !status) {
            return status;
        }
    }
    std::string outputSummary = outputHistoryCount_ == 0U
                                    ? "Output is clear"
                                    : std::to_string(outputHistoryCount_) +
                                          " messages | Showing " +
                                          std::to_string(outputVisibleHistoryCount_);
    if (auto status = tree.setText(outputSummary_, outputSummary);
        !status) {
        return status;
    }
    return tree.setEnabled(outputClearButton_, outputHistoryCount_ != 0U);
}

auto EditorWorkspaceState::refreshOutputDetails(
    Tina::PrimaryWindowUITreeUpdater& tree,
    const EditorOutputHistoryEntry* selectedEntry) -> Tina::Core::Status
{
    if (auto status = tree.setEnabled(outputDetailsToggleButton_,
                                      selectedEntry != nullptr);
        !status) {
        return status;
    }
    if (auto status = tree.setText(
            outputDetailsToggleButton_,
            outputDetailsExpanded_ ? "Hide" : "Details");
        !status) {
        return status;
    }
    if (auto status = tree.setEnabled(
            outputLocateButton_,
            selectedEntry != nullptr && outputTargetAvailable(*selectedEntry));
        !status) {
        return status;
    }
    UI::UILayoutStyle detailsLayout = outputDetailsLayout_;
    detailsLayout.visibility = selectedEntry != nullptr && outputDetailsExpanded_
                                   ? UI::UIVisibility::Visible
                                   : UI::UIVisibility::Collapsed;
    if (auto status = tree.setLayoutStyle(outputDetails_, detailsLayout); !status) {
        return status;
    }
    if (selectedEntry != nullptr && outputDetailsExpanded_ &&
        outputDetailsSequence_ != selectedEntry->sequence) {
        std::string details{outputSeverityLabel(selectedEntry->filter)};
        details += " | ";
        details += selectedEntry->context;
        details += " | #";
        details += std::to_string(selectedEntry->sequence);
        details += "\n";
        details += selectedEntry->message;
        if (selectedEntry->targetKind == EditorOutputTargetKind::Asset) {
            const auto targetText = selectedEntry->targetAssetId.canonicalText();
            details += "\nTarget AssetId: ";
            details.append(targetText.data(), targetText.size());
        } else if (selectedEntry->targetKind ==
                   EditorOutputTargetKind::SceneNode) {
            details += "\nTarget stable ID: ";
            details += std::to_string(selectedEntry->targetStableId);
        } else if (selectedEntry->targetKind ==
                   EditorOutputTargetKind::Document) {
            details += "\nTarget: document";
        }
        if (auto status = tree.setText(outputDetails_, details); !status) {
            return status;
        }
        outputDetailsSequence_ = selectedEntry->sequence;
    }
    return Tina::Core::success();
}

auto EditorWorkspaceState::refreshStatusBar(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    using ImportState = Tina::EditorApp::Detail::EditorSourceImportServiceState;
    using ImportPhase = Tina::EditorApp::Detail::EditorSourceImportPhase;
    const auto importState = sourceImportState();
    std::string_view taskText{};
    if (temporaryProjectCopy_.valid()) {
        taskText = "Project: saving";
    } else if (sourceImportCleanup_.valid()) {
        taskText = "Import: finishing";
    } else if (sourceImportPublication_.valid()) {
        taskText = "Import: saving";
    } else if (sourceImportWorkerActive()) {
        switch (sourceImportPhase()) {
        case ImportPhase::Preparing:
            taskText = "Import: preparing";
            break;
        case ImportPhase::Copying:
            taskText = "Import: copying";
            break;
        case ImportPhase::Cooking:
            taskText = "Import: cooking";
            break;
        case ImportPhase::Cancelling:
            taskText = "Import: cancelling";
            break;
        case ImportPhase::Idle:
        case ImportPhase::ReadyToCommit:
        case ImportPhase::Failed:
            taskText = "Import: running";
            break;
        }
    } else if (sourceImportPublishPending_) {
        taskText = "Import: retrying save";
    } else if (importState == ImportState::Ready) {
        taskText = sourceImportDirtyGateReported_ ? "Import waiting for unsaved edits" : "Import: ready to commit";
    } else if (sourceImportLastFailed_) {
        taskText = "Import: failed";
    } else if (sourceImportStartPending_ || retrySourceImportPending_ ||
               !pendingSourceImportFiles_.pathsUtf8.empty()) {
        taskText = "Import: queued";
    }
    if (taskText != publishedTaskText_) {
        if (auto status = tree.setText(statusTask_, taskText); !status) {
            return status;
        }
        publishedTaskText_ = taskText;
    }
    // Compare at display precision. The Performance panel keeps the raw sample.
    if (statusFrameMetricValid_ && statusActivity_.hasValue()) {
        const std::pair metrics{std::round(statusFrameMetricFps_),
                                std::floor(statusFrameMetricMilliseconds_ * 10.0) / 10.0};
        if (publishedFrameMetrics_ != metrics) {
            const auto text = std::format("{:.0f} FPS  |  {:.1f} ms", metrics.first, metrics.second);
            if (auto status = tree.setText(statusActivity_, text); !status) return status;
            publishedFrameMetrics_ = metrics;
        }
    }
    std::string_view catalogText;
    if (sourceImportPublication_.valid()) {
        catalogText = "Catalog: saving";
    } else if (sourceImportPublishPending_) {
        catalogText = "Catalog: live, unsaved";
    } else if (catalogRefreshPending_) {
        catalogText = "Catalog: updating";
    } else if (sourceImportLastFailed_) {
        catalogText = "Catalog: previous preserved";
    } else if (assetResources_.projectCatalogConfigured) {
        catalogText = "Catalog ready";
    }
    if (catalogText != publishedCatalogText_) {
        if (auto status = tree.setText(statusCatalog_, catalogText); !status) {
            return status;
        }
        publishedCatalogText_ = catalogText;
    }
    return Tina::Core::success();
}

auto EditorWorkspaceState::refreshPerformancePanelUi(
    Tina::UIUpdateContext& context, Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
try {
    if (bottomPanel_ != BottomPanelKind::Performance || !performanceRefreshPending_) {
        return Tina::Core::success();
    }
    const auto ui = context.primaryWindowUIStatistics();
    if (!ui) { return Tina::Core::failure(ui.error()); }
    const auto memory = queryEditorProcessMemory();
    const auto render = device_ ? device_->statistics() : Tina::Render::RenderStatistics{};
    const auto& scene = render.lastPrimaryScene;
    const auto backend = render.backend.value_or(Tina::Render::RenderBackendSample{});
    const auto toMib = [](u64 bytes) { return static_cast<double>(bytes) / 1048576.0; };
    const auto mib = [&](std::optional<u64> bytes) {
        return bytes ? std::format("{:.2f} MiB", toMib(*bytes)) : std::string{"n/a"};
    };
    const auto ms = [](std::optional<double> value) {
        return value ? std::format("{:.2f} ms", *value) : std::string{"n/a"};
    };
    std::string audioLine = "Audio inactive";
    if (audioPreviewEngine_) {
        if (auto audio = audioPreviewEngine_->stats(); audio) {
            audioLine = std::format("Voices {}   Streams {}/{}   PCM {} KiB   Miss {}",
                audio->liveVoices, audio->streamingVoices, audio->streamSlotCapacity,
                audio->streamStorageBytes / 1024U, audio->streamUnderrunFrames);
        }
    }
    std::string assetLine = "No asset catalog";
    std::string cookedLine = "Cooked n/a   Peak n/a";
    if (const auto& assets = assetResources_.system) {
        assetLine = std::format("Assets {} pending   {} in flight", assets->pendingCount(), assets->inFlightCount());
        const auto& store = assets->store();
        cookedLine = std::format("Cooked {}   Peak {}", mib(store.residentCookedFileBytes()),
                                 mib(store.peakResidentCookedFileBytes()));
    }
    using Tina::Core::usize;
    constexpr double referenceMilliseconds = 1000.0 / 60.0;
    constexpr usize maxBars = 60;
    std::array<UI::UICanvasCommand, maxBars + 1> commands{};
    usize commandCount = 0;
    std::string averageLine = "Frame average n/a   P95 n/a";
    std::string tailLine = "P99 n/a   Max n/a";
    std::string slowLine = "Frames over 16.67 ms n/a";
    if (const auto count = performanceFrameCount_; count != 0) {
        const auto first = (performanceFrameWriteIndex_ + PerformanceHistoryCapacity - count) %
            PerformanceHistoryCapacity;
        const auto frame = [&](usize offset) {
            return performanceFrameMilliseconds_[(first + offset) % PerformanceHistoryCapacity];
        };
        std::array<double, PerformanceHistoryCapacity> sorted{};
        for (usize index = 0; index < count; ++index) { sorted[index] = frame(index); }
        const auto end = sorted.begin() + static_cast<Tina::Core::isize>(count);
        std::sort(sorted.begin(), end);
        const auto percentile = [&](usize percent) { return sorted[(count * percent + 99U) / 100U - 1U]; };
        const auto average = std::accumulate(sorted.begin(), end, 0.0) / static_cast<double>(count);
        const auto p99 = percentile(99U);
        const auto slow = end - std::upper_bound(sorted.begin(), end, referenceMilliseconds);
        averageLine = std::format("Frame average {}   P95 {}", ms(average), ms(percentile(95U)));
        tailLine = std::format("P99 {}   Max {}", ms(p99), ms(sorted[count - 1U]));
        slowLine = std::format("Frames over 16.67 ms {}/{}", slow, count);

        const auto scale = std::max(2.0 * referenceMilliseconds, p99);
        const auto heightFor = [&](double milliseconds) {
            return static_cast<float>(std::min(milliseconds / scale, 1.0)) * PerformanceGraphHeight;
        };
        constexpr float barPitch = PerformanceGraphWidth / static_cast<float>(maxBars);
        const auto bars = std::min(count, maxBars);
        for (usize bar = 0; bar < bars; ++bar) {
            double peak = 0.0;
            for (usize index = bar * count / bars; index < (bar + 1U) * count / bars; ++index) {
                peak = std::max(peak, frame(index));
            }
            const float height = std::max(1.0F, heightFor(peak));
            commands[commandCount++] = UI::UICanvasCommand{
                .bounds = {static_cast<float>(bar + maxBars - bars) * barPitch,
                           PerformanceGraphHeight - height, barPitch - 1.0F, height},
                .color = peak > referenceMilliseconds ? UI::UIStraightSrgba8Color{235, 156, 85, 255}
                    : UI::UIStraightSrgba8Color{86, 173, 226, 255},
            };
        }
        commands[commandCount++] = UI::UICanvasCommand{
            .bounds = {0.0F, PerformanceGraphHeight - heightFor(referenceMilliseconds), PerformanceGraphWidth, 1.0F},
            .color = {200, 210, 220, 180},
        };
    }
    const auto& budget = render.geometryBudget;
    const auto drawPeak = backend.peakRequestedDrawComputeCalls;
    const auto drawLimit = backend.drawComputeCallLimit;
    std::array lines{
        statusFrameMetricValid_ ? std::format("{:.0f} FPS   {:.2f} ms/frame", statusFrameMetricFps_,
                                               statusFrameMetricMilliseconds_) : "Waiting for frames",
        std::format("CPU submit {}   GPU {}", ms(backend.cpuSubmitMilliseconds), ms(backend.gpuMilliseconds)),
        std::format("CPU frame {}   Upload {}", ms(backend.cpuFrameMilliseconds),
                    render.frameTiming ? ms(render.frameTiming->uploadMilliseconds) : "n/a"),
        render.frameTiming ? std::format("Submit {:.2f}   Present {:.2f} ms", render.frameTiming->submitMilliseconds,
                                         render.frameTiming->presentMilliseconds) : "Submit / present n/a",
        std::format("Wait render {}   submit {}", ms(backend.waitForRenderMilliseconds),
                    ms(backend.waitForSubmitMilliseconds)),
        std::move(averageLine), std::move(tailLine), std::move(slowLine),
        render.backend ? std::format("Draw {}   Compute {}", backend.drawCalls, backend.computeCalls)
                       : "Draw n/a   Compute n/a",
        drawPeak ? std::format("Draw+compute peak {}", *drawPeak) : "Draw+compute peak n/a",
        drawLimit ? std::format("Submit limit {}{}", *drawLimit,
            drawPeak && *drawPeak > *drawLimit ? " (exceeded)" : "") : "Submit limit n/a",
        std::format("2D batches {}   Switches {}", render.lastSpriteBatches, render.lastSpriteTextureSwitches),
        std::format("Sprites {} visible   {} culled", scene.visibleSpriteCount, scene.culledSpriteCount),
        std::format("Meshes {} visible   {} culled", scene.visibleMesh3DCount + scene.visibleSkinnedMesh3DCount,
                    scene.culledMesh3DCount + scene.culledSkinnedMesh3DCount),
        std::format("Shadow only {}   Static batches {}", scene.shadowOnlyMesh3DCount +
                    scene.shadowOnlySkinnedMesh3DCount, scene.mesh3DBatchCount),
        memory.sampled ? std::format("Working set {}   Private {}", mib(memory.workingSetBytes),
                                     mib(memory.privateBytes)) : "Process memory n/a",
        std::format("GPU {}   Budget {}", mib(backend.gpuBytes), mib(backend.gpuBudgetBytes)),
        std::format("GPU peak {}   Reusable {}", mib(render.peakGpuBytes), mib(backend.reusableBytes)),
        std::format("Textures {}   Targets {}", mib(backend.textureBytes), mib(backend.renderTargetBytes)),
        std::format("Buffers {}", mib(backend.bufferBytes)),
        std::format("Live textures {}   Meshes {}", mib(render.liveTextureBytes), mib(render.liveMeshBytes)),
        std::format("Retiring textures {}   Meshes {}", mib(render.retiringTextureBytes), mib(render.retiringMeshBytes)),
        std::format("Payload {}   Peak {}", mib(render.trackedPayloadBytes()), mib(render.peakTrackedPayloadBytes)),
        std::format("GPU {} retiring   {} completed", render.pendingGpuRetirements, render.completedGpuRetirements),
        std::format("Texture uploads {}", mib(render.uploadedTextureBytes)),
        std::format("Scene {} (+{})", mib(scene.reservedItemBytes), scene.itemStorageGrowths),
        std::format("UI {} nodes   Text {:.1f} KiB", ui->liveNodeCount, static_cast<double>(ui->textByteUsed) / 1024.0),
        std::move(audioLine), std::move(assetLine), std::move(cookedLine),
        std::format("Revision {}   Cook {} B", activeDocumentRevision(), activeDocumentCanonicalByteCount()),
        workspaceMode_ == WorkspaceMode::World2D
            ? std::format("Resolved {} sprites   {} tiles", previewResolvedSpriteCount_, counters_.tileMapEmittedSprites)
            : std::format("Resolved {} meshes", previewResolvedMeshCount_),
        budget ? std::format("Geometry check #{}", budget->lastCheckedFrameIndex) : "Geometry check n/a",
        budget ? std::format("VB req {:.2f}/{:.2f} MiB", toMib(budget->requestedVertexBytes),
                             toMib(budget->vertexLimitBytes)) : "VB req n/a",
        budget ? std::format("IB req {:.2f}/{:.2f} MiB", toMib(budget->requestedIndexBytes),
                             toMib(budget->indexLimitBytes)) : "IB req n/a",
        budget ? std::format("Peak VB/IB {:.2f}/{:.2f} MiB", toMib(budget->peakRequestedVertexBytes),
                             toMib(budget->peakRequestedIndexBytes)) : "Peak VB/IB n/a",
        budget ? std::format("Reject limit {}   backend {}", budget->rejectedByLimit, budget->rejectedByBackend)
               : "Reject limit / backend n/a",
        std::format("Used VB {}   IB {}", mib(backend.transientVertexUsedBytes), mib(backend.transientIndexUsedBytes))};
    static_assert(lines.size() == PerformanceReadoutCount);
    if (auto status = tree.setCanvasCommands(performanceGraph_, {commands.data(), commandCount}); !status) {
        return status;
    }
    for (Tina::Core::usize index = 0; index < lines.size(); ++index) {
        if (lines[index] == performancePublishedText_[index]) { continue; }
        if (auto status = tree.setText(performanceReadouts_[index], lines[index]); !status) { return status; }
        performancePublishedText_[index] = std::move(lines[index]);
    }
    performanceRefreshPending_ = false;
    return Tina::Core::success();
} catch (const std::bad_alloc&) {
    return Tina::Core::failure(Tina::Core::CoreErrorCode::OutOfMemory, "Performance panel allocation failed");
}

auto EditorWorkspaceState::refreshInspectorGridLayout(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    if (inspectorTransformGridWorkspace_ == workspaceMode_) {
        return Tina::Core::success();
    }
    for (Tina::Core::usize index = 0;
         index < inspectorTransformValueGrids_.size(); ++index) {
        auto& grid = inspectorTransformValueGrids_[index];
        if (workspaceMode_ == WorkspaceMode::World3D) {
            grid.layout.gridContainer.columns = UI::UIGridTrackList::Of({
                UI::UIGridTrack::Fr(), UI::UIGridTrack::Fr(),
                UI::UIGridTrack::Fr(),
            });
        } else if (index == 1U) {
            grid.layout.gridContainer.columns =
                UI::UIGridTrackList::Of({UI::UIGridTrack::Fr()});
        } else {
            grid.layout.gridContainer.columns = UI::UIGridTrackList::Of(
                {UI::UIGridTrack::Fr(), UI::UIGridTrack::Fr()});
        }
        if (auto status = tree.setLayoutStyle(grid.root, grid.layout); !status) {
            return status;
        }
    }
    inspectorTransformGridWorkspace_ = workspaceMode_;
    return Tina::Core::success();
}

auto EditorWorkspaceState::refreshWorkspacePanelsUi(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    // Persist the requested fraction, never the minimum-size clamp applied
    // during layout. A narrow window must not rewrite a wider arrangement.
    const auto remember = [&tree](UI::UINodeId split, float& saved) -> Core::Status {
        auto fraction = tree.splitViewFraction(split);
        if (!fraction) return Core::failure(std::move(fraction.error()));
        saved = *fraction;
        return Core::success();
    };
    if (pendingLayoutReset_) {
        leftDockVisibleFraction_ = LeftDockInitialFraction;
        inspectorVisibleFraction_ = MainCenterInitialFraction;
        bottomPanelVisibleFraction_ = ViewportInitialFraction;
        pendingBottomPanelOpen_ = BottomPanelKind::None;
        pendingLayoutDebuggerOpen_ = false;
        pendingLayoutDebuggerToggle_ = layoutDebuggerVisible_;
    } else if (bottomPanel_ != BottomPanelKind::None) {
        if (auto status = remember(bottomPanelSplitView_, bottomPanelVisibleFraction_); !status) return status;
    }
    for (const auto panel : {WorkspacePanelKind::LeftDock, WorkspacePanelKind::Inspector}) {
        const bool isLeftDock = panel == WorkspacePanelKind::LeftDock;
        bool& visible = isLeftDock ? leftDockVisible_ : inspectorVisible_;
        float& visibleFraction = isLeftDock ? leftDockVisibleFraction_
                                            : inspectorVisibleFraction_;
        const UI::UINodeId splitView = isLeftDock ? leftDockSplitView_
                                                   : inspectorSplitView_;
        if (!pendingLayoutReset_) {
            if (visible) {
                if (auto status = remember(splitView, visibleFraction); !status) return status;
            }
            if (pendingWorkspacePanelToggle_ != panel) continue;
        }
        const UI::UINodeId dock = isLeftDock ? leftDock_ : inspectorDock_;
        const UI::UINodeId splitter = isLeftDock ? leftDockSplitter_
                                                  : inspectorSplitter_;
        UI::UILayoutStyle dockLayout = isLeftDock ? leftDockLayout_
                                                   : inspectorDockLayout_;
        UI::UILayoutStyle splitterLayout = isLeftDock
                                                ? leftDockSplitterLayout_
                                                : inspectorSplitterLayout_;
        const bool nextVisible = pendingLayoutReset_ || !visible;

        dockLayout.visibility = nextVisible ? UI::UIVisibility::Visible
                                            : UI::UIVisibility::Collapsed;
        splitterLayout.visibility = nextVisible ? UI::UIVisibility::Visible
                                                : UI::UIVisibility::Collapsed;
        if (auto status = tree.setLayoutStyle(dock, dockLayout); !status) {
            return status;
        }
        if (auto status = tree.setLayoutStyle(splitter, splitterLayout); !status) {
            return status;
        }
        const float collapsedFraction = isLeftDock ? 0.0F : 1.0F;
        if (auto status = tree.setSplitViewFraction(
                splitView, nextVisible ? visibleFraction : collapsedFraction);
            !status) {
            return status;
        }
        if (auto status = tree.setMenuItemChecked(
                viewPanelMenuItems_[isLeftDock ? 0U : 1U], nextVisible);
            !status) {
            return status;
        }

        if (isLeftDock) {
            leftDockLayout_ = dockLayout;
            leftDockSplitterLayout_ = splitterLayout;
        } else {
            inspectorDockLayout_ = dockLayout;
            inspectorSplitterLayout_ = splitterLayout;
        }
        visible = nextVisible;
    }
    pendingWorkspacePanelToggle_.reset();
    pendingLayoutReset_ = false;

    if (pendingBottomPanelOpen_.has_value() ||
        pendingBottomPanelToggle_.has_value()) {
        const bool explicitOpen = pendingBottomPanelOpen_.has_value();
        const BottomPanelKind requested = explicitOpen
                                              ? *pendingBottomPanelOpen_
                                              : *pendingBottomPanelToggle_;
        const BottomPanelKind next = explicitOpen
                                         ? requested
                                         : (requested == bottomPanel_
                                                ? BottomPanelKind::None
                                                : requested);
        const bool panelVisible = next != BottomPanelKind::None;

        UI::UILayoutStyle splitterLayout = bottomPanelSplitterLayout_;
        splitterLayout.visibility = panelVisible ? UI::UIVisibility::Visible
                                                 : UI::UIVisibility::Collapsed;
        UI::UILayoutStyle hostLayout = bottomPanelHostLayout_;
        hostLayout.visibility = panelVisible ? UI::UIVisibility::Visible
                                             : UI::UIVisibility::Collapsed;
        UI::UILayoutStyle animationLayout = animationPanelLayout_;
        animationLayout.visibility = next == BottomPanelKind::Animation
                                         ? UI::UIVisibility::Visible
                                         : UI::UIVisibility::Collapsed;
        UI::UILayoutStyle outputLayout = outputPanelLayout_;
        outputLayout.visibility = next == BottomPanelKind::Output
                                      ? UI::UIVisibility::Visible
                                      : UI::UIVisibility::Collapsed;
        UI::UILayoutStyle historyLayout = historyPanelLayout_;
        historyLayout.visibility = next == BottomPanelKind::History
                                       ? UI::UIVisibility::Visible
                                       : UI::UIVisibility::Collapsed;
        if (auto status = tree.setLayoutStyle(
                bottomPanelSplitter_, splitterLayout);
            !status) {
            return status;
        }
        if (auto status = tree.setLayoutStyle(bottomPanelHost_, hostLayout);
            !status) {
            return status;
        }
        if (auto status = tree.setLayoutStyle(animationPanel_, animationLayout);
            !status) {
            return status;
        }
        if (auto status = tree.setLayoutStyle(outputPanel_, outputLayout);
            !status) {
            return status;
        }
        if (auto status = tree.setLayoutStyle(historyPanel_, historyLayout);
            !status) {
            return status;
        }
        auto performanceLayout = performancePanelLayout_;
        performanceLayout.visibility = next == BottomPanelKind::Performance
            ? UI::UIVisibility::Visible : UI::UIVisibility::Collapsed;
        if (auto status = tree.setLayoutStyle(performancePanel_, performanceLayout); !status) { return status; }
        if (auto status = tree.setSplitViewFraction(
                bottomPanelSplitView_,
                panelVisible ? bottomPanelVisibleFraction_ : 1.0F);
            !status) {
            return status;
        }
        for (u32 index = 0; index < bottomPanelButtons_.size(); ++index) {
            if (auto status = tree.setRadioButtonSelected(
                    bottomPanelButtons_[index], next == BottomPanels[index]);
                !status) {
                return status;
            }
        }
        if (auto status = tree.setMenuItemChecked(
                viewLayoutDebuggerMenuItem_, layoutDebuggerVisible_);
            !status) {
            return status;
        }
        bottomPanelSplitterLayout_ = splitterLayout;
        bottomPanelHostLayout_ = hostLayout;
        animationPanelLayout_ = animationLayout;
        outputPanelLayout_ = outputLayout;
        historyPanelLayout_ = historyLayout;
        performancePanelLayout_ = performanceLayout;
        performanceRefreshPending_ = true;
        bottomPanel_ = next;
        pendingBottomPanelOpen_.reset();
        pendingBottomPanelToggle_.reset();
    }

    if (pendingLayoutDebuggerOpen_ || pendingLayoutDebuggerToggle_) {
        const bool nextVisible = pendingLayoutDebuggerOpen_
            ? true
            : !layoutDebuggerVisible_;
        UI::UILayoutStyle layoutDebugLayout = layoutDebugPanelLayout_;
        layoutDebugLayout.visibility = nextVisible
            ? UI::UIVisibility::Visible
            : UI::UIVisibility::Collapsed;
        if (auto status = tree.setLayoutStyle(layoutDebugPanel_, layoutDebugLayout);
            !status) {
            return status;
        }
        layoutDebugPanelLayout_ = layoutDebugLayout;
        if (auto status = tree.setRadioButtonSelected(
                layoutDebugStatusButton_, nextVisible); !status) {
            return status;
        }
        if (auto status = tree.setMenuItemChecked(
                viewLayoutDebuggerMenuItem_, nextVisible); !status) {
            return status;
        }
        layoutDebuggerVisible_ = nextVisible;
        if (!nextVisible) {
            layoutDebugPickArmed_ = false;
            pendingLayoutDebugPickPoint_.reset();
            layoutDebugRevealSelectionPending_ = false;
            layoutDebugSelectedNode_ = {};
            layoutDebugSelectedEntry_.reset();
            layoutDebugSelectionKey_ = UI::InvalidUITreeViewItemKey;
            layoutDebugPickFeedback_.clear();
            if (auto status = tree.clearTreeViewSelection(layoutDebugTree_);
                !status) {
                return status;
            }
        }
        layoutDebugDetailsRefreshPending_ = true;
        pendingLayoutDebuggerOpen_ = false;
        pendingLayoutDebuggerToggle_ = false;
    }

    if (auto status = refreshInspectorGridLayout(tree); !status) {
        return status;
    }
    return Tina::Core::success();
}

auto EditorWorkspaceState::refreshMainMenuUi(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    const bool world2D = workspaceMode_ == WorkspaceMode::World2D;
    const bool editing = authoringEnabled();
    const bool tileMapContext = tileMapEditingContext();
    for (u32 index = 0; index < workspaceModeButtons_.size(); ++index) {
        if (auto status = tree.setRadioButtonSelected(
                workspaceModeButtons_[index], index == (world2D ? 0U : 1U));
            !status) {
            return status;
        }
        if (auto status = tree.setEnabled(workspaceModeButtons_[index], editing);
            !status) {
            return status;
        }
    }
    if (auto status = tree.setMenuItemChecked(
            viewWorkspaceMenuItems_[world2D ? 0U : 1U], true);
        !status) {
        return status;
    }
    for (const UI::UINodeId item : viewWorkspaceMenuItems_) {
        if (auto status = tree.setEnabled(item, editing); !status) {
            return status;
        }
    }
    if (auto status = tree.setMenuItemChecked(
            viewPanelMenuItems_[0], leftDockVisible_);
        !status) {
        return status;
    }
    if (auto status = tree.setMenuItemChecked(
            viewPanelMenuItems_[1], inspectorVisible_);
        !status) {
        return status;
    }
    if (auto status = tree.setMenuItemChecked(
            viewLayoutDebuggerMenuItem_,
            layoutDebuggerVisible_);
        !status) {
        return status;
    }
    if (auto status = tree.setMenuItemChecked(
            viewCameraPreviewMenuItem_, cameraPreviewEnabled_);
        !status) {
        return status;
    }

    for (u32 index = 0; index < viewportContextButtons_.size(); ++index) {
        viewportContextButtonLayouts_[index].visibility =
            world2D ? UI::UIVisibility::Visible
                    : UI::UIVisibility::Collapsed;
        if (auto status = tree.setLayoutStyle(
                viewportContextButtons_[index],
                viewportContextButtonLayouts_[index]);
            !status) {
            return status;
        }
        if (auto status = tree.setRadioButtonSelected(
                viewportContextButtons_[index],
                index == (tileMapContext ? 1U : 0U));
            !status) {
            return status;
        }
    }
    if (auto status = tree.setEnabled(
            viewportContextButtons_[0], editing && world2D);
        !status) {
        return status;
    }
    if (auto status = tree.setEnabled(
            viewportContextButtons_[1],
            editing && world2D &&
                documentTabs_.find(tileMapDocumentOwnerKey_).has_value());
        !status) {
        return status;
    }
    if (auto status = tree.setEnabled(
            viewCameraPreviewMenuItem_, editing && world2D);
        !status) {
        return status;
    }
    viewportCameraPreviewLayout_.visibility =
        cameraPreviewActive_ ? UI::UIVisibility::Visible
                             : UI::UIVisibility::Collapsed;
    if (auto status = tree.setLayoutStyle(viewportCameraPreviewOverlay_,
                                          viewportCameraPreviewLayout_);
        !status) {
        return status;
    }
    if (cameraPreviewActive_) {
        if (auto status = tree.setText(viewportCameraPreviewLabel_,
                                       "Looking through Camera2D");
            !status) {
            return status;
        }
    }

    const auto mirrorEnabled = [&tree](
                                   UI::UINodeId source,
                                   UI::UINodeId target) -> Tina::Core::Status {
        auto enabled = tree.isEnabled(source);
        if (!enabled) {
            return Tina::Core::failure(std::move(enabled.error()));
        }
        return tree.setEnabled(target, *enabled);
    };
    const std::array mirroredItems{
        std::pair{closeDocumentButton_, fileCloseDocumentMenuItem_},
        std::pair{undoButton_, editUndoMenuItem_},
        std::pair{redoButton_, editRedoMenuItem_},
        std::pair{duplicateEntityButton_, editDuplicateMenuItem_},
        std::pair{frameAllButton_, viewFrameAllMenuItem_},
        std::pair{focusEntityButton_, viewFocusSelectionMenuItem_},
    };
    for (const auto& [source, target] : mirroredItems) {
        if (auto status = mirrorEnabled(source, target); !status) {
            return status;
        }
    }
    if (objectLayerActive()) {
        if (auto status = tree.setEnabled(editCopyMenuItem_, false); !status) return status;
        if (auto status = tree.setEnabled(editPasteMenuItem_, false); !status) return status;
        if (auto status = mirrorEnabled(deleteTileObjectButton_, editDeleteMenuItem_); !status) return status;
    } else if (tileMapContext) {
        const std::array items{editCopyMenuItem_, editPasteMenuItem_, editDeleteMenuItem_};
        for (Core::usize i = 0; i < items.size(); ++i) {
            if (auto status = mirrorEnabled(tileRegionButtons_[i], items[i]); !status) return status;
        }
    } else if (auto status = mirrorEnabled(deleteEntityButton_, editDeleteMenuItem_); !status) {
        return status;
    }
    return tree.setEnabled(helpAboutMenuItem_, true);
}

auto EditorWorkspaceState::refreshHierarchyContextMenuUi(PrimaryWindowUITreeUpdater& tree) -> Core::Status
{
    const bool editable = authoringEnabled() && sceneDocumentActive();
    const auto* target = hierarchyRow(hierarchyContextStableId_);
    const bool available = editable && hierarchyContextStableId_ != 0U && target;
    bool hasPrevious = false;
    bool hasNext = false;
    if (available) {
        bool seenTarget = false;
        for (const auto& row : hierarchyRows_) {
            if (&row == target) {
                seenTarget = true;
            } else if (row.stableId != 0U && row.parentStableId == target->parentStableId) {
                if (seenTarget) {
                    hasNext = true;
                    break;
                }
                hasPrevious = true;
            }
        }
    }
    const bool canPaste = sceneClipboardKind_ == (workspaceMode_ == WorkspaceMode::World2D
        ? SceneClipboardKind::World2D : SceneClipboardKind::World3D);
    const bool canDelete = workspaceMode_ == WorkspaceMode::World2D || document3D_.nodeCount() > 1U;
    if (auto status = tree.setEnabled(hierarchyContextMenu_, editable); !status) return status;
    for (const auto& [item, enabled] : {
             std::pair{hierarchyContextRenameItem_, available},
             std::pair{hierarchyContextMoveUpItem_, hasPrevious},
             std::pair{hierarchyContextMoveDownItem_, hasNext},
             std::pair{hierarchyContextMoveToRootItem_, available && target->parentStableId != 0U},
             std::pair{hierarchyContextCopyItem_, available},
             std::pair{hierarchyContextPasteItem_, available && canPaste},
             std::pair{hierarchyContextSaveTemplateItem_, available},
             std::pair{hierarchyContextPasteTemplateItem_, available},
             std::pair{hierarchyContextDeleteItem_, available && canDelete}}) {
        if (auto status = tree.setEnabled(item, enabled); !status) return status;
    }
    return Core::success();
}

auto EditorWorkspaceState::refreshAuthoringUi(Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status{
    if (auto status = refreshTileLayerUi(tree); !status) return status;
    publishWorkspaceSessionCounters();
    const bool dirty = counters_.documentDirty;
    const bool pathConfigured = counters_.documentPathConfigured;
    const bool savesToCatalog = prefab2DEditingContext();
    const bool selectionEditable = authoringEnabled() && !assetInspectorActive_ &&
                                   stableEntityIdForHierarchyItem(selectionKey_) != 0U &&
                                   !tileMapEditingContext();
    inspectorDirtyBadgeLayout_.visibility =
        dirty && (fxEditingContext() ||
                  (selectionKey_ != UI::InvalidUITreeViewItemKey &&
                   !assetInspectorActive_))
            ? UI::UIVisibility::Visible
            : UI::UIVisibility::Collapsed;
    if (auto status = tree.setLayoutStyle(
            inspectorDirtyBadge_, inspectorDirtyBadgeLayout_);
        !status) {
        return status;
    }

    if (auto status = refreshWorkspaceChrome(tree); !status) {
        return status;
    }
    projectAssetUiDirty_ = true;
    if (auto status = refreshDocumentTabsUi(tree); !status) {
        return status;
    }
    if (auto status = refreshViewportToolUi(tree); !status) {
        return status;
    }
    if (auto status = refreshViewportContextMenuUi(tree); !status) {
        return status;
    }
    if (auto status = refreshAnimationTimelineUi(tree); !status) {
        return status;
    }
    if (auto status = refreshUndoHistoryUi(tree); !status) {
        return status;
    }
    if (auto status = publishInspector(tree, selectionKey_); !status) {
        return status;
    }
    if (auto status = refreshNodePropertySectionsUi(tree); !status) {
        return status;
    }
    if (auto status = refreshAudioPreviewUi(tree); !status) {
        return status;
    }
    std::string documentKindLabel = "No document";
    std::string_view documentItemLabel = "items";
    if (const auto* activeTab = documentTabs_.activeTab(); activeTab != nullptr) {
        switch (activeTab->key.kind) {
        case Tina::Editor::EditorDocumentKind::World2D:
            documentKindLabel = "2D scene";
            documentItemLabel = "entities";
            break;
        case Tina::Editor::EditorDocumentKind::World3D:
            documentKindLabel = "3D scene";
            documentItemLabel = "nodes";
            break;
        case Tina::Editor::EditorDocumentKind::TileMap2D:
            documentKindLabel = "TileMap";
            documentItemLabel = "layers";
            break;
        case Tina::Editor::EditorDocumentKind::SpriteAnimation2D:
            documentKindLabel = "Animation";
            documentItemLabel = "frames";
            break;
        case Tina::Editor::EditorDocumentKind::Fx2D:
            documentKindLabel = "Fx2D";
            documentItemLabel = "particles";
            break;
        case Tina::Editor::EditorDocumentKind::AssetInspector:
            documentKindLabel = "Asset Inspector";
            documentItemLabel = "items";
            break;
        }
    }
    std::string statusDocument = std::move(documentKindLabel);
    statusDocument += (pathConfigured || savesToCatalog)
        ? (dirty ? "  |  Modified" : "  |  Saved")
        : "  |  Unsaved";
    statusDocument += "  |  ";
    statusDocument += std::to_string(activeDocumentItemCount());
    statusDocument += ' ';
    statusDocument += documentItemLabel;
    if (auto status = tree.setText(statusDocument_, statusDocument); !status) {
        return status;
    }
    if (auto status = publishRuntimePreviewStatus(tree); !status) {
        return status;
    }
    std::string statusSelection = "Selected: ";
    if (tileMapEditingContext()) {
        if (const auto* layer = activeTileLayer()) statusSelection = layer->label;
        if (const auto* object = tileObject(tileLayers_.selectedObject)) {
            const auto& shape = object->shape;
            statusSelection += std::format("  |  #{} ({:.2f}, {:.2f})", object->id, shape.x, shape.y);
            if (shape.kind == AssetFormat::TileMapObjectKind::Rectangle)
                statusSelection += std::format("  {:.2f} x {:.2f}", shape.width, shape.height);
        }
        if (tileRegion_.selection) {
            const auto& region = *tileRegion_.selection;
            statusSelection += std::format("  |  {} x {} at ({}, {})", region.width, region.height, region.x, region.y);
        }
    } else if (fxEditingContext()) {
        const auto* tab = documentTabs_.activeTab();
        statusSelection += tab != nullptr ? tab->title : "Fx2D";
    } else if (assetInspectorActive_) {
        const auto* asset = inspectedProjectAsset();
        statusSelection += asset != nullptr ? asset->displayName : "Unavailable Catalog asset";
    } else if (selectionKey_ == UI::InvalidUITreeViewItemKey) {
        statusSelection += "None";
    } else {
        statusSelection += hierarchyDisplayLabel(selectionKey_);
        if (viewportSelectedEntityCount_ > 1U) {
            statusSelection += "  |  ";
            statusSelection += std::to_string(viewportSelectedEntityCount_);
            statusSelection += " selected  |  Group pivot";
        }
    }
    if (auto status = tree.setText(statusSelection_, statusSelection); !status) {
        return status;
    }
    const u32 selectedStableId = stableEntityIdForHierarchyItem(selectionKey_);
    const bool tileMapContextVisible = tileMapEditingContext();
    const bool objectContext = objectLayerActive();
    if (auto status = refreshTilesetUi(tree); !status) return status;
    tilePaletteGridLayout_.visibility = tileMapContextVisible && !objectContext && tilePaletteReady()
        ? UI::UIVisibility::Visible : UI::UIVisibility::Collapsed;
    if (auto status = tree.setLayoutStyle(tilePaletteGrid_, tilePaletteGridLayout_); !status) {
        return status;
    }
    const bool entityContextVisible = !assetInspectorActive_ &&
                                      !tileMapContextVisible &&
                                      !fxEditingContext() &&
                                      selectedStableId != 0U;
    const auto publishContextVisibility =
        [&](InspectorLayoutNodeUi& node, bool visible) -> Tina::Core::Status {
        node.layout.visibility = visible ? UI::UIVisibility::Visible
                                         : UI::UIVisibility::Collapsed;
        return tree.setLayoutStyle(node.root, node.layout);
    };
    if (auto status = publishContextVisibility(
            inspectorHierarchyHeaderUi_, entityContextVisible);
        !status) {
        return status;
    }
    if (auto status = publishContextVisibility(
            inspectorHierarchyParentRowUi_, entityContextVisible);
        !status) {
        return status;
    }
    if (auto status = publishContextVisibility(
            inspectorHierarchyApplyParentUi_, entityContextVisible);
        !status) {
        return status;
    }
    if (auto status = publishContextVisibility(
            inspectorTileMapHeaderUi_, tileMapContextVisible);
        !status) {
        return status;
    }
    if (auto status = publishContextVisibility(
            inspectorTileMapStatusUi_, tileMapContextVisible);
        !status) {
        return status;
    }
    if (auto status = publishContextVisibility(tileLayerList_, tileMapContextVisible); !status) return status;
    if (auto status = publishContextVisibility(tileObjectList_, objectContext); !status) return status;
    for (auto& row : tileObjectRowsUi_) {
        if (auto status = publishContextVisibility(row, objectContext); !status) return status;
    }
    for (auto& row : inspectorTileMapActionRows_) {
        if (auto status = publishContextVisibility(row, tileMapContextVisible);
            !status) {
            return status;
        }
    }
    const bool transformVisible = entityContextVisible;
    const UI::UIVisibility transformVisibility =
        transformVisible ? UI::UIVisibility::Visible
                         : UI::UIVisibility::Collapsed;
    inspectorTransformHeaderLayout_.visibility = transformVisibility;
    if (auto status = tree.setLayoutStyle(
            inspectorTransformHeader_, inspectorTransformHeaderLayout_);
        !status) {
        return status;
    }
    inspectorTransformFieldsLayout_.visibility = transformVisibility;
    if (auto status = tree.setLayoutStyle(
            inspectorTransformFields_, inspectorTransformFieldsLayout_);
        !status) {
        return status;
    }
    if (inspectorTransformErrorStableId_ != 0U &&
        inspectorTransformErrorStableId_ != selectedStableId) {
        inspectorTransformErrorUtf8_.clear();
        inspectorTransformErrorStableId_ = 0U;
    }
    const bool transformErrorVisible = transformVisible &&
        inspectorTransformErrorStableId_ == selectedStableId &&
        !inspectorTransformErrorUtf8_.empty();
    inspectorTransformErrorLayout_.visibility = transformErrorVisible
                                                    ? UI::UIVisibility::Visible
                                                    : UI::UIVisibility::Collapsed;
    if (auto status = tree.setLayoutStyle(
            inspectorTransformError_, inspectorTransformErrorLayout_);
        !status) {
        return status;
    }
    if (auto status = tree.setText(
            inspectorTransformError_,
            transformErrorVisible ? std::string_view{inspectorTransformErrorUtf8_}
                                  : std::string_view{});
        !status) {
        return status;
    }
    for (Tina::Core::usize index = 0;
         index < inspectorTransformAxisFields_.size(); ++index) {
        const auto field = static_cast<InspectorTransformField>(index);
        auto& axis = inspectorTransformAxisFields_[index];
        const bool fieldVisible =
            transformVisible &&
            (workspaceMode_ == WorkspaceMode::World3D ||
             !inspectorTransformFieldRequires3D(field));
        axis.layout.visibility = fieldVisible
                                     ? UI::UIVisibility::Visible
                                     : UI::UIVisibility::Collapsed;
        if (auto status = tree.setLayoutStyle(axis.root, axis.layout);
            !status) {
            return status;
        }
    }
    const std::array transformInputs{
        inspectorPositionX_, inspectorPositionY_, inspectorPositionZ_,
        inspectorRotationX_, inspectorRotationY_, inspectorRotationZ_,
        inspectorScaleX_, inspectorScaleY_, inspectorScaleZ_,
    };
    for (Tina::Core::usize index = 0;
         index < transformInputs.size(); ++index) {
        const auto field = static_cast<InspectorTransformField>(index);
        const bool enabled = selectionEditable &&
            (workspaceMode_ == WorkspaceMode::World3D ||
             !inspectorTransformFieldRequires3D(field));
        if (auto status = tree.setEnabled(transformInputs[index], enabled);
            !status) {
            return status;
        }
    }
    if (auto status = tree.setEnabled(inspectorParentStableId_, selectionEditable); !status) {
        return status;
    }
    if (auto status = tree.setEnabled(resetTransformButton_, selectionEditable);
        !status) {
        return status;
    }
    const EditorHierarchyRow* selectedRow = hierarchyRow(selectedStableId);
    const bool sceneEditable = authoringEnabled() && sceneDocumentActive() &&
                               !assetInspectorActive_;
    const bool sceneAuthoringAvailable = authoringEnabled() && sceneDocumentActive();
    const bool sceneItemSelected = selectedStableId != 0U && selectedRow != nullptr;
    if (auto status = tree.setEnabled(addEntityButton_, sceneAuthoringAvailable); !status) {
        return status;
    }
    if (auto status = tree.setEnabled(
            duplicateEntityButton_, sceneEditable && sceneItemSelected);
        !status) {
        return status;
    }
    const bool sceneClipboardMatchesWorkspace =
        (workspaceMode_ == WorkspaceMode::World2D &&
         sceneClipboardKind_ == SceneClipboardKind::World2D) ||
        (workspaceMode_ == WorkspaceMode::World3D &&
         sceneClipboardKind_ == SceneClipboardKind::World3D);
    if (!tileMapContextVisible) {
        if (auto status = tree.setEnabled(editCopyMenuItem_, sceneEditable && sceneItemSelected);
            !status) return status;
        if (auto status = tree.setEnabled(editPasteMenuItem_, sceneEditable && sceneClipboardMatchesWorkspace);
            !status) return status;
    }
    if (auto status = tree.setEnabled(
            editSaveSubtreeTemplateMenuItem_, sceneEditable && sceneItemSelected);
        !status) {
        return status;
    }
    if (auto status = tree.setEnabled(
            editPasteSubtreeTemplateMenuItem_, sceneEditable);
        !status) {
        return status;
    }
    const bool canDeleteSelection = sceneEditable && sceneItemSelected &&
        (workspaceMode_ == WorkspaceMode::World2D || document3D_.nodeCount() > 1U);
    if (auto status = tree.setEnabled(deleteEntityButton_, canDeleteSelection); !status) {
        return status;
    }
    if (auto status = tree.setEnabled(
            reparentEntityButton_, sceneEditable && sceneItemSelected);
        !status) {
        return status;
    }
    if (auto status = tree.setEnabled(
            focusEntityButton_, sceneDocumentActive() && sceneItemSelected &&
                                    counters_.runtimePreviewValid);
        !status) {
        return status;
    }
    if (auto status = refreshHierarchyContextMenuUi(tree); !status) return status;
    // The router checks the anchor before the press reaches our hit listener.
    // A first right-click must work without a preceding left-click.
    if (auto status = tree.setEnabled(projectAssetContextMenu_,
            authoringEnabled() && projectAssets_.visibleItemCount() != 0U); !status) return status;
    const bool tileMapControlsEnabled = authoringEnabled() && tileMapEditingContext();
    if (auto status = tree.setEnabled(tileLayerList_.root, tileMapControlsEnabled); !status) return status;
    if (auto status = tree.setEnabled(tileObjectList_.root, tileMapControlsEnabled && objectContext); !status) return status;
    for (const auto& [control, command] : tileLayerControls()) {
        if (auto status = tree.setEnabled(control, tileLayerCommandAvailability(command).enabled); !status) return status;
    }
    if (auto status = tree.setEnabled(cookTileMapButton_, tileMapControlsEnabled); !status) {
        return status;
    }
    if (!tileMapControlsEnabled) {
        if (auto status = tree.setEnabled(bakeNavigationButton_, false); !status) return status;
    }
    if (auto status = tree.setEnabled(generateTileMapGameplayButton_, tileMapControlsEnabled && gameplaySourceLayer() != 0U);
        !status) {
        return status;
    }
    if (auto status = tree.setEnabled(undoButton_, activeCanUndo()); !status) {
        return status;
    }
    if (auto status = tree.setEnabled(redoButton_, activeCanRedo()); !status) {
        return status;
    }
    if (auto status = refreshSaveActions(tree); !status) return status;
    if (auto status = refreshPlaySessionUi(tree); !status) {
        return status;
    }
    return refreshMainMenuUi(tree);
}

auto EditorWorkspaceState::saveActionAvailability() const noexcept -> SaveActionAvailability
{
    const auto* session = activeDocumentSession();
    const bool savesToCatalog = prefab2DEditingContext();
    const bool temporaryProjectCanSave =
        temporaryProjectActive() && !pendingProjectSwitch_.has_value() &&
        pendingSourceImportFiles_.pathsUtf8.empty() &&
        sourceImportState() ==
            Tina::EditorApp::Detail::EditorSourceImportServiceState::Idle;
    // A draft can be the first edit after a save. Keep the document's actual
    // dirty flag tied to its published contents until validation succeeds.
    const bool draft = inspectorFieldEdit_.changed &&
                       inspectorFieldEdit_.phase != InspectorFieldCommitState::Phase::Submitting &&
                       inspectorFieldIsBeingEdited(inspectorFieldEdit_.field);
    const bool canSave = authoringEnabled() && (temporaryProjectCanSave ||
        (session && (session->hasDocumentPath() || savesToCatalog) && (counters_.documentDirty || draft)));
    const bool canSaveAs = authoringEnabled() && (temporaryProjectCanSave || (session && !savesToCatalog));
    return {.save = canSave, .saveAs = canSaveAs};
}

auto EditorWorkspaceState::refreshSaveActions(Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    const auto available = saveActionAvailability();
    for (const auto node : {saveButton_, fileSaveMenuItem_}) {
        if (auto status = tree.setEnabled(node, available.save); !status) return status;
    }
    for (const auto node : {saveAsButton_, fileSaveAsMenuItem_}) {
        if (auto status = tree.setEnabled(node, available.saveAs); !status) return status;
    }
    saveActionsRefreshPending_ = false;
    return Tina::Core::success();
}

auto EditorWorkspaceState::refreshPlaySessionUi(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status{
    const Tina::Editor::EditorPlayState state = playSession_.has_value()
        ? playSession_->snapshot().state
        : Tina::Editor::EditorPlayState::Editing;
    const bool editing = state == Tina::Editor::EditorPlayState::Editing;
    const bool playing = state == Tina::Editor::EditorPlayState::Playing;
    const bool paused = state == Tina::Editor::EditorPlayState::Paused;

    if (auto status = tree.setEnabled(
            playButton_,
            (editing && !pendingDirtyCloseKey_.has_value() &&
             sceneDocumentActive() && playStartReady()) || paused);
        !status) {
        return status;
    }
    if (auto status = tree.setEnabled(pauseButton_, playing); !status) {
        return status;
    }
    if (auto status = tree.setEnabled(stepButton_, paused); !status) {
        return status;
    }
    if (auto status = tree.setEnabled(stopButton_, playing || paused); !status) {
        return status;
    }
    if (auto status = tree.setEnabled(projectAssetList_, editing); !status) {
        return status;
    }
    if (editing) {
        return Tina::Core::success();
    }

    const std::array lockedButtons{
        undoButton_, redoButton_, addEntityButton_, duplicateEntityButton_, deleteEntityButton_,
        reparentEntityButton_, inspectorParentStableId_,
        translateToolButtons_[0], rotateToolButtons_[0], scaleToolButtons_[0],
        orientationButton_, snapButton_, tilePaintToolButton_, tileEraseToolButton_,
        paintTileButton_, eraseTileButton_, toggleTileLayerButton_, addTileLayerButton_,
        addObjectLayerButton_, cookTileMapButton_, generateTileMapGameplayButton_,
        bakeNavigationButton_,
        animationModeButton_, animationPlaybackButtons_.play.button,
        animationPlaybackButtons_.pause.button, animationCookButton_,
        animationPreviousButton_, animationNextButton_, animationAddButton_,
        animationDuplicateButton_, animationDeleteButton_, animationMoveLeftButton_,
        animationMoveRightButton_, animationCycleSpriteButton_,
        animationDurationDecreaseButton_, animationDurationIncreaseButton_,
        animationEventPreviousButton_, animationEventNextButton_,
        animationEventAddButton_, animationEventApplyButton_,
        animationEventRemoveButton_, closeDocumentButton_,
    };
    for (const UI::UINodeId button : lockedButtons) {
        if (auto status = tree.setEnabled(button, false); !status) {
            return status;
        }
    }
    for (const UI::UINodeId button : documentTabButtons_) {
        if (auto status = tree.setEnabled(button, false); !status) {
            return status;
        }
    }
    for (const UI::UINodeId button : animationFrameButtons_) {
        if (auto status = tree.setEnabled(button, false); !status) {
            return status;
        }
    }
    if (auto status = tree.setEnabled(animationEventTag_, false); !status) {
        return status;
    }
    if (auto status = tree.setEnabled(animationEventOffset_, false); !status) {
        return status;
    }
    for (const NodePropertySectionUi& section : nodePropertySections_) {
        const std::array sectionControls{
            section.activeSwitch, section.resourceAssignButton,
            section.resourceSlot, spriteFlipXSwitch_, spriteFlipYSwitch_,
            spriteBlendModeDropdown_, audioLoopSwitch_};
        for (const UI::UINodeId control : sectionControls) {
            if (!control.hasValue()) {
                continue;
            }
            if (auto status = tree.setEnabled(control, false); !status) {
                return status;
            }
        }
        for (Tina::Core::usize index = 0; index < section.fieldCount; ++index) {
            if (auto status = tree.setEnabled(section.fields[index], false);
                !status) {
                return status;
            }
        }
        for (Tina::Core::usize index = 0; index < section.toggleCount; ++index) {
            if (auto status = tree.setEnabled(section.toggles[index], false);
                !status) {
                return status;
            }
        }
    }
    return Tina::Core::success();
}

} // namespace Tina::EditorApp::WorkspaceInternal
