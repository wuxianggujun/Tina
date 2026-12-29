#pragma once

#include <tina/core/base/Types.hpp>
#include <tina/ui/UIMenu.hpp>

#include "UIBoundedNodeStateTable.hpp"

#include <memory_resource>
#include <span>

namespace Tina::UI::Detail {

// Write from the leaf backwards into the context's menuCapacity slots. With
// no root requested, return the full path in parent-first order. A requested
// root must be on the active path or the result is empty.
template <typename Menus>
[[nodiscard]] std::span<const UINodeId> activeMenuPath(
    const Menus& menus, std::span<UINodeId> scratch, UINodeId root = {}) noexcept
{
    usize first = scratch.size();
    for (UINodeId menu = menus.activeMenu(); menu.hasValue() && first != 0;
         menu = menus.parentMenu(menu))
    {
        scratch[--first] = menu;
        if (menu == root)
        {
            return scratch.subspan(first);
        }
    }
    return root.hasValue() ? std::span<const UINodeId>{} : scratch.subspan(first);
}

// Opening a sibling or repositioning a root keeps that parent/root open.
// A new root replaces the entire active path.
template <typename Menus>
[[nodiscard]] std::span<const UINodeId> activeMenuDescendants(
    const Menus& menus, UINodeId retained, std::span<UINodeId> scratch) noexcept
{
    const auto path = activeMenuPath(menus, scratch, retained);
    return retained.hasValue() && !path.empty() ? path.subspan(1) : path;
}

// Relinking an inactive menu still needs to dirty the menu and its old anchor.
template <typename Menus>
[[nodiscard]] std::span<const UINodeId> menuMutationBranch(
    const Menus& menus, UINodeId root, std::span<UINodeId> scratch) noexcept
{
    if (!root.hasValue() || scratch.empty())
    {
        return {};
    }
    if (menus.isOpen(root))
    {
        return activeMenuPath(menus, scratch, root);
    }
    scratch.back() = root;
    return scratch.last(1);
}

struct MenuLayoutScratch final {
    UIMenuMetrics metrics{};
};

struct MenuState final {
    UINodeId node{};
    UIMenuConfig config{};
    UINodeId anchor{};
    UINodeId parentItem{};
    UILogicalRect invocationAnchorRect{};
    UIMenuMetrics committedMetrics{};
    MenuLayoutScratch layoutScratch{};
    bool hasInvocationAnchorRect = false;
    // Exactly the menus on the path from activeMenu_ to its root are open.
    // Close a branch before detaching its parent link, even during node reset.
    bool open = false;

    void close() noexcept
    {
        open = false;
        invocationAnchorRect = {};
        hasInvocationAnchorRect = false;
    }
};

struct MenuItemState final {
    UINodeId node{};
    UIMenuItemConfig config{};
    UINodeId menu{};
    UINodeId submenu{};
    bool checked = false;
};

// Independent bounded sparse state owned by one UIContext. UIContext validates
// tree topology and coordinates dirty publication before mutating this storage.
class UIMenuStateStorage final {
  public:
    UIMenuStateStorage(usize menuCapacity, usize menuItemCapacity,
                       std::pmr::memory_resource& resource);

    [[nodiscard]] usize capacity() const noexcept;
    [[nodiscard]] usize activeMenuCount() const noexcept;
    [[nodiscard]] usize activeMenuItemCount() const noexcept;
    [[nodiscard]] usize availableMenuCount() const noexcept;
    [[nodiscard]] usize availableMenuItemCount() const noexcept;
    [[nodiscard]] bool containsMenu(UINodeId menu) const noexcept;
    [[nodiscard]] bool containsMenuItem(UINodeId item) const noexcept;
    [[nodiscard]] const MenuState* tryMenu(UINodeId menu) const noexcept;
    [[nodiscard]] MenuItemState* tryItem(UINodeId item) noexcept;
    [[nodiscard]] const MenuItemState* tryItem(UINodeId item) const noexcept;
    [[nodiscard]] MenuLayoutScratch& layoutScratchByIndex(u32 nodeIndex) noexcept;

    [[nodiscard]] bool initializeMenu(
        UINodeId menu, const UIMenuConfig& config) noexcept;
    [[nodiscard]] bool initializeMenuItem(
        UINodeId item, UINodeId menu,
        const UIMenuItemConfig& config) noexcept;
    void resetNode(u32 nodeIndex) noexcept;
    [[nodiscard]] bool releaseNode(UINodeId node) noexcept;

    [[nodiscard]] UINodeId menuForAnchor(UINodeId anchor) const noexcept;
    [[nodiscard]] UINodeId anchorForMenu(UINodeId menu) const noexcept;
    void linkAnchorValidated(UINodeId menu, UINodeId anchor) noexcept;
    [[nodiscard]] UINodeId unlinkMenu(UINodeId menu) noexcept;

    [[nodiscard]] bool hasSubmenuRelationship(UINodeId item,
                                               UINodeId submenu) const noexcept;
    [[nodiscard]] UINodeId submenuForItem(UINodeId item) const noexcept;
    [[nodiscard]] UINodeId parentItemForMenu(UINodeId menu) const noexcept;
    [[nodiscard]] UINodeId parentMenu(UINodeId menu) const noexcept;
    void linkSubmenuValidated(UINodeId item, UINodeId submenu) noexcept;
    [[nodiscard]] UINodeId unlinkSubmenuItem(UINodeId item) noexcept;
    [[nodiscard]] UINodeId unlinkSubmenuMenu(UINodeId submenu) noexcept;

    [[nodiscard]] UINodeId menuForItem(UINodeId item) const noexcept;
    [[nodiscard]] bool hasInvocationAnchorRect(UINodeId menu) const noexcept;
    [[nodiscard]] UILogicalRect invocationAnchorRect(UINodeId menu) const noexcept;
    [[nodiscard]] bool isOpen(UINodeId menu) const noexcept;
    [[nodiscard]] UINodeId rootMenu() const noexcept;
    [[nodiscard]] UINodeId activeMenu() const noexcept;
    [[nodiscard]] UINodeId activeChildMenu(UINodeId menu) const noexcept;
    // Consume the parent-first suffix staged by UIContext before any relinking.
    void closeBranchValidated(std::span<const UINodeId> branch, UINodeId retained) noexcept;
    void openValidated(UINodeId menu, const UILogicalRect* invocation) noexcept;
    [[nodiscard]] bool close(UINodeId menu) noexcept;

    [[nodiscard]] bool itemChecked(UINodeId item) const noexcept;
    [[nodiscard]] bool hasCheckedRadioPeer(UINodeId item) const noexcept;
    [[nodiscard]] bool setItemChecked(UINodeId item, bool checked) noexcept;

    void publishMetrics(u32 menuIndex) noexcept;
    [[nodiscard]] UIMenuMetrics committedMetrics(UINodeId menu) const noexcept;

  private:
    struct AnchorLink final {
        UINodeId node{};
        UINodeId menu{};
    };

    void clearInvocationAnchorRect(UINodeId menu) noexcept;
    UIBoundedNodeStateTable<MenuState> menus_;
    UIBoundedNodeStateTable<MenuItemState> items_;
    UIBoundedNodeStateTable<AnchorLink> anchors_;
    UINodeId activeMenu_{};
};

} // namespace Tina::UI::Detail
