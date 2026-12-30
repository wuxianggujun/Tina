#pragma once

#include <tina/platform/Input.hpp>

namespace Tina::UI {

struct UIKeyModifiers final {
    bool control = false;
    bool shift = false;
    bool alt = false;
    bool super = false;

    auto operator<=>(const UIKeyModifiers&) const = default;
};

// Unknown with no modifiers represents an unbound shortcut.
struct UIShortcut final {
    Platform::Key key = Platform::Key::Unknown;
    UIKeyModifiers modifiers{};

    auto operator<=>(const UIShortcut&) const = default;
};

} // namespace Tina::UI
