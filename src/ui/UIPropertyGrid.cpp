#include <tina/ui/UIPropertyGrid.hpp>
#include "detail/UINumberFieldStep.hpp"

#include <tina/ui/UIAuthoring.hpp>
#include <tina/ui/UIErrors.hpp>

#include <algorithm>
#include <cmath>

namespace Tina::UI {
namespace {
using Length = UILayoutLength;
constexpr std::array<std::string_view, 4> Axes{"X", "Y", "Z", "W"};

UILayoutStyle leading(float width)
{
    UILayoutStyle layout;
    layout.size.width = Length::Px(width);
    layout.flexItem.shrink = 0.0F;
    return layout;
}

UIElementDescriptor caption(std::string_view text, float width, bool handle)
{
    auto label = makeLabelElement(text, leading(width));
    label.textWrapMode = UITextWrapMode::NoWrap;
    label.contentAlignment.vertical = UIAxisAlignment::Center;
    label.pointerHitPolicy = handle ? UIPointerHitPolicy::Targetable : UIPointerHitPolicy::Ignore;
    if (handle) label.visual.styleRole = UIStyleRoleId::BadgeAccent;
    return label;
}

u8 dimensions(UIPropertyKind kind) noexcept
{
    return kind <= UIPropertyKind::Vector4 ? static_cast<u8>(static_cast<u8>(kind) + 1) : 0;
}
} // namespace

Core::Status UIPropertyGrid::buildVectorField(UITreeUpdater& tree, UINodeId parent,
    const UIVectorFieldConfig& config, UILayoutStyle layout)
{
    if (config.dimensions < 2 || config.dimensions > 4)
        return Core::failure(UIErrorCode::InvalidControlValue, "Vector fields require 2 to 4 axes");
    const UIProperty row{.key = 1, .label = config.label,
        .kind = static_cast<UIPropertyKind>(config.dimensions - 1), .values = config.values,
        .spec = config.spec, .pixelsPerStep = config.pixelsPerStep, .enabled = config.enabled};
    return build(tree, parent, {&row, 1}, layout);
}

Core::Status UIPropertyGrid::buildDragNumberField(UITreeUpdater& tree, UINodeId parent,
    const UIDragNumberFieldConfig& config, UILayoutStyle layout)
{
    const UIProperty row{.key = 1, .label = config.label, .values = {config.value},
        .spec = config.spec, .pixelsPerStep = config.pixelsPerStep, .enabled = config.enabled};
    return build(tree, parent, {&row, 1}, layout);
}

Core::Status UIPropertyGrid::build(UITreeUpdater& tree, UINodeId parent, std::span<const UIProperty> rows,
                                   UILayoutStyle layout, float labelWidth)
{
    if (mounted() || rows.empty() || rows.size() > Capacity || !std::isfinite(labelWidth) || labelWidth <= 0.0F)
        return Core::failure(UIErrorCode::InvalidControlValue, "Invalid property grid size or already mounted");
    UIComponentBuildBudget budget{.nodes = 1};
    for (usize i = 0; i < rows.size(); ++i)
    {
        const auto& row = rows[i];
        const auto count = dimensions(row.kind);
        if (!row.key || row.label.empty() || row.kind > UIPropertyKind::Text ||
            (count && (!std::isfinite(row.pixelsPerStep) || row.pixelsPerStep <= 0.0F)))
            return Core::failure(UIErrorCode::InvalidControlValue, "Invalid property row");
        for (usize j = 0; j < i; ++j)
            if (rows[j].key == row.key) return Core::failure(UIErrorCode::InvalidControlValue, "Duplicate property key");
        budget.nodes += 2;
        budget.textBytes += row.label.size();
        if (count == 0)
        {
            ++budget.nodes;
            budget.textBytes += row.label.size();
            if (row.kind == UIPropertyKind::Toggle)
            {
                ++budget.behaviors.activate;
                ++budget.behaviors.toggle;
            }
            else
            {
                ++budget.behaviors.textInput;
                budget.textBytes += row.text.size();
            }
        }
        for (u8 axis = 0; axis < count; ++axis)
        {
            auto number = synchronizeNumberFieldValue(row.values[axis], row.spec);
            if (!number) return Core::failure(number.error());
            budget.nodes += count > 1 ? 2 : 1;
            ++budget.behaviors.textInput;
            budget.textBytes += number->text.size + row.label.size() + (count > 1 ? 2 : 0);
        }
    }
    layout.flexContainer.direction = UIFlexDirection::Column;
    layout.flexContainer.gap.row = 4.0F;
    auto build = tree.beginBuildTransaction(parent, makePanelElement(layout), budget);
    if (!build) return Core::failure(build.error());
    m_count = 0;
    for (usize i = 0; i < rows.size(); ++i)
    {
        const auto& input = rows[i];
        auto& row = m_rows[i];
        row = {};
        row.spec = input.spec;
        row.enabled = input.enabled;
        row.pixelsPerStep = input.pixelsPerStep;
        auto& parts = row.parts;
        parts.key = input.key;
        parts.kind = input.kind;
        parts.dimensions = dimensions(input.kind);
        UILayoutStyle rowLayout;
        rowLayout.size.height = Length::Px(30.0F);
        rowLayout.flexContainer.direction = UIFlexDirection::Row;
        rowLayout.flexContainer.gap.column = 4.0F;
        rowLayout.flexItem.shrink = 0.0F;
        auto panel = build->createElement(build->rootNodeId(), makePanelElement(rowLayout));
        if (!panel) return Core::failure(panel.error());
        parts.row = *panel;
        auto label = build->createElement(*panel, caption(input.label, labelWidth, input.enabled && parts.dimensions == 1));
        if (!label) return Core::failure(label.error());
        if (parts.dimensions == 1) parts.handles[0] = *label;
        UILayoutStyle editLayout;
        editLayout.flexItem.grow = 1;
        editLayout.flexItem.basis = Length::Px(0);
        for (u8 axis = 0; axis < (std::max)(parts.dimensions, u8{1}); ++axis)
        {
            UIElementDescriptor edit;
            if (parts.dimensions > 0)
            {
                if (parts.dimensions > 1)
                {
                    auto handle = build->createElement(*panel, caption(Axes[axis], 20.0F, input.enabled));
                    if (!handle) return Core::failure(handle.error());
                    parts.handles[axis] = *handle;
                }
                auto number = synchronizeNumberFieldValue(input.values[axis], input.spec);
                if (!number) return Core::failure(number.error());
                row.values[axis] = number->value;
                edit = makeTextEditElement(number->text.view(), editLayout);
                edit.enabled = input.enabled;
                edit.semantics.name = input.label;
                if (parts.dimensions > 1) edit.semantics.description = Axes[axis];
                auto editor = build->createElement(*panel, edit);
                if (!editor) return Core::failure(editor.error());
                parts.editors[axis] = *editor;
            }
            else
            {
                edit = input.kind == UIPropertyKind::Toggle ? makeCheckboxElement(leading(28.0F))
                                                           : makeTextEditElement(input.text, editLayout);
                edit.enabled = input.enabled;
                edit.semantics.name = input.label;
                auto editor = build->createElement(*panel, edit);
                if (!editor) return Core::failure(editor.error());
                parts.editors[0] = *editor;
            }
        }
    }
    auto result = build->commit();
    if (!result) return Core::failure(result.error());
    for (usize i = 0; i < rows.size(); ++i)
    {
        if (rows[i].kind != UIPropertyKind::Toggle || !rows[i].checked) continue;
        if (auto status = tree.setChecked(m_rows[i].parts.editors[0], true); !status)
        {
            (void)tree.destroy(*result);
            return status;
        }
    }
    if (auto status = bind(tree, *result); !status) return status;
    m_count = rows.size();
    m_editing = {};
    m_textRevision = tree.textActivityRevision();
    m_pendingDrag = false;
    return Core::success();
}

const UIPropertyParts* UIPropertyGrid::find(u64 key) const noexcept
{
    for (usize i = 0; i < m_count; ++i)
        if (m_rows[i].parts.key == key) return &m_rows[i].parts;
    return nullptr;
}

UIPropertyGrid::Row* UIPropertyGrid::rowFor(u64 key) noexcept
{
    for (usize i = 0; i < m_count; ++i)
        if (m_rows[i].parts.key == key) return &m_rows[i];
    return nullptr;
}

Core::Result<float> UIPropertyGrid::value(u64 key, u8 axis) const
{
    for (usize i = 0; i < m_count; ++i)
        if (m_rows[i].parts.key == key && axis < m_rows[i].parts.dimensions) return m_rows[i].values[axis];
    return Core::failure(UIErrorCode::InvalidControlValue, "Unknown numeric property or axis");
}

Core::Status UIPropertyGrid::setValue(UITreeUpdater& tree, u64 key, u8 axis, float value)
{
    auto* row = rowFor(key);
    if (row == nullptr || axis >= row->parts.dimensions)
        return Core::failure(UIErrorCode::InvalidControlValue, "Unknown numeric property or axis");
    auto canonical = synchronizeNumberFieldValue(value, row->spec);
    if (!canonical) return Core::failure(canonical.error());
    if (auto status = tree.setText(row->parts.editors[axis], canonical->text.view()); !status) return status;
    if (row->values[axis] != canonical->value) changed();
    row->values[axis] = canonical->value;
    row->dirty &= static_cast<u8>(~(1u << axis));
    return Core::success();
}

Core::Status UIPropertyGrid::commitText(UITreeUpdater& tree, u64 key, u8 axis)
{
    auto* row = rowFor(key);
    if (row == nullptr || axis >= row->parts.dimensions)
        return Core::failure(UIErrorCode::InvalidControlValue, "Unknown numeric property or axis");
    auto text = tree.text(row->parts.editors[axis]);
    if (!text) return Core::failure(text.error());
    auto parsed = parseNumberFieldValue(*text, row->spec);
    if (!parsed) return Core::failure(parsed.error());
    return setValue(tree, key, axis, *parsed);
}

Core::Status UIPropertyGrid::sync(UITreeUpdater& tree)
{
    if (!tree.isAlive(root())) return Core::failure(UIErrorCode::InvalidNode, "Property grid has expired");
    auto focused = tree.focusedNode();
    if (!focused) return Core::failure(focused.error());
    const auto textRevision = tree.textActivityRevision();
    const bool textChanged = textRevision != m_textRevision;
    if (!m_pendingDrag && !textChanged && *focused == m_editing) return Core::success();
    for (usize i = 0; i < m_count; ++i)
    {
        auto& row = m_rows[i];
        for (u8 axis = 0; axis < row.parts.dimensions; ++axis)
        {
            const auto editor = row.parts.editors[axis];
            if ((row.dirty & (1u << axis)) != 0)
            {
                if (auto status = setValue(tree, row.parts.key, axis, row.values[axis]); !status) return status;
            }
            else
            {
                // Focus may enter and leave several fields in one input batch.
                // Only inspect changed fields and the field that just lost focus.
                const auto activity = textChanged ? tree.textActivitySince(editor, m_textRevision)
                                                  : UITreeUpdater::TextActivity::None;
                if (activity == UITreeUpdater::TextActivity::None &&
                    (m_editing != editor || *focused == editor)) continue;
                auto text = tree.text(editor);
                if (!text) return Core::failure(text.error());
                auto parsed = parseNumberFieldValue(*text, row.spec);
                if (*focused != editor || activity == UITreeUpdater::TextActivity::Submitted)
                {
                    const float value = parsed ? *parsed : row.values[axis];
                    if (auto status = setValue(tree, row.parts.key, axis, value); !status) return status;
                }
                else if (parsed && row.values[axis] != *parsed)
                {
                    row.values[axis] = *parsed;
                    changed();
                }
            }
        }
    }
    m_editing = *focused;
    m_textRevision = textRevision;
    m_pendingDrag = false;
    return Core::success();
}

bool UIPropertyGrid::onPointer(const UIRoutedPointerEvent& event) noexcept
{
    using Kind = UIRoutedPointerEventKind;
    const auto& input = event.input();
    if (input.kind == Kind::ButtonDown)
    {
        if (input.button != Platform::PointerButton::Primary) return false;
        for (usize i = 0; i < m_count; ++i)
        {
            const auto& row = m_rows[i];
            if (!row.enabled) continue;
            for (u8 axis = 0; axis < row.parts.dimensions; ++axis)
            {
                if (event.targetNode() != row.parts.handles[axis]) continue;
                m_dragRow = i;
                m_axis = axis;
                m_startX = input.position.x;
                m_original = row.values[axis];
                return true;
            }
        }
        return false;
    }
    auto& row = m_rows[m_dragRow];
    const double scale = input.modifiers.shift ? 0.1 : input.modifiers.control ? 10.0 : 1.0;
    const double steps = (static_cast<double>(input.position.x) - m_startX) * scale / row.pixelsPerStep;
    const auto count = static_cast<i32>(std::clamp(std::trunc(steps), -2147483647.0, 2147483647.0));
    auto next = Detail::steppedNumber(m_original, count, row.spec);
    if (!next) return false;
    const float value = input.kind == Kind::PointerCancel ? m_original : *next;
    if (value != row.values[m_axis])
    {
        row.values[m_axis] = value;
        row.dirty |= static_cast<u8>(1u << m_axis);
        m_pendingDrag = true;
        changed();
    }
    return true;
}

Core::Result<UIBreadcrumbParts> buildBreadcrumb(UITreeUpdater& tree, UINodeId parent,
                                                const UIBreadcrumbConfig& config)
{
    UIBreadcrumbParts parts;
    const auto path = config.path;
    if (path.empty() || path.size() > parts.items.size())
        return Core::failure(UIErrorCode::InvalidControlValue, "Invalid breadcrumb depth");
    UIComponentBuildBudget budget{.nodes = 2 * path.size(), .textBytes = path.size() - 1,
                                   .behaviors = {.activate = path.size() - 1}};
    for (usize i = 0; i < path.size(); ++i)
    {
        if (!path[i].key || path[i].label.empty())
            return Core::failure(UIErrorCode::InvalidControlValue, "Invalid breadcrumb entry");
        for (usize j = 0; j < i; ++j)
            if (path[j].key == path[i].key) return Core::failure(UIErrorCode::InvalidControlValue, "Duplicate breadcrumb");
        budget.textBytes += path[i].label.size();
    }
    auto layout = config.layout;
    layout.flexContainer.direction = UIFlexDirection::Row;
    layout.flexContainer.alignItems = UIAxisAlignment::Center;
    layout.flexContainer.gap.column = 5.0F;
    auto build = tree.beginBuildTransaction(parent, makePanelElement(layout), budget);
    if (!build) return Core::failure(build.error());
    parts.root = build->rootNodeId();
    parts.count = path.size();
    for (usize i = 0; i < path.size(); ++i)
    {
        if (i > 0)
        {
            auto slash = makeLabelElement("/");
            slash.semantics = {.mode = UISemanticsMode::Exclude};
            slash.pointerHitPolicy = UIPointerHitPolicy::Ignore;
            if (auto separator = build->createElement(parts.root, slash); !separator) return Core::failure(separator.error());
        }
        const bool last = i + 1 == path.size();
        auto descriptor = last ? makeLabelElement(path[i].label) : makeButtonElement(path[i].label);
        descriptor.textWrapMode = UITextWrapMode::NoWrap;
        if (!last) descriptor.visual.styleRole = UIStyleRoleId::ButtonText;
        auto item = build->createElement(parts.root, descriptor);
        if (!item) return Core::failure(item.error());
        parts.items[i] = *item;
    }
    if (auto root = build->commit(); !root) return Core::failure(root.error());
    for (usize i = 0; config.navigate && i + 1 < path.size(); ++i)
    {
        auto callback = [key = path[i].key, fn = config.navigate, state = config.state](const UIButtonActionEvent&) noexcept {
            fn(state, key);
        };
        if (auto status = tree.setButtonAction(parts.items[i], UIButtonActionCallback{callback}); !status)
        {
            (void)tree.destroy(parts.root);
            return Core::failure(status.error());
        }
    }
    return parts;
}

} // namespace Tina::UI
