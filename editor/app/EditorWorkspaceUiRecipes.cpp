#include "EditorWorkspaceUiRecipes.hpp"

#include <tina/ui/UIElement.hpp>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <new>
#include <system_error>
#include <utility>

namespace Tina::EditorApp::WorkspaceInternal {
namespace {

constexpr float MinimumDocumentTabWidth = 96.0F;
constexpr float MaximumDocumentTabWidth = 224.0F;

[[nodiscard]] UI::UILayoutStyle iconButtonLayout(
    const UI::UITheme& theme, UI::UILayoutStyle layout) noexcept
{
    if (layout.size.width.isAuto()) {
        layout.size.width =
            UI::UILayoutLength::Px(theme.controls.iconButtonExtent);
    }
    if (layout.size.height.isAuto()) {
        layout.size.height =
            UI::UILayoutLength::Px(theme.controls.iconButtonExtent);
    }
    layout.flexContainer.justifyContent = UI::UIJustifyContent::Center;
    layout.flexContainer.alignItems = UI::UIAxisAlignment::Center;
    layout.flexItem.shrink = 0.0F;
    return layout;
}

[[nodiscard]] UI::UIImageContent editorIconImage(EditorIcon icon) noexcept
{
    const UI::UIIconContent content = editorIconContent(icon);
    return UI::UIImageContent{
        .source = content.source,
        .fit = UI::UIImageFit::Contain,
        .alignment = content.alignment,
        .tint = content.tint,
        .sampling = content.sampling,
    };
}

} // namespace

Core::Result<EditorNumberText> formatEditorNumber(float value) noexcept
{
    if (!std::isfinite(value)) {
        return Core::failure(Core::CoreErrorCode::InvalidArgument,
                             "Editor UI number must be finite");
    }

    EditorNumberText text{};
    const float normalized = value == 0.0F ? 0.0F : value;
    const std::to_chars_result result = std::to_chars(
        text.bytes.data(), text.bytes.data() + text.bytes.size() - 1U,
        normalized, std::chars_format::general, 6);
    if (result.ec != std::errc{}) {
        return Core::failure(Core::CoreErrorCode::CapacityExceeded,
                             "Editor UI number exceeds its fixed text capacity");
    }
    text.size = static_cast<Core::usize>(result.ptr - text.bytes.data());
    text.bytes[text.size] = '\0';
    return text;
}

UI::UILayoutStyle editorDocumentTabLayout(
    const UI::UITheme& theme, UI::UIVisibility visibility) noexcept
{
    UI::UILayoutStyle layout{};
    layout.size.width = UI::UILayoutLength::Auto();
    layout.size.height = UI::UILayoutLength::Px(theme.controls.tabHeight);
    layout.minMax.minWidth = UI::UILayoutLength::Px(MinimumDocumentTabWidth);
    layout.minMax.maxWidth = UI::UILayoutLength::Px(MaximumDocumentTabWidth);
    layout.flexItem.grow = 0.0F;
    layout.flexItem.shrink = 1.0F;
    layout.visibility = visibility;
    return layout;
}

UI::UITextStyle makeEditorInfoTextStyle(
    const UI::UITheme& theme, float logicalSize) noexcept
{
    UI::UITextStyle style = UI::makeBodyTextStyle(theme, logicalSize);
    style.color = theme.colors.primary;
    return style;
}

Core::Result<UI::UINodeId> EditorToolbarGroup::Build(
    PrimaryWindowUITreeUpdater& tree, UI::UINodeId parent,
    const UI::UITheme& theme, UI::UILayoutStyle layout)
{
    layout.flexContainer.direction = UI::UIFlexDirection::Row;
    layout.flexContainer.alignItems = UI::UIAxisAlignment::Center;
    if (layout.flexContainer.gap == UI::UILayoutGap{}) {
        layout.flexContainer.gap = UI::UILayoutGap::All(theme.spacing.space1);
    }
    if (layout.padding == UI::UIEdgeSpacing{}) {
        layout.padding = UI::UIEdgeSpacing::All(theme.spacing.space1);
    }
    UI::UIElementDescriptor descriptor = UI::makeSurfaceElement(
        {.variant = UI::UISurfaceVariant::Filled}, layout);
    descriptor.visual.boxPaint = UI::makePanelBoxPaint(
        theme, UI::scaleColorAlpha(theme.colors.surfaceContainerLow, 248));
    descriptor.pointerHitPolicy = UI::UIPointerHitPolicy::Ignore;
    descriptor.semantics.mode = UI::UISemanticsMode::Automatic;
    return tree.createElement(parent, descriptor);
}

Core::Result<UI::UIIconButtonParts> EditorIconButton::Build(
    PrimaryWindowUITreeUpdater& tree, UI::UINodeId parent,
    const UI::UITheme& theme, EditorIcon icon,
    std::string_view accessibleName, UI::UILayoutStyle layout,
    bool enabled, UI::UIButtonVariant variant)
{
    layout = iconButtonLayout(theme, layout);
    const UI::UIComponentBuildBudget budget{
        .nodes = 3U,
        .textBytes = accessibleName.size() * 2U,
        .behaviors = {.activate = 1U},
    };
    UI::UIElementDescriptor rootDescriptor = UI::makePanelElement(layout);
    rootDescriptor.pointerHitPolicy = UI::UIPointerHitPolicy::Ignore;
    rootDescriptor.semantics.mode = UI::UISemanticsMode::Automatic;
    auto transactionResult = tree.beginBuildTransaction(
        parent, rootDescriptor, budget);
    if (!transactionResult) {
        return Core::failure(transactionResult.error());
    }
    PrimaryWindowUIBuildTransaction transaction =
        std::move(*transactionResult);
    UI::UIIconButtonParts parts{.root = transaction.rootNodeId()};

    UI::UIElementDescriptor buttonDescriptor = UI::makeButtonElement(
        {}, iconButtonLayout(theme, {}));
    buttonDescriptor.text.reset();
    buttonDescriptor.image = editorIconImage(icon);
    buttonDescriptor.visual.styleRole = UI::styleRoleForButtonVariant(variant);
    buttonDescriptor.semantics.name = accessibleName;
    buttonDescriptor.semantics.useContentAsName = false;
    buttonDescriptor.enabled = enabled;
    auto button = transaction.createElement(parts.root, buttonDescriptor);
    if (!button) {
        return Core::failure(button.error());
    }
    parts.button = *button;
    parts.icon = *button;

    UI::UILayoutStyle tooltipLayout{};
    tooltipLayout.minMax.maxWidth =
        UI::UILayoutLength::Px(theme.controls.tooltipMaxWidth);
    auto tooltip = transaction.createElement(
        parts.root,
        UI::makeTooltipElement(accessibleName, {}, tooltipLayout));
    if (!tooltip) {
        return Core::failure(tooltip.error());
    }
    parts.tooltip = *tooltip;
    if (Core::Status linked = tree.setTooltipAnchor(parts.tooltip, parts.button);
        !linked) {
        return Core::failure(linked.error());
    }
    auto committed = transaction.commit();
    if (!committed) {
        return Core::failure(committed.error());
    }
    return parts;
}

Core::Result<EditorIconToggleButtonParts> EditorIconToggleButton::Build(
    PrimaryWindowUITreeUpdater& tree, UI::UINodeId parent,
    const UI::UITheme& theme, EditorIcon icon,
    std::string_view accessibleName, UI::UILayoutStyle layout, bool enabled)
{
    const UI::UIComponentBuildBudget budget{
        .nodes = 3U,
        .textBytes = accessibleName.size() * 2U,
        .behaviors = {.activate = 1U},
    };
    UI::UIElementDescriptor rootDescriptor =
        UI::makePanelElement(layout);
    rootDescriptor.pointerHitPolicy = UI::UIPointerHitPolicy::Ignore;
    rootDescriptor.semantics.mode = UI::UISemanticsMode::Automatic;
    auto transactionResult = tree.beginBuildTransaction(
        parent, rootDescriptor, budget);
    if (!transactionResult) {
        return Core::failure(transactionResult.error());
    }
    PrimaryWindowUIBuildTransaction transaction =
        std::move(*transactionResult);
    EditorIconToggleButtonParts parts{.root = transaction.rootNodeId()};

    UI::UIElementDescriptor buttonDescriptor = UI::makeRadioButtonElement(
        {}, iconButtonLayout(theme, {}));
    buttonDescriptor.text.reset();
    buttonDescriptor.contentAlignment.horizontal = UI::UIAxisAlignment::Center;
    buttonDescriptor.visual.styleRole = UI::UIStyleRoleId::SegmentedButton;
    buttonDescriptor.image = editorIconImage(icon);
    buttonDescriptor.semantics.name = accessibleName;
    buttonDescriptor.semantics.useContentAsName = false;
    buttonDescriptor.enabled = enabled;
    auto button = transaction.createElement(parts.root, buttonDescriptor);
    if (!button) {
        return Core::failure(button.error());
    }
    parts.button = *button;

    UI::UILayoutStyle tooltipLayout{};
    tooltipLayout.minMax.maxWidth =
        UI::UILayoutLength::Px(theme.controls.tooltipMaxWidth);
    auto tooltip = transaction.createElement(
        parts.root,
        UI::makeTooltipElement(accessibleName, {}, tooltipLayout));
    if (!tooltip) {
        return Core::failure(tooltip.error());
    }
    parts.tooltip = *tooltip;
    if (Core::Status linked = tree.setTooltipAnchor(parts.tooltip, parts.button);
        !linked) {
        return Core::failure(linked.error());
    }
    auto committed = transaction.commit();
    if (!committed) {
        return Core::failure(committed.error());
    }
    return parts;
}

Core::Result<EditorPanelHeaderParts> EditorPanelHeader::Build(
    PrimaryWindowUITreeUpdater& tree, UI::UINodeId parent,
    const UI::UITheme& theme, std::string_view title,
    const UI::UITextStyle& textStyle, UI::UILayoutStyle layout)
{
    layout.flexContainer.direction = UI::UIFlexDirection::Row;
    layout.flexContainer.alignItems = UI::UIAxisAlignment::Center;
    if (layout.flexContainer.gap == UI::UILayoutGap{}) {
        layout.flexContainer.gap = UI::UILayoutGap::All(theme.spacing.space2);
    }
    if (layout.padding == UI::UIEdgeSpacing{}) {
        layout.padding = UI::UIEdgeSpacing::HorizontalVertical(
            theme.spacing.space4, theme.spacing.space2);
    }
    UI::UIElementDescriptor rootDescriptor = UI::makeSurfaceElement(
        {.variant = UI::UISurfaceVariant::Filled}, layout);
    rootDescriptor.visual.boxPaint = UI::makeSolidBox(
        theme.colors.surfaceContainer);
    auto transactionResult = tree.beginBuildTransaction(
        parent, rootDescriptor,
        UI::UIComponentBuildBudget{
            .nodes = 3U,
            .textBytes = title.size(),
        });
    if (!transactionResult) {
        return Core::failure(transactionResult.error());
    }
    PrimaryWindowUIBuildTransaction transaction =
        std::move(*transactionResult);
    EditorPanelHeaderParts parts{.root = transaction.rootNodeId()};

    UI::UILayoutStyle titleLayout{};
    titleLayout.minMax.minWidth = UI::UILayoutLength::Px(0.0F);
    titleLayout.flexItem.grow = 1.0F;
    titleLayout.flexItem.shrink = 1.0F;
    UI::UIElementDescriptor titleDescriptor =
        UI::makeLabelElement(title, titleLayout);
    titleDescriptor.textStyle = textStyle;
    // Labels wrap by default, but an ellipsized header must be single-line.
    titleDescriptor.textWrapMode = UI::UITextWrapMode::NoWrap;
    auto titleNode = transaction.createElement(parts.root, titleDescriptor);
    if (!titleNode) {
        return Core::failure(titleNode.error());
    }
    parts.title = *titleNode;
    if (auto status = tree.setTextOverflow(parts.title, UI::UITextOverflow::Ellipsis); !status) {
        return Core::failure(std::move(status.error()));
    }

    UI::UILayoutStyle actionsLayout{};
    // Titles yield to commands, never the reverse. This also keeps icon hit
    // regions stable when a translated title is wider than its panel.
    actionsLayout.flexItem.grow = 0.0F;
    actionsLayout.flexItem.shrink = 0.0F;
    actionsLayout.flexItem.basis = UI::UILayoutLength::Auto();
    actionsLayout.flexContainer.direction = UI::UIFlexDirection::Row;
    actionsLayout.flexContainer.alignItems = UI::UIAxisAlignment::Center;
    actionsLayout.flexContainer.justifyContent = UI::UIJustifyContent::End;
    actionsLayout.flexContainer.gap = UI::UILayoutGap::All(theme.spacing.space1);
    auto actions = transaction.createElement(
        parts.root, UI::makePanelElement(actionsLayout));
    if (!actions) {
        return Core::failure(actions.error());
    }
    parts.actions = *actions;
    auto committed = transaction.commit();
    if (!committed) {
        return Core::failure(committed.error());
    }
    return parts;
}

Core::Result<EditorSectionHeaderParts> EditorSectionHeader::Build(
    PrimaryWindowUITreeUpdater& tree, UI::UINodeId parent,
    const UI::UITheme& theme, std::string_view title,
    const UI::UITextStyle& textStyle, UI::UILayoutStyle layout)
{
    if (layout.size.width.isAuto()) {
        layout.size.width = UI::UILayoutLength::Percent(100.0F);
    }
    if (layout.size.height.isAuto()) {
        layout.size.height = UI::UILayoutLength::Px(
            theme.typography.section + theme.spacing.space2);
    }
    layout.flexItem.shrink = 0.0F;
    layout.flexContainer.direction = UI::UIFlexDirection::Row;
    layout.flexContainer.alignItems = UI::UIAxisAlignment::Center;
    if (layout.flexContainer.gap == UI::UILayoutGap{}) {
        layout.flexContainer.gap = UI::UILayoutGap::All(theme.spacing.space3);
    }

    UI::UIElementDescriptor rootDescriptor = UI::makePanelElement(layout);
    rootDescriptor.pointerHitPolicy = UI::UIPointerHitPolicy::Ignore;
    rootDescriptor.semantics.mode = UI::UISemanticsMode::Automatic;
    auto transactionResult = tree.beginBuildTransaction(
        parent, rootDescriptor,
        UI::UIComponentBuildBudget{
            .nodes = 3U,
            .textBytes = title.size(),
        });
    if (!transactionResult) {
        return Core::failure(transactionResult.error());
    }
    PrimaryWindowUIBuildTransaction transaction =
        std::move(*transactionResult);
    EditorSectionHeaderParts parts{.root = transaction.rootNodeId()};

    UI::UILayoutStyle titleLayout{};
    titleLayout.minMax.minWidth = UI::UILayoutLength::Px(0.0F);
    titleLayout.flexItem.shrink = 1.0F;
    UI::UIElementDescriptor titleDescriptor =
        UI::makeLabelElement(title, titleLayout);
    titleDescriptor.textStyle = textStyle;
    titleDescriptor.textWrapMode = UI::UITextWrapMode::NoWrap;
    auto titleNode = transaction.createElement(parts.root, titleDescriptor);
    if (!titleNode) {
        return Core::failure(titleNode.error());
    }
    parts.title = *titleNode;
    if (auto status = tree.setTextOverflow(parts.title, UI::UITextOverflow::Ellipsis); !status) {
        return Core::failure(std::move(status.error()));
    }

    UI::UILayoutStyle dividerLayout{};
    dividerLayout.size.width = UI::UILayoutLength::Auto();
    dividerLayout.flexItem.grow = 1.0F;
    dividerLayout.flexItem.shrink = 1.0F;
    dividerLayout.flexItem.basis = UI::UILayoutLength::Px(0.0F);
    dividerLayout.flexItem.alignSelf = UI::UIAlignSelf::Center;
    auto divider = transaction.createElement(
        parts.root,
        UI::makeDividerElement(
            {.orientation = UI::UIDividerOrientation::Horizontal,
             .tone = UI::UIDividerTone::Subtle},
            dividerLayout));
    if (!divider) {
        return Core::failure(divider.error());
    }
    parts.divider = *divider;

    auto committed = transaction.commit();
    if (!committed) {
        return Core::failure(committed.error());
    }
    return parts;
}

Core::Result<EditorPropertyRowParts> EditorPropertyRow::Build(
    PrimaryWindowUITreeUpdater& tree, UI::UINodeId parent,
    const UI::UITheme& theme, std::string_view label,
    const UI::UITextStyle& labelStyle, UI::UILayoutStyle layout,
    float labelWidth, UI::UIGridTrackList valueColumns)
{
    layout.containerLayout = UI::UIContainerLayout::Grid;
    layout.gridContainer.columns = UI::UIGridTrackList::Of({
        UI::UIGridTrack::Px(labelWidth),
        UI::UIGridTrack::Fr(),
    });
    layout.gridContainer.rows =
        UI::UIGridTrackList::Of({UI::UIGridTrack::Fr()});
    layout.gridContainer.alignItems = UI::UIAxisAlignment::Center;
    layout.gridContainer.gap.row = 0.0F;
    layout.gridContainer.gap.column = theme.spacing.space3;
    layout.flexItem.shrink = 0.0F;
    auto transactionResult = tree.beginBuildTransaction(
        parent, UI::makePanelElement(layout),
        UI::UIComponentBuildBudget{
            .nodes = 3U,
            .textBytes = label.size(),
        });
    if (!transactionResult) {
        return Core::failure(transactionResult.error());
    }
    PrimaryWindowUIBuildTransaction transaction =
        std::move(*transactionResult);
    EditorPropertyRowParts parts{
        .root = transaction.rootNodeId(),
        .rootLayout = layout,
    };

    UI::UILayoutStyle labelLayout{};
    labelLayout.minMax.minWidth = UI::UILayoutLength::Px(0.0F);
    labelLayout.gridItem.row = 0U;
    labelLayout.gridItem.column = 0U;
    labelLayout.gridItem.alignSelf = UI::UIAlignSelf::Stretch;
    UI::UIElementDescriptor labelDescriptor =
        UI::makeLabelElement(label, labelLayout);
    labelDescriptor.textStyle = labelStyle;
    labelDescriptor.textWrapMode = UI::UITextWrapMode::NoWrap;
    labelDescriptor.contentAlignment.vertical = UI::UIAxisAlignment::Center;
    auto labelNode = transaction.createElement(parts.root, labelDescriptor);
    if (!labelNode) {
        return Core::failure(labelNode.error());
    }
    parts.label = *labelNode;
    if (auto status = tree.setTextOverflow(parts.label, UI::UITextOverflow::Ellipsis); !status) {
        return Core::failure(std::move(status.error()));
    }

    UI::UILayoutStyle valueLayout{};
    valueLayout.minMax.minWidth = UI::UILayoutLength::Px(0.0F);
    valueLayout.gridItem.row = 0U;
    valueLayout.gridItem.column = 1U;
    valueLayout.gridItem.alignSelf = UI::UIAlignSelf::Stretch;
    valueLayout.containerLayout = UI::UIContainerLayout::Grid;
    valueLayout.gridContainer.columns = valueColumns;
    valueLayout.gridContainer.rows =
        UI::UIGridTrackList::Of({UI::UIGridTrack::Fr()});
    valueLayout.gridContainer.alignItems = UI::UIAxisAlignment::Center;
    valueLayout.gridContainer.gap.column = theme.spacing.space2;
    auto value = transaction.createElement(
        parts.root, UI::makePanelElement(valueLayout));
    if (!value) {
        return Core::failure(value.error());
    }
    parts.value = *value;
    parts.valueLayout = valueLayout;
    auto committed = transaction.commit();
    if (!committed) {
        return Core::failure(committed.error());
    }
    return parts;
}

UI::UISearchFieldConfig editorSearchFieldConfig(
    std::string_view name, UI::UILayoutStyle layout, std::string_view value) noexcept
{
    return {.accessibleName = name,
            .value = value,
            .leadingIcon = editorIconContent(EditorIcon::Search),
            .clearIcon = editorIconContent(EditorIcon::Close),
            .layout = layout};
}

Core::Result<EditorEmptyStateParts> EditorEmptyState::Build(
    PrimaryWindowUITreeUpdater& tree, UI::UINodeId parent,
    const UI::UITheme& theme, const EditorEmptyStateDescriptor& desc)
{
    const bool hasAction = !desc.actionLabel.empty();
    UI::UILayoutStyle layout = desc.layout;
    layout.flexContainer.direction = UI::UIFlexDirection::Column;
    layout.flexContainer.alignItems = UI::UIAxisAlignment::Center;
    layout.flexContainer.justifyContent = UI::UIJustifyContent::Center;
    layout.flexContainer.gap.row = theme.spacing.space2;
    if (layout.padding == UI::UIEdgeSpacing{}) {
        layout.padding = UI::UIEdgeSpacing::All(theme.spacing.space5);
    }
    UI::UIElementDescriptor rootDescriptor = UI::makePanelElement(layout);
    rootDescriptor.visual.boxPaint = desc.background;
    rootDescriptor.semantics.mode = UI::UISemanticsMode::Publish;
    rootDescriptor.semantics.role = UI::UISemanticsRole::Group;
    rootDescriptor.semantics.name = desc.accessibleName;
    auto transactionResult = tree.beginBuildTransaction(
        parent, rootDescriptor,
        UI::UIComponentBuildBudget{
            .nodes = hasAction ? 4U : 3U,
            .textBytes = desc.accessibleName.size() + desc.title.size() +
                         desc.description.size() + desc.actionLabel.size(),
            .behaviors = {.activate = hasAction ? 1U : 0U},
        });
    if (!transactionResult) {
        return Core::failure(transactionResult.error());
    }
    PrimaryWindowUIBuildTransaction transaction = std::move(*transactionResult);
    EditorEmptyStateParts parts{.root = transaction.rootNodeId(), .rootLayout = layout};

    UI::UILayoutStyle titleLayout{};
    titleLayout.size.width = UI::UILayoutLength::Percent(100.0F);
    titleLayout.flexItem.shrink = 0.0F;
    UI::UIElementDescriptor title = UI::makeLabelElement(desc.title, titleLayout);
    title.textStyle = desc.titleStyle;
    title.textWrapMode = UI::UITextWrapMode::NoWrap;
    title.contentAlignment.horizontal = UI::UIAxisAlignment::Center;
    auto titleNode = transaction.createElement(parts.root, title);
    if (!titleNode) {
        return Core::failure(titleNode.error());
    }
    parts.title = *titleNode;
    if (auto status = tree.setTextOverflow(parts.title, UI::UITextOverflow::Ellipsis); !status) {
        return Core::failure(std::move(status.error()));
    }

    UI::UIElementDescriptor description = UI::makeLabelElement(desc.description, titleLayout);
    description.textStyle = desc.descriptionStyle;
    description.contentAlignment.horizontal = UI::UIAxisAlignment::Center;
    description.textWrapMode = UI::UITextWrapMode::Words;
    description.textLineClamp = {.maximumLines = 2U};
    auto descriptionNode = transaction.createElement(parts.root, description);
    if (!descriptionNode) {
        return Core::failure(descriptionNode.error());
    }
    parts.description = *descriptionNode;

    if (hasAction) {
        UI::UILayoutStyle actionLayout{};
        actionLayout.size.height = UI::UILayoutLength::Px(theme.controls.buttonHeight);
        actionLayout.minMax.maxWidth = UI::UILayoutLength::Percent(100.0F);
        actionLayout.padding = UI::UIEdgeSpacing::HorizontalVertical(theme.spacing.space4, 0.0F);
        actionLayout.flexItem.shrink = 0.0F;
        auto button = UI::makeButtonElement(desc.actionLabel, actionLayout);
        button.textWrapMode = UI::UITextWrapMode::NoWrap;
        auto action = transaction.createElement(parts.root, button);
        if (!action) {
            return Core::failure(action.error());
        }
        parts.action = *action;
        if (auto status = tree.setTextOverflow(parts.action, UI::UITextOverflow::Ellipsis); !status) {
            return Core::failure(std::move(status.error()));
        }
    }
    if (auto status = transaction.commit(); !status) {
        return Core::failure(std::move(status.error()));
    }
    return parts;
}

Core::Status EditorBreadcrumb::build(PrimaryWindowUITreeUpdater& tree, UI::UINodeId parent,
                                     const UI::UITheme& theme, const UI::UITextStyle& textStyle,
                                     UI::UILayoutStyle layout)
{
    layout.flexItem.shrink = 0.0F;
    layout.flexContainer.direction = UI::UIFlexDirection::Row;
    layout.flexContainer.alignItems = UI::UIAxisAlignment::Center;
    layout.flexContainer.gap.column = theme.spacing.space1;
    auto row = UI::makePanelElement(layout);
    row.pointerHitPolicy = UI::UIPointerHitPolicy::Ignore;
    row.semantics.mode = UI::UISemanticsMode::Automatic;
    auto build = tree.beginBuildTransaction(parent, row, {
        .nodes = 2U + links_.size() * 2U,
        .textBytes = links_.size(), // One slash per link.
        .behaviors = {.activate = links_.size()},
    });
    if (!build) {
        return Core::failure(std::move(build.error()));
    }
    const auto root = build->rootNodeId();
    EditorBreadcrumb parts{};
    parts.separatorLayout_.flexItem.shrink = 0.0F;
    parts.separatorLayout_.visibility = UI::UIVisibility::Collapsed;
    for (auto& link : parts.links_) {
        link.layout.visibility = UI::UIVisibility::Collapsed;
        link.layout.size.height = UI::UILayoutLength::Percent(100.0F);
        link.layout.minMax.minWidth = UI::UILayoutLength::Px(0.0F);
        link.layout.minMax.maxWidth = UI::UILayoutLength::Percent(35.0F);
        link.layout.padding = UI::UIEdgeSpacing::HorizontalVertical(theme.spacing.space1, 0.0F);
        auto button = UI::makeButtonElement({}, link.layout);
        button.visual.styleRole = UI::styleRoleForButtonVariant(UI::UIButtonVariant::Text);
        button.textStyle = textStyle;
        button.textStyle->color = theme.colors.primary;
        button.textWrapMode = UI::UITextWrapMode::NoWrap;
        auto action = build->createElement(root, button);
        if (!action) {
            return Core::failure(std::move(action.error()));
        }
        link.button = *action;
        if (auto status = tree.setTextOverflow(*action, UI::UITextOverflow::Ellipsis); !status) {
            return status;
        }
        auto slash = UI::makeLabelElement("/", parts.separatorLayout_);
        slash.textStyle = textStyle;
        slash.textWrapMode = UI::UITextWrapMode::NoWrap;
        slash.semantics.mode = UI::UISemanticsMode::Exclude;
        slash.pointerHitPolicy = UI::UIPointerHitPolicy::Ignore;
        auto separator = build->createElement(root, slash);
        if (!separator) {
            return Core::failure(std::move(separator.error()));
        }
        link.separator = *separator;
    }
    UI::UILayoutStyle caption{};
    caption.minMax.minWidth = UI::UILayoutLength::Px(0.0F);
    caption.flexItem.grow = 1.0F;
    caption.flexItem.shrink = 1.0F;
    caption.flexItem.basis = UI::UILayoutLength::Px(0.0F);
    auto label = UI::makeLabelElement({}, caption);
    label.textStyle = textStyle;
    label.textWrapMode = UI::UITextWrapMode::NoWrap;
    auto current = build->createElement(root, label);
    if (!current) {
        return Core::failure(std::move(current.error()));
    }
    parts.current_ = *current;
    if (auto status = tree.setTextOverflow(*current, UI::UITextOverflow::Ellipsis); !status) {
        return status;
    }
    if (auto committed = build->commit(); !committed) {
        return Core::failure(std::move(committed.error()));
    }
    *this = parts;
    return Core::success();
}

Core::Status EditorBreadcrumb::setAncestors(PrimaryWindowUITreeUpdater& tree,
                                            std::string_view root, std::string_view parent,
                                            bool abbreviated)
{
    const std::array labels{root, parent};
    for (Core::usize index = 0U; index < links_.size(); ++index) {
        auto& link = links_[index];
        const auto visibility = labels[index].empty() ? UI::UIVisibility::Collapsed
                                                      : UI::UIVisibility::Visible;
        if (link.layout.visibility != visibility) {
            auto button = link.layout;
            auto separator = separatorLayout_;
            button.visibility = separator.visibility = visibility;
            if (auto status = tree.setLayoutStyle(link.button, button); !status) {
                return status;
            }
            if (auto status = tree.setLayoutStyle(link.separator, separator); !status) {
                return status;
            }
            link.layout = button;
        }
        if (!labels[index].empty()) {
            if (auto status = tree.setText(link.button, labels[index]); !status) {
                return status;
            }
        }
    }
    return tree.setText(links_[0].separator, abbreviated ? "/ … /" : "/");
}

Core::Status EditorSearchResults::showEmpty(PrimaryWindowUITreeUpdater& tree, bool visible)
{
    const auto visibility = visible ? UI::UIVisibility::Visible : UI::UIVisibility::Collapsed;
    if (visibility == empty.rootLayout.visibility) {
        return Core::success();
    }
    auto resultsLayout = collectionLayout;
    resultsLayout.visibility = visible ? UI::UIVisibility::Collapsed : UI::UIVisibility::Visible;
    if (auto status = tree.setLayoutStyle(collection, resultsLayout); !status) {
        return status;
    }
    auto emptyLayout = empty.rootLayout;
    emptyLayout.visibility = visibility;
    if (auto status = tree.setLayoutStyle(empty.root, emptyLayout); !status) {
        return status;
    }
    empty.rootLayout = emptyLayout;
    return Core::success();
}

bool editorSearchContains(std::string_view text, std::string_view query) noexcept
{
    const auto lower = [](char ch) noexcept {
        return ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch + ('a' - 'A')) : ch;
    };
    return query.empty() || (query.size() <= text.size() &&
        std::search(text.begin(), text.end(), query.begin(), query.end(),
                    [lower](char a, char b) { return lower(a) == lower(b); }) != text.end());
}

Core::Status EditorSearchPicker::build(
    PrimaryWindowUITreeUpdater& tree, UI::UINodeId parent, const UI::UITheme& theme,
    UI::UISearchFieldParts& search, std::string_view searchName,
    UI::UIVirtualGridViewStyle style, EditorEmptyStateDescriptor empty)
{
    UI::UILayoutStyle inputLayout{};
    inputLayout.size.width = UI::UILayoutLength::Percent(100.0F);
    inputLayout.flexItem.shrink = 0.0F;
    auto field = tree.buildSearchField(parent, editorSearchFieldConfig(searchName, inputLayout));
    if (!field) {
        return Core::failure(std::move(field.error()));
    }
    search = *field;
    input_ = field->textEdit;
    auto layout = empty.layout;
    layout.flexItem.shrink = 0.0F;
    auto grid = UI::makeVirtualGridViewElement({.materializedItemCapacity = 24U}, layout);
    grid.semantics.name = searchName;
    auto collection = tree.createElement(parent, grid);
    if (!collection) {
        return Core::failure(std::move(collection.error()));
    }
    empty.layout = layout;
    empty.layout.visibility = UI::UIVisibility::Collapsed;
    auto message = EditorEmptyState::Build(tree, parent, theme, empty);
    if (!message) {
        return Core::failure(std::move(message.error()));
    }
    results_ = {.collection = *collection, .collectionLayout = layout, .empty = *message};
    if (auto status = tree.setTextEditNavigationTarget(input_, *collection); !status) {
        return status;
    }
    if (auto status = tree.setVirtualGridViewStyle(*collection, style); !status) {
        return status;
    }
    return tree.setVirtualGridViewPaint(*collection, UI::makeVirtualGridViewPaint(theme));
}

Core::u64 EditorSearchPicker::itemCount(const void* state) noexcept
{
    return static_cast<const EditorSearchPicker*>(state)->visible_.size();
}

bool EditorSearchPicker::resolveItem(const void* state, Core::u64 index,
                                     UI::UIVirtualGridViewItemDescriptor& item) noexcept
{
    const auto& self = *static_cast<const EditorSearchPicker*>(state);
    if (index >= self.visible_.size()) {
        return false;
    }
    const auto source = self.visible_[static_cast<Core::usize>(index)];
    const auto& entry = self.items_[source];
    item = {.key = source + 1U, .label = entry.label,
            .presentation = {.secondaryLabel = entry.category}};
    return true;
}

Core::Status EditorSearchPicker::open(
    PrimaryWindowUITreeUpdater& tree, std::vector<EditorPickerItem> items,
    std::optional<Core::usize> initial, bool selectFirst)
{
    if (auto status = tree.setText(input_, {}); !status) {
        return status;
    }
    if (auto status = tree.setVirtualGridViewDataSource(
            results_.collection, {.state = this, .itemCount = &itemCount, .resolveItem = &resolveItem});
        !status) {
        return status;
    }
    items_ = std::move(items);
    selected_ = initial;
    selectFirst_ = selectFirst;
    return filter(tree, {});
}

Core::Status EditorSearchPicker::close(PrimaryWindowUITreeUpdater& tree)
{
    if (auto status = tree.clearVirtualGridViewDataSource(results_.collection); !status) {
        return status;
    }
    visible_.clear();
    items_.clear();
    pendingRow_.reset();
    selected_.reset();
    query_.clear();
    return Core::success();
}

Core::Status EditorSearchPicker::filter(PrimaryWindowUITreeUpdater& tree, std::string_view query)
{
    try {
        visible_.reserve(items_.size());
        query_.assign(query);
    } catch (const std::bad_alloc&) {
        return Core::failure(Core::CoreErrorCode::OutOfMemory, "Picker filter allocation failed");
    }
    visible_.clear();
    pendingRow_.reset();
    for (Core::usize source = 0; source < items_.size(); ++source) {
        const auto& entry = items_[source];
        if (!editorSearchContains(entry.label, query_) &&
            !editorSearchContains(entry.category, query_) &&
            !editorSearchContains(entry.keywords, query_)) {
            continue;
        }
        if (selected_ == source) {
            pendingRow_ = visible_.size();
        }
        visible_.push_back(source);
    }
    if (!pendingRow_ && selectFirst_ && !visible_.empty()) {
        pendingRow_ = 0U;
    }
    selected_ = pendingRow_ ? std::optional{visible_[*pendingRow_]} : std::nullopt;
    if (auto status = results_.showEmpty(tree, visible_.empty()); !status) {
        return status;
    }
    if (auto status = tree.clearVirtualGridViewSelection(results_.collection); !status) {
        return status;
    }
    return tree.invalidateVirtualGridViewItems(results_.collection);
}

Core::Result<EditorPickerUpdate> EditorSearchPicker::update(PrimaryWindowUITreeUpdater& tree)
{
    const auto grid = results_.collection;
    auto activation = tree.takeVirtualGridViewActivation(grid);
    if (!activation) {
        return Core::failure(std::move(activation.error()));
    }
    auto text = tree.text(input_);
    if (!text) {
        return Core::failure(std::move(text.error()));
    }
    const bool changed = *text != query_;
    if (changed) {
        if (auto status = filter(tree, *text); !status) {
            return Core::failure(std::move(status.error()));
        }
    }
    auto selection = tree.virtualGridViewSelection(grid);
    if (!selection) {
        return Core::failure(std::move(selection.error()));
    }
    if (selection->hasValue() && selection->logicalIndex < visible_.size()) {
        const auto source = visible_[static_cast<Core::usize>(selection->logicalIndex)];
        if (selection->key == source + 1U) {
            const bool moved = selected_ != source;
            selected_ = source;
            pendingRow_.reset();
            return EditorPickerUpdate{
                .changed = changed || moved,
                .activated = !changed && activation->key == selection->key &&
                             activation->logicalIndex == selection->logicalIndex,
            };
        }
    }
    // An existing layout can select by logical index immediately, even if the
    // filter changed the item count. Publication updates its derived row and
    // column. Only the very first layout needs to defer selection.
    if (pendingRow_ || (changed && !visible_.empty())) {
        auto metrics = tree.virtualGridViewMetrics(grid);
        if (!metrics) {
            return Core::failure(std::move(metrics.error()));
        }
        if (metrics->logicalColumnCount != 0U) {
            if (pendingRow_) {
                if (auto status = tree.setVirtualGridViewSelectedIndex(grid, *pendingRow_); !status) {
                    return Core::failure(std::move(status.error()));
                }
            }
            if (auto status = tree.scrollVirtualGridViewToIndex(grid, pendingRow_.value_or(0U)); !status) {
                return Core::failure(std::move(status.error()));
            }
            pendingRow_.reset();
        }
    }
    return EditorPickerUpdate{.changed = changed};
}

} // namespace Tina::EditorApp::WorkspaceInternal
