#pragma once

#include <tina/ui/UILayout.hpp>

namespace Tina::EditorApp::WorkspaceInternal {

// Keep the right-hand controls anchored. Give the document the spare space,
// and drop secondary readouts before truncating a running task.
struct EditorStatusBarLayout final {
    bool hasTask = false;
    bool hasCatalog = false;

    [[nodiscard]] static UI::UILayoutStyle field(float width, float showAt = 0.0F) noexcept
    {
        UI::UILayoutStyle style{};
        style.size.height = UI::UILayoutLength::Px(20.0F);
        style.flexItem.basis = UI::UILayoutLength::Px(width);
        style.minMax.minWidth = UI::UILayoutLength::Px(0.0F);
        if (showAt > 0.0F) {
            style.responsiveRules = UI::UIResponsiveLayoutRuleList::Of({
                {.maxParentWidth = showAt, .overrides = {.visibility = UI::UIVisibility::Collapsed}},
            });
        }
        return style;
    }

    [[nodiscard]] UI::UILayoutStyle document() const noexcept
    {
        auto style = field(204.0F, hasTask ? 544.0F : 0.0F);
        style.flexItem.grow = 1.0F;
        return style;
    }

    [[nodiscard]] UI::UILayoutStyle task() const noexcept
    {
        auto style = field(188.0F);
        if (!hasTask) style.visibility = UI::UIVisibility::Collapsed;
        return style;
    }

    [[nodiscard]] UI::UILayoutStyle preview() const noexcept
    {
        return field(112.0F, hasTask ? 888.0F : 692.0F);
    }

    [[nodiscard]] UI::UILayoutStyle activity() const noexcept
    {
        return field(120.0F, hasTask ? 1016.0F : 824.0F);
    }

    [[nodiscard]] UI::UILayoutStyle selection() const noexcept
    {
        // At 1280 px the two 12 px insets leave exactly 1256 px for
        // document, selection, task, preview, metrics, controls and five gaps.
        return field(220.0F, hasTask ? 1256.0F : 1064.0F);
    }

    [[nodiscard]] UI::UILayoutStyle catalog() const noexcept
    {
        auto style = field(168.0F, hasTask ? 1440.0F : 1244.0F);
        if (!hasCatalog) style.visibility = UI::UIVisibility::Collapsed;
        return style;
    }
};

} // namespace Tina::EditorApp::WorkspaceInternal
