#pragma once

#include <tina/ui/UICommittedHit.hpp>
#include <tina/ui/UIEventRouting.hpp>
#include <tina/ui/UIFocus.hpp>

#include "UILayoutPrimitives.hpp"
#include "UIPointerRoutePath.hpp"
#include <cmath>
#include <span>

namespace Tina::UI::Detail {

// Borrowed for one dispatch. Capture redirects the route, but a drag still
// needs the physical leaf and its ancestors from the original point query.
struct UIPointerHitPath final {
    std::span<const UICommittedHitEntry> entries;
    u32 leaf;
    u32 modal;
    const void* context;
    bool (*enabled)(const void*, UINodeId) noexcept;
};

[[nodiscard]] constexpr bool isValidPointerHitPolicy(
    UIPointerHitPolicy policy) noexcept
{
    switch (policy)
    {
    case UIPointerHitPolicy::Ignore:
    case UIPointerHitPolicy::Targetable:
        return true;
    }
    return false;
}

[[nodiscard]] constexpr bool isValidFocusScopeMode(UIFocusScopeMode mode) noexcept
{
    return mode == UIFocusScopeMode::None || mode == UIFocusScopeMode::Contain;
}

[[nodiscard]] constexpr bool isValidRoutedPointerEventKind(
    UIRoutedPointerEventKind kind) noexcept
{
    switch (kind)
    {
    case UIRoutedPointerEventKind::Move:
    case UIRoutedPointerEventKind::ButtonDown:
    case UIRoutedPointerEventKind::ButtonUp:
    case UIRoutedPointerEventKind::Wheel:
    case UIRoutedPointerEventKind::PointerCancel:
        return true;
    }
    return false;
}

[[nodiscard]] constexpr bool isValidEventPhaseMask(UIEventPhaseMask phases) noexcept
{
    const auto bits = static_cast<u8>(phases);
    const auto allBits = static_cast<u8>(UIEventPhaseMask::All);
    return bits != 0 && (bits & static_cast<u8>(~allBits)) == 0;
}

[[nodiscard]] constexpr UIEventPhaseMask phaseMaskFor(UIEventPhase phase) noexcept
{
    switch (phase)
    {
    case UIEventPhase::Capture:
        return UIEventPhaseMask::Capture;
    case UIEventPhase::Target:
        return UIEventPhaseMask::Target;
    case UIEventPhase::Bubble:
        return UIEventPhaseMask::Bubble;
    }
    return UIEventPhaseMask::None;
}

[[nodiscard]] constexpr u32 findHitEntryIndex(
    UINodeId node, std::span<const UICommittedHitEntry> entries) noexcept
{
    for (u32 index = 0; index < entries.size(); ++index)
    {
        if (entries[index].node == node)
        {
            return index;
        }
    }
    return InvalidUIHitEntryIndex;
}

[[nodiscard]] constexpr u32 findHitEntryIndex(
    UINodeId node, std::span<const UICommittedHitEntry> entries,
    std::span<const u32> hitIndexByNode) noexcept
{
    if (!node.hasValue())
    {
        return InvalidUIHitEntryIndex;
    }
    // A rejected publication can leave candidate indices in scratch. Validate
    // the full ID against the published buffer before trusting the hint.
    const u32 hint = node.index() < hitIndexByNode.size() ? hitIndexByNode[node.index()] : InvalidUIHitEntryIndex;
    return hint < entries.size() && entries[hint].node == node ? hint : findHitEntryIndex(node, entries);
}

struct UIActiveMenuPointerHit final {
    UINodeId root{};
    u32 surfaceEntryIndex = InvalidUIHitEntryIndex;
    bool targetsActiveMenu = false;
    bool occludesTarget = false;
};

// Active menus paint parent first. Walk the other way so the first surface
// containing the pointer wins, even over a targetable item in a lower menu.
template <typename MenuStorage>
[[nodiscard]] UIActiveMenuPointerHit inspectActiveMenuPointer(
    const MenuStorage& menus, std::span<const UICommittedHitEntry> entries,
    std::span<const u32> hitIndexByNode, UILogicalPoint point, UINodeId target) noexcept
{
    UIActiveMenuPointerHit hit{};
    UINodeId menu = menus.activeMenu();
    if (!menu.hasValue())
    {
        return hit;
    }
    // MenuItem is a direct leaf, so a single generation-checked owner lookup
    // covers every possible descendant of a Menu.
    const UINodeId owner = menus.menuForItem(target);
    for (usize visited = 0; menu.hasValue() && visited < menus.capacity(); ++visited)
    {
        hit.root = menu;
        const bool targetsMenu = menu == target || menu == owner;
        hit.targetsActiveMenu |= targetsMenu;
        if (hit.surfaceEntryIndex == InvalidUIHitEntryIndex)
        {
            const u32 index = findHitEntryIndex(menu, entries, hitIndexByNode);
            if (index < entries.size() && containsPointHalfOpen(entries[index].worldRect, point) &&
                containsPointHalfOpen(entries[index].effectiveClip, point))
            {
                hit.surfaceEntryIndex = index;
                hit.occludesTarget = !targetsMenu;
            }
        }
        menu = menus.parentMenu(menu);
    }
    return hit;
}

[[nodiscard]] constexpr bool hitEntryIsWithinScope(
    u32 entryIndex, u32 scopeEntryIndex,
    std::span<const UICommittedHitEntry> entries) noexcept
{
    if (scopeEntryIndex == InvalidUIHitEntryIndex)
    {
        return true;
    }
    usize visited = 0;
    while (entryIndex != InvalidUIHitEntryIndex && entryIndex < entries.size())
    {
        if (entryIndex == scopeEntryIndex)
        {
            return true;
        }
        entryIndex = entries[entryIndex].parentEntryIndex;
        if (++visited > entries.size())
        {
            return false;
        }
    }
    return false;
}

// A parent always precedes its children. Jump over ordinary containers and
// stop at the root (or a malformed link) without visiting unrelated entries.
[[nodiscard]] constexpr u32 enclosingModalEntryIndex(
    u32 modal, std::span<const UICommittedHitEntry> entries) noexcept
{
    if (modal < entries.size())
    {
        const u32 parent = entries[modal].parentEntryIndex;
        if (parent < modal && entries[parent].modalScopeEntryIndex <= parent)
        {
            return entries[parent].modalScopeEntryIndex;
        }
    }
    return InvalidUIHitEntryIndex;
}

[[nodiscard]] constexpr bool hitEntryAllowedByModal(
    const UICommittedHitEntry& entry, u32 activeModalEntryIndex) noexcept
{
    return activeModalEntryIndex == InvalidUIHitEntryIndex ||
           entry.modalScopeEntryIndex == activeModalEntryIndex;
}

[[nodiscard]] constexpr bool hitEntryAllowsPointerInteraction(
    u32 entryIndex, std::span<const UICommittedHitEntry> entries,
    u32 activeModalEntryIndex) noexcept
{
    return entryIndex < entries.size() &&
           entries[entryIndex].policy == UIPointerHitPolicy::Targetable &&
           hitEntryAllowedByModal(entries[entryIndex], activeModalEntryIndex);
}

[[nodiscard]] constexpr bool hitEntryAllowsPointerCapture(
    u32 entryIndex, std::span<const UICommittedHitEntry> entries,
    u32 activeModalEntryIndex) noexcept
{
    return entryIndex < entries.size() &&
           hitEntryAllowedByModal(entries[entryIndex], activeModalEntryIndex);
}

[[nodiscard]] constexpr bool hitEntryAllowsKeyboardFocus(
    u32 entryIndex, std::span<const UICommittedHitEntry> entries,
    u32 activeModalEntryIndex) noexcept
{
    return hitEntryAllowsPointerInteraction(
               entryIndex, entries, activeModalEntryIndex) &&
           hasBehavior(entries[entryIndex].behaviors,
                       UIElementBehavior::Focusable);
}

[[nodiscard]] inline UIPointerHitQueryResult queryCommittedPointerHit(
    UICommittedHitView hit, UILogicalPoint point) noexcept
{
    const std::span<const UICommittedHitEntry> entries = hit.entries();
    UIPointerHitQueryResult result{
        .structureRevision = hit.structureRevision(),
        .layoutRevision = hit.layoutRevision(),
        .paintOrderRevision = hit.paintOrderRevision(),
        .hitRevision = hit.hitRevision(),
        .modalBarrierActive = hit.activeModalEntryIndex() < entries.size(),
    };
    if (!std::isfinite(point.x) || !std::isfinite(point.y))
    {
        return result;
    }

    for (usize reverseIndex = entries.size(); reverseIndex > 0; --reverseIndex)
    {
        ++result.visitedEntryCount;
        const usize entryIndex = reverseIndex - 1;
        const UICommittedHitEntry& entry = entries[entryIndex];
        if ((result.modalBarrierActive &&
             !hitEntryAllowedByModal(entry, hit.activeModalEntryIndex())) ||
            entry.policy != UIPointerHitPolicy::Targetable ||
            !containsPointHalfOpen(entry.worldRect, point) ||
            !containsPointHalfOpen(entry.effectiveClip, point) ||
            entry.rootEntryIndex >= entries.size())
        {
            continue;
        }

        result.target = pointerHitTargetForEntry(
            entries, static_cast<u32>(entryIndex));
        return result;
    }
    return result;
}

} // namespace Tina::UI::Detail
