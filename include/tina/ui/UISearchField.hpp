#pragma once

#include <tina/core/error/Result.hpp>
#include <tina/ui/UIComponentBuild.hpp>
#include <tina/ui/UIIcon.hpp>
#include <tina/ui/UILayout.hpp>
#include <tina/ui/UINodeId.hpp>

#include <optional>
#include <string_view>

namespace Tina::UI {

// A single-line query editor with an optional decorative icon and a named
// Clear action. Applications can use the text fallback without an icon atlas.
struct UISearchFieldConfig final {
    std::string_view accessibleName{};
    std::string_view value{};
    std::string_view clearLabel = "Clear search";
    std::optional<UIIconContent> leadingIcon{};
    std::optional<UIIconContent> clearIcon{};
    UILayoutStyle layout{};
    bool enabled = true;
};

struct UISearchFieldParts final {
    UINodeId root{};
    UINodeId icon{};
    UINodeId textEdit{};
    UINodeId clearButton{};
    UINodeId tooltip{};
    // The owner binds clearButton with setButtonAction, then applies the
    // clear request in Update. Preserve this layout when toggling visibility.
    UILayoutStyle clearLayout{};
};

[[nodiscard]] Core::Result<UIComponentBuildBudget>
requiredSearchFieldBuildBudget(const UISearchFieldConfig& config) noexcept;

} // namespace Tina::UI
