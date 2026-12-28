#pragma once

#include <tina/core/error/Result.hpp>
#include <tina/ui/UIErrors.hpp>
#include <tina/ui/UIListView.hpp>
#include <tina/ui/UITreeView.hpp>

#include <type_traits>

namespace Tina::UI::Detail {

struct UISelectionWriter final {
    static void clear(UIMultiSelection* selected) noexcept
    {
        if (selected != nullptr)
        {
            selected->m_size = 0;
            selected->m_anchor = 0;
            selected->m_anchorIndex = 0;
        }
    }

    template<class State, class Selection>
    static Core::Result<bool> apply(State& state, Selection target, UISelectionMode mode)
    {
        auto& source = state.dataSource;
        auto* selected = source.multiSelection;
        if (selected == nullptr)
        {
            const bool changed = state.selection != target;
            state.selection = target;
            return changed;
        }
        using Item = std::conditional_t<std::is_same_v<Selection, UIListViewSelection>,
                                        UIListViewItemDescriptor, UITreeViewItemDescriptor>;
        const u64 count = source.itemCount(source.state);
        auto resolve = [&](u64 index, Item& item) {
            item = {};
            return index < count && source.resolveItem(source.state, index, item) && item.key != 0;
        };
        Item item{};
        if (!resolve(target.logicalIndex, item) || !item.enabled || item.key != target.key ||
            mode > UISelectionMode::AddRange)
        {
            return Core::failure(UIErrorCode::InvalidControlValue, "Selection target is stale or disabled");
        }
        auto locate = [&](u64 key, u64 hint) -> std::optional<u64> {
            if (resolve(hint, item) && item.key == key) return hint;
            if (source.findVisibleIndex != nullptr)
            {
                const auto index = source.findVisibleIndex(source.state, key);
                if (index && resolve(*index, item) && item.key == key) return index;
                return {};
            }
            for (u64 i = 0; i < count; ++i)
            {
                if (resolve(i, item) && item.key == key) return i;
            }
            return {};
        };
        // Stage only the live prefix. An overflow cannot partially publish a range.
        std::array<u64, UIMultiSelection::Capacity> keys;
        usize size = 0;
        const bool append = mode == UISelectionMode::AddRange || mode == UISelectionMode::Toggle;
        const bool removing = mode == UISelectionMode::Toggle && selected->contains(target.key);
        if (append)
        {
            for (const u64 key : selected->keys())
            {
                if (!removing || key != target.key) keys[size++] = key;
            }
        }
        u64 anchor = target.key;
        u64 first = target.logicalIndex;
        if ((mode == UISelectionMode::Range || mode == UISelectionMode::AddRange) && selected->m_anchor != 0)
        {
            if (const auto index = locate(selected->m_anchor, selected->m_anchorIndex); index && item.enabled)
            {
                anchor = selected->m_anchor;
                first = *index;
            }
        }
        if (removing)
        {
            if (size == 0) target = {};
            else if (state.selection.key == target.key || !state.selection.hasValue())
            {
                target = {};
                const auto use = [&](u64 index) {
                    target.key = item.key;
                    target.logicalIndex = index;
                    if constexpr (requires { target.level; }) target.level = item.level;
                };
                // A retained key can be hidden or disabled. Pick the highest
                // visible enabled key, with at most one pass for unindexed data.
                if (source.findVisibleIndex != nullptr)
                {
                    for (usize i = size; i-- > 0;)
                    {
                        const auto index = source.findVisibleIndex(source.state, keys[i]);
                        if (index && resolve(*index, item) && item.key == keys[i] && item.enabled)
                        {
                            use(*index);
                            break;
                        }
                    }
                }
                else
                {
                    for (u64 i = 0; i < count; ++i)
                    {
                        if (!resolve(i, item) || !item.enabled || item.key <= target.key ||
                            !std::binary_search(keys.begin(), keys.begin() + size, item.key)) continue;
                        use(i);
                        if (target.key == keys[size - 1]) break;
                    }
                }
            }
            else target = state.selection;
        }
        else
        {
            const u64 last = (std::max)(first, target.logicalIndex);
            for (u64 i = (std::min)(first, target.logicalIndex); i <= last; ++i)
            {
                if (!resolve(i, item))
                    return Core::failure(UIErrorCode::InvalidControlValue, "Cannot resolve selection range");
                if (!item.enabled || (append && selected->contains(item.key))) continue;
                if (size == keys.size())
                    return Core::failure(UIErrorCode::CapacityExceeded, "Selection capacity exceeded");
                keys[size++] = item.key;
            }
            std::sort(keys.begin(), keys.begin() + size);
            if (std::adjacent_find(keys.begin(), keys.begin() + size) != keys.begin() + size)
                return Core::failure(UIErrorCode::InvalidControlValue, "Duplicate key in selection range");
        }
        const bool changed = state.selection != target || selected->m_size != size ||
                             !std::equal(keys.begin(), keys.begin() + size, selected->m_keys.begin());
        std::copy_n(keys.begin(), size, selected->m_keys.begin());
        selected->m_size = size;
        selected->m_anchor = anchor;
        selected->m_anchorIndex = first;
        state.selection = target;
        return changed;
    }
};

} // namespace Tina::UI::Detail
