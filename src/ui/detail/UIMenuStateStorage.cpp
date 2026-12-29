#include "UIMenuStateStorage.hpp"

#include <cassert>
#include <utility>

namespace Tina::UI::Detail {

UIMenuStateStorage::UIMenuStateStorage(usize menuCapacity,
                                       usize menuItemCapacity,
                                       std::pmr::memory_resource& resource)
    : menus_(menuCapacity, resource), items_(menuItemCapacity, resource),
      anchors_(menuCapacity, resource)
{}

usize UIMenuStateStorage::capacity() const noexcept
{
    return menus_.capacity();
}

usize UIMenuStateStorage::activeMenuCount() const noexcept
{
    return menus_.size();
}

usize UIMenuStateStorage::activeMenuItemCount() const noexcept
{
    return items_.size();
}

usize UIMenuStateStorage::availableMenuCount() const noexcept
{
    return menus_.availableCount();
}

usize UIMenuStateStorage::availableMenuItemCount() const noexcept
{
    return items_.availableCount();
}

bool UIMenuStateStorage::containsMenu(UINodeId menu) const noexcept
{
    return menus_.contains(menu);
}

bool UIMenuStateStorage::containsMenuItem(UINodeId item) const noexcept
{
    return items_.contains(item);
}

const MenuState* UIMenuStateStorage::tryMenu(UINodeId menu) const noexcept
{
    return menus_.tryGet(menu);
}

MenuItemState* UIMenuStateStorage::tryItem(UINodeId item) noexcept
{
    return const_cast<MenuItemState*>(std::as_const(*this).tryItem(item));
}

const MenuItemState* UIMenuStateStorage::tryItem(UINodeId item) const noexcept
{
    return items_.tryGet(item);
}

MenuLayoutScratch& UIMenuStateStorage::layoutScratchByIndex(u32 nodeIndex) noexcept
{
    MenuState* state = menus_.tryGetByIndex(nodeIndex);
    assert(state != nullptr);
    return state->layoutScratch;
}

bool UIMenuStateStorage::initializeMenu(UINodeId menu,
                                       const UIMenuConfig& config) noexcept
{
    assert(menu.hasValue());
    resetNode(menu.index());
    return menus_.insertOrAssign(MenuState{.node = menu, .config = config});
}

bool UIMenuStateStorage::initializeMenuItem(
    UINodeId item, UINodeId menu, const UIMenuItemConfig& config) noexcept
{
    assert(item.hasValue());
    assert(containsMenu(menu));
    resetNode(item.index());
    return items_.insertOrAssign(MenuItemState{
        .node = item,
        .config = config,
        .menu = menu,
        .checked = config.checked,
    });
}

void UIMenuStateStorage::resetNode(u32 nodeIndex) noexcept
{
    // Slot reset targets any generation. Menu, item and ordinary anchor are
    // mutually exclusive roles (see validateMenuAnchor).
    if (const auto* menu = menus_.tryGetByIndex(nodeIndex))
    {
        static_cast<void>(releaseNode(menu->node));
    }
    else if (const auto* item = items_.tryGetByIndex(nodeIndex))
    {
        static_cast<void>(releaseNode(item->node));
    }
    else if (const auto* link = anchors_.tryGetByIndex(nodeIndex))
    {
        static_cast<void>(unlinkMenu(link->menu));
    }
}

bool UIMenuStateStorage::releaseNode(UINodeId node) noexcept
{
    if (!node.hasValue())
    {
        return false;
    }
    if (containsMenu(node))
    {
        static_cast<void>(unlinkMenu(node));
        static_cast<void>(unlinkSubmenuMenu(node));
        return menus_.erase(node);
    }
    if (containsMenuItem(node))
    {
        static_cast<void>(unlinkSubmenuItem(node));
        return items_.erase(node);
    }
    if (const UINodeId menu = menuForAnchor(node); menu.hasValue())
    {
        static_cast<void>(unlinkMenu(menu));
        return true;
    }
    return false;
}

UINodeId UIMenuStateStorage::menuForAnchor(UINodeId anchor) const noexcept
{
    const AnchorLink* link = anchors_.tryGet(anchor);
    return link != nullptr ? link->menu : UINodeId{};
}

UINodeId UIMenuStateStorage::anchorForMenu(UINodeId menu) const noexcept
{
    const MenuState* state = tryMenu(menu);
    return state != nullptr ? state->anchor : UINodeId{};
}

void UIMenuStateStorage::linkAnchorValidated(UINodeId menu,
                                            UINodeId anchor) noexcept
{
    assert(containsMenu(menu));
    assert(!parentItemForMenu(menu).hasValue());
    assert(anchor.hasValue());
    static_cast<void>(unlinkMenu(menu));
    if (const UINodeId previous = menuForAnchor(anchor); previous.hasValue())
    {
        static_cast<void>(unlinkMenu(previous));
    }
    MenuState* state = menus_.tryGet(menu);
    assert(state != nullptr);
    // Each menu owns at most one link. Unlinking first guarantees a slot
    // even when every menu was anchored before this mutation.
    const bool inserted = anchors_.insertOrAssign({.node = anchor, .menu = menu});
    assert(inserted);
    static_cast<void>(inserted);
    state->anchor = anchor;
    clearInvocationAnchorRect(menu);
}

UINodeId UIMenuStateStorage::unlinkMenu(UINodeId menu) noexcept
{
    MenuState* state = menus_.tryGet(menu);
    if (state == nullptr)
    {
        return {};
    }
    const UINodeId anchor = state->anchor;
    if (anchor.hasValue())
    {
        assert(menuForAnchor(anchor) == menu);
        static_cast<void>(anchors_.erase(anchor));
    }
    state->anchor = {};
    static_cast<void>(close(menu));
    return anchor;
}

bool UIMenuStateStorage::hasSubmenuRelationship(
    UINodeId item, UINodeId submenu) const noexcept
{
    const MenuItemState* itemState = tryItem(item);
    const MenuState* menuState = tryMenu(submenu);
    return itemState != nullptr && menuState != nullptr &&
           itemState->config.kind == UIMenuItemKind::Submenu &&
           itemState->submenu == submenu && menuState->parentItem == item;
}

UINodeId UIMenuStateStorage::submenuForItem(UINodeId item) const noexcept
{
    const MenuItemState* state = tryItem(item);
    return state != nullptr && hasSubmenuRelationship(item, state->submenu)
               ? state->submenu
               : UINodeId{};
}

UINodeId UIMenuStateStorage::parentItemForMenu(UINodeId menu) const noexcept
{
    const MenuState* state = tryMenu(menu);
    return state != nullptr && hasSubmenuRelationship(state->parentItem, menu)
               ? state->parentItem
               : UINodeId{};
}

UINodeId UIMenuStateStorage::parentMenu(UINodeId menu) const noexcept
{
    return menuForItem(parentItemForMenu(menu));
}

void UIMenuStateStorage::linkSubmenuValidated(
    UINodeId item, UINodeId submenu) noexcept
{
    assert(containsMenuItem(item));
    assert(containsMenu(submenu));
    MenuItemState* itemState = tryItem(item);
    MenuState* menuState = menus_.tryGet(submenu);
    assert(itemState != nullptr && menuState != nullptr);
    assert(itemState->config.kind == UIMenuItemKind::Submenu);
    assert(!anchorForMenu(submenu).hasValue());
    static_cast<void>(unlinkSubmenuItem(item));
    static_cast<void>(unlinkSubmenuMenu(submenu));
    itemState->submenu = submenu;
    menuState->parentItem = item;
    clearInvocationAnchorRect(submenu);
}

UINodeId UIMenuStateStorage::unlinkSubmenuItem(UINodeId item) noexcept
{
    MenuItemState* itemState = tryItem(item);
    if (itemState == nullptr)
    {
        return {};
    }
    const UINodeId submenu = itemState->submenu;
    if (MenuState* menuState = menus_.tryGet(submenu);
        menuState != nullptr && menuState->parentItem == item)
    {
        static_cast<void>(close(submenu));
        menuState->parentItem = {};
    }
    itemState->submenu = {};
    return submenu;
}

UINodeId UIMenuStateStorage::unlinkSubmenuMenu(UINodeId submenu) noexcept
{
    MenuState* menuState = menus_.tryGet(submenu);
    if (menuState == nullptr)
    {
        return {};
    }
    const UINodeId item = menuState->parentItem;
    static_cast<void>(close(submenu));
    menuState->parentItem = {};
    if (MenuItemState* itemState = tryItem(item);
        itemState != nullptr && itemState->submenu == submenu)
    {
        itemState->submenu = {};
    }
    return item;
}

UINodeId UIMenuStateStorage::menuForItem(UINodeId item) const noexcept
{
    const MenuItemState* state = tryItem(item);
    return state != nullptr && containsMenu(state->menu) ? state->menu : UINodeId{};
}

bool UIMenuStateStorage::hasInvocationAnchorRect(UINodeId menu) const noexcept
{
    const MenuState* state = tryMenu(menu);
    return state != nullptr && state->hasInvocationAnchorRect;
}

UILogicalRect UIMenuStateStorage::invocationAnchorRect(UINodeId menu) const noexcept
{
    const MenuState* state = tryMenu(menu);
    return state != nullptr && state->hasInvocationAnchorRect
               ? state->invocationAnchorRect
               : UILogicalRect{};
}

void UIMenuStateStorage::clearInvocationAnchorRect(UINodeId menu) noexcept
{
    if (MenuState* state = menus_.tryGet(menu); state != nullptr)
    {
        state->invocationAnchorRect = {};
        state->hasInvocationAnchorRect = false;
    }
}

bool UIMenuStateStorage::isOpen(UINodeId menu) const noexcept
{
    const MenuState* state = tryMenu(menu);
    return state != nullptr && state->open;
}

UINodeId UIMenuStateStorage::rootMenu() const noexcept
{
    UINodeId current = activeMenu();
    UINodeId root = current;
    usize visited = 0;
    while (current.hasValue() && visited++ < menus_.capacity())
    {
        const UINodeId parent = parentMenu(current);
        if (!parent.hasValue())
        {
            break;
        }
        root = parent;
        current = parent;
    }
    return root;
}

UINodeId UIMenuStateStorage::activeMenu() const noexcept
{
    return isOpen(activeMenu_) ? activeMenu_ : UINodeId{};
}

UINodeId UIMenuStateStorage::activeChildMenu(UINodeId menu) const noexcept
{
    UINodeId child = activeMenu();
    if (child == menu || !isOpen(menu))
    {
        return {};
    }
    UINodeId parent = parentMenu(child);
    usize visited = 0;
    while (parent.hasValue() && parent != menu &&
           visited++ < menus_.capacity())
    {
        child = parent;
        parent = parentMenu(child);
    }
    return parent == menu ? child : UINodeId{};
}

void UIMenuStateStorage::closeBranchValidated(
    std::span<const UINodeId> branch, UINodeId retained) noexcept
{
    assert(branch.empty() ? activeMenu_ == retained : branch.back() == activeMenu_);
    assert(branch.empty() || parentMenu(branch.front()) == retained);
    for (auto it = branch.rbegin(); it != branch.rend(); ++it)
    {
        MenuState* state = menus_.tryGet(*it);
        assert(state != nullptr && state->open);
        state->close();
    }
    assert(!retained.hasValue() || isOpen(retained));
    activeMenu_ = retained;
}

void UIMenuStateStorage::openValidated(
    UINodeId menu, const UILogicalRect* invocation) noexcept
{
    assert(activeMenu_ == menu || activeMenu_ == parentMenu(menu));
    MenuState* state = menus_.tryGet(menu);
    assert(state != nullptr);
    assert(invocation == nullptr || !state->parentItem.hasValue());
    state->invocationAnchorRect = invocation != nullptr ? *invocation : UILogicalRect{};
    state->hasInvocationAnchorRect = invocation != nullptr;
    state->open = true;
    activeMenu_ = menu;
}

bool UIMenuStateStorage::close(UINodeId menu) noexcept
{
    if (!isOpen(menu))
    {
        clearInvocationAnchorRect(menu);
        return false;
    }
    UINodeId current = activeMenu();
    UINodeId nextActive{};
    usize visited = 0;
    while (current.hasValue() && visited++ < menus_.capacity())
    {
        MenuState* currentState = menus_.tryGet(current);
        if (currentState == nullptr)
        {
            activeMenu_ = {};
            break;
        }
        currentState->close();
        const UINodeId parent = parentMenu(current);
        if (current == menu)
        {
            nextActive = isOpen(parent) ? parent : UINodeId{};
            break;
        }
        current = parent;
    }
    activeMenu_ = nextActive;
    return true;
}

bool UIMenuStateStorage::itemChecked(UINodeId item) const noexcept
{
    const MenuItemState* state = tryItem(item);
    return state != nullptr && state->checked;
}

bool UIMenuStateStorage::hasCheckedRadioPeer(UINodeId item) const noexcept
{
    const MenuItemState* state = tryItem(item);
    if (state == nullptr || state->config.kind != UIMenuItemKind::Radio)
    {
        return false;
    }
    for (const MenuItemState& peer : items_.states())
    {
        if (peer.node != item && peer.menu == state->menu && peer.checked &&
            peer.config.kind == UIMenuItemKind::Radio &&
            peer.config.radioGroup == state->config.radioGroup)
        {
            return true;
        }
    }
    return false;
}

bool UIMenuStateStorage::setItemChecked(UINodeId item, bool checked) noexcept
{
    MenuItemState* state = tryItem(item);
    if (state == nullptr || state->checked == checked)
    {
        return false;
    }
    state->checked = checked;
    return true;
}

void UIMenuStateStorage::publishMetrics(u32 menuIndex) noexcept
{
    MenuState* state = menus_.tryGetByIndex(menuIndex);
    assert(state != nullptr);
    state->committedMetrics = state->layoutScratch.metrics;
}

UIMenuMetrics UIMenuStateStorage::committedMetrics(UINodeId menu) const noexcept
{
    const MenuState* state = tryMenu(menu);
    return state != nullptr ? state->committedMetrics : UIMenuMetrics{};
}

} // namespace Tina::UI::Detail
