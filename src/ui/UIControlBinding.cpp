#include <tina/ui/UIControlBinding.hpp>
#include <tina/ui/UIAuthoring.hpp>
#include <tina/ui/UIErrors.hpp>

namespace Tina::UI {

Core::Status UIControlBinding::bind(UITreeUpdater& tree, UINodeId node, bool wheel)
{
    using Kind = UIRoutedPointerEventKind;
    constexpr std::array kinds{Kind::ButtonDown, Kind::Move, Kind::ButtonUp, Kind::PointerCancel, Kind::Wheel};
    std::array<UIRoutedPointerListenerToken, kinds.size()> tokens{};
    for (usize i = 0; i < kinds.size(); ++i)
    {
        if (!wheel && kinds[i] == Kind::Wheel) continue;
        auto token = tree.addRoutedPointerListener({node, kinds[i], UIEventPhaseMask::Bubble | UIEventPhaseMask::Target},
            UIRoutedPointerCallback{[this](UIRoutedPointerEvent& event) noexcept { route(event); }});
        if (!token)
        {
            (void)tree.destroy(node);
            return Core::failure(token.error());
        }
        tokens[i] = std::move(*token);
    }
    m_root = node;
    m_tokens = std::move(tokens);
    m_pointer.reset();
    changed();
    return Core::success();
}

void UIControlBinding::rollbackMount(UITreeUpdater& tree) noexcept
{
    m_tokens = {};
    m_pointer.reset();
    (void)tree.destroy(m_root);
    m_root = {};
}

void UIControlBinding::route(UIRoutedPointerEvent& event) noexcept
{
    using Kind = UIRoutedPointerEventKind;
    const auto& input = event.input();
    if (input.kind == Kind::Wheel || input.kind == Kind::ButtonDown)
    {
        if (dragging() || event.isDefaultActionPrevented() || event.isInputTransitionConsumed() || !onPointer(event)) return;
        if (input.kind == Kind::ButtonDown)
        {
            m_pointer = input.pointer;
            m_button = input.button;
            event.capturePointer();
        }
    }
    else
    {
        if (m_pointer != input.pointer || (input.kind == Kind::ButtonUp && input.button != m_button)) return;
        (void)onPointer(event);
        if (input.kind != Kind::Move)
        {
            event.releasePointerCapture();
            m_pointer.reset();
        }
    }
    if (dragging()) (void)event.claimPointerButton(m_button);
    event.preventDefaultAction();
    event.consumeInputTransition();
}

} // namespace Tina::UI
