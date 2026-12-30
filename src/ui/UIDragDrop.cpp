#include <tina/ui/UIDragDrop.hpp>

#include "detail/UIInputPrimitives.hpp"
#include <tina/ui/UIErrors.hpp>

#include <cmath>

namespace Tina::UI {
namespace {

// Only walk the physical hit branch. A stale or disabled leaf cannot expose
// a parent behind it. Delegated presses must obey the same modal barrier as
// drops, even though the normal bubble route can extend beyond the modal.
template <class Matches>
bool matchHitPath(const UIRoutedPointerEvent& event, Matches matches) noexcept
{
    const auto* path = Detail::UIRoutedPointerEventAccess::hitPath(event);
    if (!path || event.isDefaultActionPrevented()) return false;
    const auto entries = path->entries;
    u32 index = path->leaf;
    if (index >= entries.size() || entries[index].rootEntryIndex >= entries.size() ||
        entries[entries[index].rootEntryIndex].node != event.rootNode()) return false;
    for (usize depth = 0; index < entries.size() && depth < entries.size(); ++depth)
    {
        const auto& entry = entries[index];
        if (!Detail::hitEntryAllowedByModal(entry, path->modal) || !path->enabled(path->context, entry.node)) break;
        if (matches(entry)) return true;
        index = entry.parentEntryIndex;
    }
    return false;
}

} // namespace

Core::Status UIDragDrop::validate(const UIDragDropConfig& config) const
{
    if (m_tokens[0].isActive() || !std::isfinite(config.threshold) || config.threshold <= 0 ||
        !config.pick || !config.accept || !config.notify)
        return Core::failure(UIErrorCode::InvalidControlValue, "Invalid drag and drop binding");
    return Core::success();
}

void UIDragDrop::retarget(const UIRoutedPointerEvent& event) noexcept
{
    UIDragPreview next = m_drag;
    const bool accepted = matchHitPath(event, [&](const UICommittedHitEntry& entry) noexcept {
        if (!Detail::containsPointHalfOpen(entry.worldRect, next.position) ||
            !Detail::containsPointHalfOpen(entry.effectiveClip, next.position)) return false;
        next.target = entry.node;
        next.targetRect = entry.worldRect;
        return m_config.accept(m_config.state, next);
    });
    if (!accepted)
    {
        next.target = {};
        next.targetRect = {};
    }

    const bool changed = next.target != m_drag.target;
    if (changed && m_drag.target) m_config.notify(m_config.state, UIDragPhase::Leave, m_drag);
    m_drag = next;
    if (m_drag.target && (changed || event.input().kind == UIRoutedPointerEventKind::Move))
        m_config.notify(m_config.state, changed ? UIDragPhase::Enter : UIDragPhase::Over, m_drag);
}

void UIDragDrop::finish(bool drop) noexcept
{
    const bool started = m_started;
    UIDragPreview last = m_drag;
    m_drag = {};
    m_started = false;
    if (!started) return;
    if (!drop && last.target)
    {
        m_config.notify(m_config.state, UIDragPhase::Leave, last);
        last.target = {};
        last.targetRect = {};
    }
    m_config.notify(m_config.state, drop ? UIDragPhase::Drop : UIDragPhase::Cancel, last);
}

void UIDragDrop::route(UIRoutedPointerEvent& event) noexcept
{
    using Kind = UIRoutedPointerEventKind;
    constexpr auto primary = Platform::PointerButton::Primary;
    const auto& input = event.input();
    if (input.kind == Kind::ButtonDown)
    {
        if (input.button != primary || m_drag.source || event.isInputTransitionConsumed()) return;
        if (!matchHitPath(event, [&](const UICommittedHitEntry& entry) noexcept {
                return entry.node == event.currentNode();
            })) return;
        const auto payload = m_config.pick(m_config.state, event);
        if (!payload.type || !payload.key) return;

        m_drag = {payload, event.currentNode(), input.pointer, input.position, input.position, input.modifiers};
        // Let buttons arm normally. Only a real drag suppresses click on Up.
        event.capturePointer();
        (void)event.claimPointerButton(primary);
        event.consumeInputTransition();
        return;
    }

    if (!m_drag.source || input.pointer != m_drag.pointer ||
        (input.kind == Kind::ButtonUp && input.button != primary)) return;
    event.consumeInputTransition();
    if (input.kind == Kind::Move) (void)event.claimPointerButton(primary);
    else event.releasePointerCapture();
    if (input.kind == Kind::PointerCancel)
    {
        finish(false);
        return;
    }

    m_drag.position = input.position;
    m_drag.modifiers = input.modifiers;
    if (!m_started)
    {
        // Up can be the first event with a new position. Use double so even
        // extreme finite logical coordinates cannot overflow the comparison.
        const double dx = static_cast<double>(input.position.x) - m_drag.origin.x;
        const double dy = static_cast<double>(input.position.y) - m_drag.origin.y;
        const double threshold = m_config.threshold;
        if (dx * dx + dy * dy < threshold * threshold)
        {
            if (input.kind == Kind::ButtonUp) finish(false);
            return;
        }
        m_started = true;
        m_config.notify(m_config.state, UIDragPhase::Start, m_drag);
    }
    retarget(event);
    event.preventDefaultAction();
    if (input.kind == Kind::ButtonUp) finish(m_drag.target.hasValue());
}

} // namespace Tina::UI
