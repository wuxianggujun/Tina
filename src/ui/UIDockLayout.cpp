#include <tina/ui/UIDockLayout.hpp>

#include <tina/core/base/ScopeExit.hpp>
#include <tina/ui/UIAuthoring.hpp>
#include <tina/ui/UIErrors.hpp>

#include <algorithm>
#include <cmath>

namespace Tina::UI {
namespace {
constexpr float TabHeight = 28.0F;
constexpr float Divider = 6.0F;
constexpr float MinFraction = 0.1F;

UILayoutStyle overlay(UILogicalRect box, bool visible = true) noexcept
{
    UILayoutStyle style;
    style.placement = UILayoutPlacement::Overlay;
    style.overlay.offset = {UILayoutLength::Px(box.x), UILayoutLength::Px(box.y)};
    style.size = {UILayoutLength::Px(box.width), UILayoutLength::Px(box.height)};
    if (!visible || box.width <= 0 || box.height <= 0) style.visibility = UIVisibility::Collapsed;
    style.clipDescendants = true;
    return style;
}

bool inside(UILogicalRect box, UILogicalPoint p) noexcept
{
    return p.x >= box.x && p.y >= box.y && p.x < box.x + box.width && p.y < box.y + box.height;
}

UIDockPlacement placementAt(UILogicalRect box, UILogicalPoint p) noexcept
{
    const float x = (p.x - box.x) / box.width;
    const float y = (p.y - box.y) / box.height;
    if (x < 0.22F) return UIDockPlacement::Left;
    if (x > 0.78F) return UIDockPlacement::Right;
    if (y < 0.22F) return UIDockPlacement::Top;
    if (y > 0.78F) return UIDockPlacement::Bottom;
    return UIDockPlacement::Center;
}

UILogicalRect preview(UILogicalRect rect, UIDockPlacement side) noexcept
{
    if (side == UIDockPlacement::Left || side == UIDockPlacement::Right)
    {
        rect.width *= 0.5F;
        if (side == UIDockPlacement::Right) rect.x += rect.width;
    }
    if (side == UIDockPlacement::Top || side == UIDockPlacement::Bottom)
    {
        rect.height *= 0.5F;
        if (side == UIDockPlacement::Bottom) rect.y += rect.height;
    }
    return rect;
}
} // namespace

u8 UIDockLayout::index(u64 key) const noexcept
{
    for (u8 i = 0; i < m_count; ++i) if (m_panels[i].parts.key == key) return i;
    return None;
}

const UIDockPanelParts* UIDockLayout::panel(u64 key) const noexcept
{
    const auto i = index(key);
    return i == None ? nullptr : &m_panels[i].parts;
}

bool UIDockLayout::active(u64 key) const noexcept
{
    const auto i = index(key);
    return i != None && m_groups[m_panels[i].group].active == i;
}

UILogicalRect UIDockLayout::panelRect(u64 key) const noexcept
{
    const auto i = index(key);
    return i == None ? UILogicalRect{} : m_groups[m_panels[i].group].rect;
}

Core::Status UIDockLayout::build(UITreeUpdater& tree, UINodeId parent,
    std::span<const UIDockPanel> panels, UILogicalSize size)
{
    if (mounted() || panels.empty() || panels.size() > Capacity || !std::isfinite(size.width) ||
        !std::isfinite(size.height) || size.width <= 0 || size.height <= TabHeight)
        return Core::failure(UIErrorCode::InvalidControlValue, "Invalid dock size, count or binding");
    UIComponentBuildBudget budget{.nodes = panels.size() * 2 + 2};
    for (usize i = 0; i < panels.size(); ++i)
    {
        if (!panels[i].key || panels[i].title.empty())
            return Core::failure(UIErrorCode::InvalidControlValue, "Dock panel requires a key and title");
        for (usize j = 0; j < i; ++j)
            if (panels[j].key == panels[i].key)
                return Core::failure(UIErrorCode::InvalidControlValue, "Duplicate dock panel key");
        budget.textBytes += panels[i].title.size();
    }
    UILayoutStyle layout;
    layout.size = {UILayoutLength::Px(size.width), UILayoutLength::Px(size.height)};
    layout.clipDescendants = true;
    auto container = makePanelElement(layout);
    container.pointerHitPolicy = UIPointerHitPolicy::Targetable;
    container.visual.boxPaint = makeSolidBox(rgb(0x161c26));
    auto build = tree.beginBuildTransaction(parent, container, budget);
    if (!build) return Core::failure(build.error());
    m_groups = {};
    m_panels = {};
    m_count = static_cast<u8>(panels.size());
    auto rollback = Core::makeScopeExit([this]() noexcept { m_count = 0; });
    m_size = size;
    m_groups[0] = {.used = true, .active = 0};
    updateGeometry();
    for (u8 i = 0; i < m_count; ++i)
    {
        auto& item = m_panels[i];
        item.parts.key = panels[i].key;
        auto title = makeLabelElement(panels[i].title, overlay(item.tab));
        title.textWrapMode = UITextWrapMode::NoWrap;
        title.contentAlignment = {UIAxisAlignment::Center, UIAxisAlignment::Center};
        title.pointerHitPolicy = UIPointerHitPolicy::Targetable;
        auto tab = build->createElement(build->rootNodeId(), title);
        if (!tab) return Core::failure(tab.error());
        item.parts.tab = *tab;
        auto content = build->createElement(build->rootNodeId(), makeSurfaceElement(
            {.variant = UISurfaceVariant::Filled}, overlay({0, TabHeight, size.width, size.height - TabHeight}, i == 0)));
        if (!content) return Core::failure(content.error());
        item.parts.content = *content;
    }
    auto indicator = makePanelElement(overlay({}));
    indicator.pointerHitPolicy = UIPointerHitPolicy::Ignore;
    indicator.visual.boxPaint = makeSolidBox(rgb(0x4d9bff, 90));
    auto id = build->createElement(build->rootNodeId(), indicator);
    if (!id) return Core::failure(id.error());
    m_indicator = *id;
    auto node = build->commit();
    if (!node) return Core::failure(node.error());
    if (auto status = bind(tree, *node); !status) return status;
    m_tab = m_split = None;
    m_preview = {};
    if (auto status = sync(tree); !status)
    {
        rollbackMount(tree);
        return status;
    }
    rollback.release();
    return Core::success();
}

void UIDockLayout::replaceGroup(u8 from, u8 to) noexcept
{
    m_groups[to] = m_groups[from];
    for (u8 i = 0; i < m_count; ++i) if (m_panels[i].group == from) m_panels[i].group = to;
    m_groups[from] = {};
}

void UIDockLayout::detach(u8 panelIndex) noexcept
{
    const u8 old = m_panels[panelIndex].group;
    m_panels[panelIndex].group = None;
    if (m_groups[old].active != panelIndex) return;
    for (u8 i = 0; i < m_count; ++i)
    {
        if (m_panels[i].group != old) continue;
        m_groups[old].active = i;
        return;
    }
    for (u8 i = 0; i < m_groups.size(); ++i)
    {
        const auto& group = m_groups[i];
        if (group.first != old && group.second != old) continue;
        const u8 sibling = group.first == old ? group.second : group.first;
        replaceGroup(sibling, i);
        m_groups[old] = {};
        return;
    }
}

Core::Status UIDockLayout::activate(u64 key)
{
    const u8 i = index(key);
    if (i == None) return Core::failure(UIErrorCode::InvalidControlValue, "Unknown dock panel");
    auto& group = m_groups[m_panels[i].group];
    if (group.active != i)
    {
        group.active = i;
        changed();
    }
    return Core::success();
}

Core::Status UIDockLayout::dock(u64 key, u64 target, UIDockPlacement placement, float fraction)
{
    const u8 from = index(key);
    const u8 to = index(target);
    if (from == None || to == None || from == to || placement > UIDockPlacement::Bottom ||
        !std::isfinite(fraction) || fraction < MinFraction || fraction > 1.0F - MinFraction || m_split != None)
        return Core::failure(UIErrorCode::InvalidControlValue, "Invalid dock target, placement or fraction");
    if (placement == UIDockPlacement::Center && m_panels[from].group == m_panels[to].group) return activate(key);
    detach(from);
    const u8 group = m_panels[to].group;
    if (placement == UIDockPlacement::Center)
    {
        m_panels[from].group = group;
        m_groups[group].active = from;
    }
    else
    {
        // One panel is detached, leaving at most 2*(Capacity-1)-1 used nodes.
        u8 a = 0;
        while (m_groups[a].used) ++a;
        u8 b = static_cast<u8>(a + 1);
        while (m_groups[b].used) ++b;
        replaceGroup(group, a);
        m_panels[from].group = b;
        m_groups[b] = {.used = true, .active = from};
        const bool before = placement == UIDockPlacement::Left || placement == UIDockPlacement::Top;
        m_groups[group] = {.used = true,
            .vertical = placement == UIDockPlacement::Top || placement == UIDockPlacement::Bottom,
            .fraction = before ? fraction : 1.0F - fraction, .first = before ? b : a, .second = before ? a : b};
    }
    updateGeometry();
    return Core::success();
}

void UIDockLayout::arrange(u8 index, UILogicalRect rect) noexcept
{
    auto& group = m_groups[index];
    group.rect = rect;
    if (group.first == None)
    {
        u8 count = 0;
        for (u8 i = 0; i < m_count; ++i) if (m_panels[i].group == index) ++count;
        const float width = rect.width / count;
        float x = rect.x;
        for (u8 i = 0; i < m_count; ++i)
        {
            if (m_panels[i].group != index) continue;
            m_panels[i].tab = {x, rect.y, width, (std::min)(TabHeight, rect.height)};
            x += width;
        }
        return;
    }
    auto first = rect;
    auto second = rect;
    auto& divider = group.divider;
    divider = rect;
    if (group.vertical)
    {
        divider.height = (std::min)(Divider, rect.height);
        first.height = (rect.height - divider.height) * group.fraction;
        divider.y += first.height;
        second.y = divider.y + divider.height;
        second.height -= first.height + divider.height;
    }
    else
    {
        divider.width = (std::min)(Divider, rect.width);
        first.width = (rect.width - divider.width) * group.fraction;
        divider.x += first.width;
        second.x = divider.x + divider.width;
        second.width -= first.width + divider.width;
    }
    arrange(group.first, first);
    arrange(group.second, second);
}

void UIDockLayout::updateGeometry() noexcept
{
    arrange(0, {0, 0, m_size.width, m_size.height});
    changed();
}

Core::Status UIDockLayout::sync(UITreeUpdater& tree)
{
    if (!tree.isAlive(root())) return Core::failure(UIErrorCode::InvalidNode, "Dock layout has expired");
    if (auto box = tree.committedLayoutRect(root()); box && box->size() != m_size)
    {
        m_size = box->size();
        updateGeometry();
    }
    if (revision() == m_published) return Core::success();
    for (u8 i = 0; i < m_count; ++i)
    {
        const auto& panel = m_panels[i];
        const auto& group = m_groups[panel.group];
        const bool visible = group.active == i;
        auto content = group.rect;
        content.y += TabHeight;
        content.height = (std::max)(0.0F, content.height - TabHeight);
        if (auto status = tree.setLayoutStyle(panel.parts.tab, overlay(panel.tab)); !status) return status;
        if (auto status = tree.setBoxPaint(panel.parts.tab, makeSolidBox(rgb(visible ? 0x3567ad : 0x283346))); !status)
            return status;
        if (auto status = tree.setLayoutStyle(panel.parts.content, overlay(content, visible)); !status) return status;
    }
    if (auto status = tree.setLayoutStyle(m_indicator, overlay(m_preview)); !status) return status;
    m_published = revision();
    return Core::success();
}

bool UIDockLayout::onPointer(const UIRoutedPointerEvent& event) noexcept
{
    using Kind = UIRoutedPointerEventKind;
    const auto kind = event.input().kind;
    const auto p = event.localPosition();
    if (kind == Kind::ButtonDown)
    {
        if (event.input().button != Platform::PointerButton::Primary) return false;
        m_start = p;
        for (u8 i = 0; i < m_count; ++i)
        {
            if (m_panels[i].parts.tab == event.targetNode())
            {
                m_tab = i;
                return true;
            }
        }
        for (u8 i = 0; i < m_groups.size(); ++i)
        {
            if (!m_groups[i].used || !inside(m_groups[i].divider, p)) continue;
            m_split = i;
            m_initialFraction = m_groups[i].fraction;
            return true;
        }
        return false;
    }
    if (m_split != None)
    {
        auto& group = m_groups[m_split];
        const float delta = group.vertical ? p.y - m_start.y : p.x - m_start.x;
        const float span = (group.vertical ? group.rect.height : group.rect.width) - Divider;
        group.fraction = kind == Kind::PointerCancel || span <= 0.0F ? m_initialFraction
            : std::clamp(m_initialFraction + delta / span, MinFraction, 1.0F - MinFraction);
        updateGeometry();
    }
    else if (m_tab != None)
    {
        const auto previous = m_preview;
        m_preview = {};
        const auto key = m_panels[m_tab].parts.key;
        if (std::abs(p.x - m_start.x) + std::abs(p.y - m_start.y) < 4.0F)
        {
            if (kind == Kind::ButtonUp) (void)activate(key);
        }
        else if (kind != Kind::PointerCancel)
        {
            for (u8 i = 0; i < m_count; ++i)
            {
                const auto& group = m_groups[m_panels[i].group];
                if (i == m_tab || !inside(group.rect, p)) continue;
                const auto placement = placementAt(group.rect, p);
                if (kind == Kind::ButtonUp) (void)dock(key, m_panels[i].parts.key, placement);
                else m_preview = preview(group.rect, placement);
                break;
            }
        }
        if (previous != m_preview) changed();
    }
    if (kind != Kind::Move) m_tab = m_split = None;
    return true;
}

} // namespace Tina::UI
