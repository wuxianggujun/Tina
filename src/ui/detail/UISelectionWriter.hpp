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
        if (mode == UISelectionMode::Toggle)
        {
            auto begin = selected->m_keys.begin();
            auto end = begin + selected->m_size;
            auto pos = std::lower_bound(begin, end, target.key);
            if (pos == end || *pos != target.key)
            {
                if (selected->m_size == UIMultiSelection::Capacity)
                    return Core::failure(UIErrorCode::CapacityExceeded, "Selection capacity exceeded");
                std::move_backward(pos, end, end + 1);
                *pos = target.key;
                ++selected->m_size;
                state.selection = target;
            }
            else
            {
                // Finish all source callbacks before publishing any part of the removal.
                if (selected->m_size == 1) state.selection = {};
                else if (state.selection.key == target.key || !state.selection.hasValue())
                    state.selection = replacementAfterRemoval(source, *selected, target, count, item, resolve);
                std::move(pos + 1, end, pos);
                --selected->m_size;
            }
            selected->m_anchor = target.key;
            selected->m_anchorIndex = target.logicalIndex;
            return true;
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
        // Existing keys are already sorted. Stage only additions until every
        // source callback and validation has succeeded.
        std::array<u64, UIMultiSelection::Capacity> keys;
        usize size = 0;
        const bool append = mode == UISelectionMode::AddRange;
        const usize available = keys.size() - (append ? selected->m_size : 0);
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
        const u64 last = (std::max)(first, target.logicalIndex);
        for (u64 i = (std::min)(first, target.logicalIndex); i <= last; ++i)
        {
            if (!resolve(i, item))
                return Core::failure(UIErrorCode::InvalidControlValue, "Cannot resolve selection range");
            if (!item.enabled || (append && selected->contains(item.key))) continue;
            if (size == available)
                return Core::failure(UIErrorCode::CapacityExceeded, "Selection capacity exceeded");
            keys[size++] = item.key;
        }
        std::sort(keys.begin(), keys.begin() + size);
        if (std::adjacent_find(keys.begin(), keys.begin() + size) != keys.begin() + size)
            return Core::failure(UIErrorCode::InvalidControlValue, "Duplicate key in selection range");
        bool changed = state.selection != target;
        if (append)
        {
            changed = changed || size != 0;
            if (size != 0) mergeAdditions(*selected, {keys.data(), size});
        }
        else
        {
            changed = changed || selected->m_size != size ||
                      !std::equal(keys.begin(), keys.begin() + size, selected->m_keys.begin());
            std::copy_n(keys.begin(), size, selected->m_keys.begin());
            selected->m_size = size;
        }
        selected->m_anchor = anchor;
        selected->m_anchorIndex = first;
        state.selection = target;
        return changed;
    }

  private:
    // Both runs are sorted and disjoint. Merge backwards to preserve unread
    // keys and stop as soon as the remaining prefix is already in place.
    static void mergeAdditions(UIMultiSelection& selected, std::span<const u64> additions) noexcept
    {
        usize existing = selected.m_size;
        usize remaining = additions.size();
        while (remaining != 0 && existing != 0)
        {
            const usize out = existing + remaining - 1;
            if (selected.m_keys[existing - 1] > additions[remaining - 1])
                selected.m_keys[out] = selected.m_keys[--existing];
            else
                selected.m_keys[out] = additions[--remaining];
        }
        std::copy_n(additions.begin(), remaining, selected.m_keys.begin());
        selected.m_size += additions.size();
    }

    // Called with at least two keys. Keep the highest visible enabled key other
    // than the removed one, with at most one pass for unindexed data.
    template<class Source, class Selection, class Item, class Resolve>
    static Selection replacementAfterRemoval(const Source& source, const UIMultiSelection& selected,
                                             Selection removed, u64 count, Item& item, Resolve resolve)
    {
        Selection next{};
        const auto use = [&](u64 index) {
            next.key = item.key;
            next.logicalIndex = index;
            if constexpr (requires { next.level; }) next.level = item.level;
        };
        const auto keys = selected.keys();
        if (source.findVisibleIndex != nullptr)
        {
            for (usize i = keys.size(); i-- > 0;)
            {
                if (keys[i] == removed.key) continue;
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
            const u64 highest = keys.back() == removed.key ? keys[keys.size() - 2] : keys.back();
            for (u64 i = 0; i < count; ++i)
            {
                if (!resolve(i, item) || !item.enabled || item.key == removed.key ||
                    item.key <= next.key || !selected.contains(item.key)) continue;
                use(i);
                if (next.key == highest) break;
            }
        }
        return next;
    }
};

} // namespace Tina::UI::Detail
