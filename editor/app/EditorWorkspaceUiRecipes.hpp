#pragma once

#include "EditorIconAtlas.hpp"

#include <tina/runtime/PrimaryWindowUI.hpp>
#include <tina/ui/UIIconButton.hpp>
#include <tina/ui/UIText.hpp>

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Tina::EditorApp::WorkspaceInternal {

inline constexpr Core::usize EditorNumberTextCapacity = 32;

struct EditorNumberText final {
    std::array<char, EditorNumberTextCapacity> bytes{};
    Core::usize size = 0;

    [[nodiscard]] constexpr std::string_view view() const noexcept
    {
        return std::string_view(bytes.data(), size);
    }
};

[[nodiscard]] Core::Result<EditorNumberText>
formatEditorNumber(float value) noexcept;

struct EditorIconToggleButtonParts final {
    UI::UINodeId root{};
    UI::UINodeId button{};
    UI::UINodeId tooltip{};
};

struct EditorPanelHeaderParts final {
    UI::UINodeId root{};
    UI::UINodeId title{};
    UI::UINodeId actions{};
};

struct EditorSectionHeaderParts final {
    UI::UINodeId root{};
    UI::UINodeId title{};
    UI::UINodeId divider{};
};

struct EditorPropertyRowParts final {
    UI::UINodeId root{};
    UI::UINodeId label{};
    UI::UINodeId value{};
    UI::UILayoutStyle rootLayout{};
    UI::UILayoutStyle valueLayout{};
};

inline constexpr float EditorPropertyLabelWidth = 68.0F;

[[nodiscard]] UI::UIImageContent editorIconImage(EditorIcon icon) noexcept;

[[nodiscard]] UI::UISearchFieldConfig editorSearchFieldConfig(
    std::string_view name, UI::UILayoutStyle layout, std::string_view value = {}) noexcept;
[[nodiscard]] bool editorSearchContains(std::string_view text, std::string_view query) noexcept;

struct EditorEmptyStateParts final {
    UI::UINodeId root{};
    UI::UINodeId title{};
    UI::UINodeId description{};
    UI::UINodeId action{};
    UI::UILayoutStyle rootLayout{};
};

struct EditorEmptyStateDescriptor final {
    std::string_view accessibleName{};
    std::string_view title{};
    std::string_view description{};
    std::string_view actionLabel{};
    UI::UITextStyle titleStyle{};
    UI::UITextStyle descriptionStyle{};
    UI::UILayoutStyle layout{};
    std::optional<UI::UIBoxPaint> background{};
};

// The result collection and its empty state occupy the same dialog space.
struct EditorSearchResults final {
    UI::UINodeId collection{};
    UI::UILayoutStyle collectionLayout{};
    EditorEmptyStateParts empty{};

    [[nodiscard]] Core::Status showEmpty(PrimaryWindowUITreeUpdater& tree, bool visible);
};

[[nodiscard]] UI::UILayoutStyle editorDocumentTabLayout(
    const UI::UITheme& theme, UI::UIVisibility visibility) noexcept;

[[nodiscard]] UI::UITextStyle makeEditorInfoTextStyle(
    const UI::UITheme& theme, float logicalSize = 0.0F) noexcept;

class EditorToolbarGroup final {
  public:
    [[nodiscard]] static Core::Result<UI::UINodeId>
    Build(PrimaryWindowUITreeUpdater& tree, UI::UINodeId parent,
          const UI::UITheme& theme, UI::UILayoutStyle layout = {});
};

class EditorIconButton final {
  public:
    [[nodiscard]] static Core::Result<UI::UIIconButtonParts>
    Build(PrimaryWindowUITreeUpdater& tree, UI::UINodeId parent,
          const UI::UITheme& theme, EditorIcon icon,
          std::string_view accessibleName, UI::UILayoutStyle layout = {},
          bool enabled = true,
          UI::UIButtonVariant variant = UI::UIButtonVariant::Text);
};

class EditorIconToggleButton final {
  public:
    [[nodiscard]] static Core::Result<EditorIconToggleButtonParts>
    Build(PrimaryWindowUITreeUpdater& tree, UI::UINodeId parent,
          const UI::UITheme& theme, EditorIcon icon,
          std::string_view accessibleName, UI::UILayoutStyle layout = {},
          bool enabled = true);
};

class EditorPanelHeader final {
  public:
    [[nodiscard]] static Core::Result<EditorPanelHeaderParts>
    Build(PrimaryWindowUITreeUpdater& tree, UI::UINodeId parent,
          const UI::UITheme& theme, std::string_view title,
          const UI::UITextStyle& textStyle, UI::UILayoutStyle layout = {});
};

class EditorSectionHeader final {
  public:
    [[nodiscard]] static Core::Result<EditorSectionHeaderParts>
    Build(PrimaryWindowUITreeUpdater& tree, UI::UINodeId parent,
          const UI::UITheme& theme, std::string_view title,
          const UI::UITextStyle& textStyle, UI::UILayoutStyle layout = {});
};

class EditorPropertyRow final {
  public:
    [[nodiscard]] static Core::Result<EditorPropertyRowParts>
    Build(PrimaryWindowUITreeUpdater& tree, UI::UINodeId parent,
          const UI::UITheme& theme, std::string_view label,
          const UI::UITextStyle& labelStyle, UI::UILayoutStyle layout = {},
          float labelWidth = EditorPropertyLabelWidth,
          UI::UIGridTrackList valueColumns = UI::UIGridTrackList::Of(
              {UI::UIGridTrack::Fr()}));
};

class EditorEmptyState final {
  public:
    [[nodiscard]] static Core::Result<EditorEmptyStateParts>
    Build(PrimaryWindowUITreeUpdater& tree, UI::UINodeId parent,
          const UI::UITheme& theme, const EditorEmptyStateDescriptor& desc);
};

// A compact path keeps the root and immediate parent actionable. With no
// ancestors the same line is a plain, non-focusable caption.
class EditorBreadcrumb final {
  public:
    [[nodiscard]] Core::Status build(PrimaryWindowUITreeUpdater& tree, UI::UINodeId parent,
                                     const UI::UITheme& theme, const UI::UITextStyle& textStyle,
                                     UI::UILayoutStyle layout);
    [[nodiscard]] Core::Status setAncestors(PrimaryWindowUITreeUpdater& tree,
                                            std::string_view root, std::string_view parent,
                                            bool abbreviated);
    [[nodiscard]] UI::UINodeId rootButton() const noexcept { return links_[0].button; }
    [[nodiscard]] UI::UINodeId parentButton() const noexcept { return links_[1].button; }
    [[nodiscard]] UI::UINodeId current() const noexcept { return current_; }

  private:
    struct Link final {
        UI::UINodeId button{};
        UI::UINodeId separator{};
        UI::UILayoutStyle layout{};
    };
    std::array<Link, 2> links_{};
    UI::UILayoutStyle separatorLayout_{};
    UI::UINodeId current_{};
};

struct EditorPickerItem final {
    std::string label{};
    // Category and keywords are borrowed from static registries. Display names
    // are owned so a Catalog reload cannot invalidate materialized text.
    std::string_view category{};
    std::string_view keywords{};
};

struct EditorPickerUpdate final {
    bool changed = false;
    bool activated = false;
};

// The grid borrows this object's address. Item keys are indices in the open
// session's immutable item array plus one, independent of filter and columns.
class EditorSearchPicker final {
  public:
    EditorSearchPicker() = default;
    EditorSearchPicker(const EditorSearchPicker&) = delete;
    EditorSearchPicker& operator=(const EditorSearchPicker&) = delete;

    [[nodiscard]] Core::Status build(
        PrimaryWindowUITreeUpdater& tree, UI::UINodeId parent, const UI::UITheme& theme,
        UI::UISearchFieldParts& search, std::string_view searchName,
        UI::UIVirtualGridViewStyle style, EditorEmptyStateDescriptor empty);
    [[nodiscard]] Core::Status open(
        PrimaryWindowUITreeUpdater& tree, std::vector<EditorPickerItem> items,
        std::optional<Core::usize> initial, bool selectFirst);
    [[nodiscard]] Core::Status close(PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] Core::Result<EditorPickerUpdate> update(PrimaryWindowUITreeUpdater& tree);
    [[nodiscard]] std::optional<Core::usize> selected() const noexcept { return selected_; }
    [[nodiscard]] Core::usize count() const noexcept { return visible_.size(); }
    [[nodiscard]] bool filtered() const noexcept { return !query_.empty(); }
    [[nodiscard]] const EditorEmptyStateParts& emptyState() const noexcept { return results_.empty; }

  private:
    [[nodiscard]] Core::Status filter(PrimaryWindowUITreeUpdater& tree, std::string_view query);
    [[nodiscard]] static Core::u64 itemCount(const void* state) noexcept;
    static bool resolveItem(const void* state, Core::u64 index,
                            UI::UIVirtualGridViewItemDescriptor& item) noexcept;

    UI::UINodeId input_{};
    EditorSearchResults results_{};
    std::vector<EditorPickerItem> items_{};
    std::vector<Core::usize> visible_{};
    std::optional<Core::usize> selected_{};
    std::optional<Core::usize> pendingRow_{};
    std::string query_{};
    bool selectFirst_ = false;
};

} // namespace Tina::EditorApp::WorkspaceInternal
