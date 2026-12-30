#include "detail/UIContextImpl.hpp"

#include <tina/ui/UIErrors.hpp>

#include <algorithm>
#include <array>
#include <string_view>

namespace Tina::UI {
namespace {
using Key = Platform::Key;
constexpr std::string_view KeyNames[]{
    "Unbound", "Space", "'", ",", "-", ".", "/", "0",
    "1", "2", "3", "4", "5", "6", "7", "8",
    "9", ";", "=", "A", "B", "C", "D", "E",
    "F", "G", "H", "I", "J", "K", "L", "M",
    "N", "O", "P", "Q", "R", "S", "T", "U",
    "V", "W", "X", "Y", "Z", "[", "\\", "]",
    "`", "Escape", "Enter", "Tab", "Backspace", "Insert", "Delete", "Right",
    "Left", "Down", "Up", "Page Up", "Page Down", "Home", "End", "Caps Lock",
    "Scroll Lock", "Num Lock", "Print Screen", "Pause", "F1", "F2", "F3", "F4",
    "F5", "F6", "F7", "F8", "F9", "F10", "F11", "F12",
    "Num 0", "Num 1", "Num 2", "Num 3", "Num 4", "Num 5", "Num 6", "Num 7",
    "Num 8", "Num 9", "Num .", "Num /", "Num *", "Num -", "Num +", "Num Enter",
    "Num =", "Left Shift", "Left Ctrl", "Left Alt", "Left Super", "Right Shift", "Right Ctrl", "Right Alt",
    "Right Super", "Menu",
};
static_assert(std::size(KeyNames) == Platform::KeyCount);

bool modifier(Key key) noexcept { return key >= Key::LeftShift && key <= Key::RightSuper; }

struct ShortcutLabel final {
    std::array<char, 48> bytes{};
    usize size = 0;
    void append(std::string_view part) noexcept
    {
        std::copy(part.begin(), part.end(), bytes.begin() + size);
        size += part.size();
    }
    std::string_view view() const noexcept { return {bytes.data(), size}; }
};

Core::Result<ShortcutLabel> formatShortcut(UIShortcut value)
{
    if (value.key >= Key::Count || modifier(value.key) || value.key == Key::Escape || value.key == Key::Tab ||
        (value.key == Key::Unknown && value.modifiers != UIKeyModifiers{}) ||
        ((value.key == Key::Delete || value.key == Key::Backspace) && value.modifiers == UIKeyModifiers{}))
        return Core::failure(UIErrorCode::InvalidControlValue, "Reserved or invalid shortcut key");
    ShortcutLabel label;
    if (value.modifiers.control) label.append("Ctrl+");
    if (value.modifiers.alt) label.append("Alt+");
    if (value.modifiers.shift) label.append("Shift+");
    if (value.modifiers.super) label.append("Super+");
    label.append(KeyNames[static_cast<usize>(value.key)]);
    return label;
}
} // namespace

Core::Result<UINodeId> UITreeUpdater::buildShortcutField(UINodeId parent, UIShortcut value, UILayoutStyle layout)
{
    auto label = formatShortcut(value);
    if (!label) return Core::failure(label.error());
    auto node = createElement(parent, makeButtonElement(label->view(), layout));
    if (node) m_context->m_impl->nodes.tryGet(node->storageId())->shortcut = value;
    return node;
}

Core::Result<UIShortcut> UITreeUpdater::shortcutValue(UINodeId field) const
{
    if (m_context == nullptr) return Core::failure(UIErrorCode::WrongContext, "Unbound shortcut field");
    if (auto status = m_context->m_impl->ensureOwnerThread(); !status) return Core::failure(status.error());
    if (!isAlive(field)) return Core::failure(UIErrorCode::InvalidNode, "Invalid shortcut field");
    const auto& value = m_context->m_impl->nodes.tryGet(field.storageId())->shortcut;
    if (!value) return Core::failure(UIErrorCode::InvalidControlValue, "Expected shortcut field");
    return *value;
}

Core::Status UITreeUpdater::setShortcutValue(UINodeId field, UIShortcut value)
{
    if (auto current = shortcutValue(field); !current) return Core::failure(current.error());
    auto label = formatShortcut(value);
    if (!label) return Core::failure(label.error());
    if (auto status = setText(field, label->view()); !status) return status;
    m_context->m_impl->nodes.tryGet(field.storageId())->shortcut = value;
    return Core::success();
}

Core::Result<bool> UIInputRouter::routeShortcutKey(Key key, bool pressed, UIKeyModifiers modifiers)
{
    auto& impl = *m_context->m_impl;
    if (auto status = impl.ensureOwnerThread(); !status) return Core::failure(status.error());
    if (impl.routeDispatchDepth != 0)
        return Core::failure(UIErrorCode::PointerRouteAlreadyInProgress, "Cannot record during pointer routing");
    if (key == Key::Unknown || key >= Key::Count || key == Key::Tab) return false;
    const usize index = static_cast<usize>(key);
    if (impl.shortcutKeys[index])
    {
        if (!pressed) impl.shortcutKeys[index] = false;
        return true;
    }
    const UINodeId field = impl.defaultActionFocusButton;
    if (!pressed || !impl.contains(field)) return false;
    auto* record = impl.recordByIndex(field.index());
    if (!record->shortcut || !impl.isNodeEnabled(field) || !impl.isCommittedKeyboardFocusCandidate(field)) return false;
    if (!modifier(key))
    {
        if (key != Key::Escape)
        {
            UIShortcut value{key, modifiers};
            if ((key == Key::Delete || key == Key::Backspace) && modifiers == UIKeyModifiers{}) value = {};
            auto label = formatShortcut(value);
            if (!label) return Core::failure(label.error());
            if (auto status = impl.setTextFromUpdater(impl.idForIndex(record->rootIndex), field, label->view()); !status)
                return Core::failure(status.error());
            record->shortcut = value;
        }
        if (auto status = clearFocus(); !status) return Core::failure(status.error());
    }
    impl.shortcutKeys[index] = true;
    return true;
}

} // namespace Tina::UI
