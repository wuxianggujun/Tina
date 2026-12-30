#include "UIPaintSnapshotBuilder.hpp"

#include <tina/ui/UIErrors.hpp>

#include <algorithm>
#include <bit>
#include <utility>

namespace Tina::UI::Detail {

UIPaintSnapshotBuilder::UIPaintSnapshotBuilder(usize entryCapacity, usize layoutCapacity,
                                               std::pmr::memory_resource& resource)
    : entryCapacity_(entryCapacity), blocks_(&resource)
{
    blocks_.resize((layoutCapacity + BlockSize - 1) / BlockSize);
}

void UIPaintSnapshotBuilder::invalidateEntry(u32 paintOrdinal) noexcept
{
    if (reusable_ && paintOrdinal < layoutCount_)
    {
        blocks_[paintOrdinal / BlockSize].dirty = true;
    }
}

void UIPaintSnapshotBuilder::publish(std::pmr::vector<UICommittedPaintEntry>& published,
                                     std::pmr::vector<UICommittedPaintEntry>& candidate) noexcept
{
    if (patch_)
    {
        if (!candidate.empty()) { std::copy(candidate.begin(), candidate.end(), published.data() + patchOffset_); }
    }
    else
    {
        published.swap(candidate);
    }
    reusable_ = true;
}

Core::Status UIPaintSnapshotBuilder::build(std::pmr::vector<UICommittedPaintEntry>& output,
                                           std::span<const UICommittedLayoutEntry> layoutEntries,
                                           std::span<const UICommittedPaintEntry> previous, void* sourceContext,
                                           UIPaintSnapshotSourceAdapter sourceAdapter)
{
    const bool reuse = std::exchange(reusable_, false) && layoutCount_ == layoutEntries.size() &&
                       emittedCount_ == previous.size();
    if (sourceContext == nullptr || sourceAdapter.countEntries == nullptr || sourceAdapter.appendEntries == nullptr)
    {
        return Core::failure(Core::CoreErrorCode::Internal, "UI paint snapshot source is not configured");
    }
    const usize blockCount = (layoutEntries.size() + BlockSize - 1) / BlockSize;
    if (blockCount > blocks_.size())
    {
        return Core::failure(Core::CoreErrorCode::Internal, "UI paint snapshot block storage is too small");
    }

    usize remaining = entryCapacity_;
    bool exhausted = false;
    usize firstDirty = blockCount;
    usize dirtyEnd = 0;
    usize prefix = 0;
    usize suffix = 0;
    for (usize i = 0; i < blockCount; ++i)
    {
        Block& block = blocks_[i];
        block.dirty = !reuse || block.dirty || block.dynamic;
        if (!block.dirty)
        {
            if (firstDirty == blockCount) { prefix += block.emitted; }
            else { suffix += block.emitted; }
            if (block.bound > remaining) { exhausted = true; }
            else { remaining -= block.bound; }
            continue;
        }

        if (firstDirty == blockCount) { firstDirty = i; }
        dirtyEnd = i + 1;
        suffix = 0;

        // Retain the previous emitted length until assembly. A conservative
        // count (e.g. clipped text) is not an offset into the previous buffer.
        block.mask = 0;
        block.bound = 0;
        block.dynamic = false;
        const usize first = i * BlockSize;
        const usize end = (std::min)(first + BlockSize, layoutEntries.size());
        for (usize index = first; index < end; ++index)
        {
            const auto& entry = layoutEntries[index];
            if (entry.effectiveVisibility != UIVisibility::Visible) { continue; }
            if (!block.dynamic && sourceAdapter.requiresRefresh != nullptr)
            {
                block.dynamic = sourceAdapter.requiresRefresh(sourceContext, entry);
            }
            auto count = sourceAdapter.countEntries(sourceContext, entry);
            if (!count) { return Core::failure(count.error()); }
            if (*count == 0 && (!sourceAdapter.appendEvenIfEmpty.hasValue() ||
                                entry.node != sourceAdapter.appendEvenIfEmpty)) { continue; }
            if (*count > remaining)
            {
                // Keep validating later sources so their errors retain precedence.
                exhausted = true;
                continue;
            }
            remaining -= *count;
            block.bound += static_cast<u32>(*count);
            block.mask |= u32{1} << (index - first);
        }
    }
    if (exhausted)
    {
        return Core::failure(UIErrorCode::CapacityExceeded, "UI committed paint snapshot capacity has been exhausted");
    }

    output.clear();
    // Only stage a local range when copying it back costs less than copying
    // the untouched ends. The middle may include clean blocks between edits.
    const usize oldRange = previous.size() - prefix - suffix;
    patch_ = reuse && oldRange < prefix + suffix;
    patchOffset_ = patch_ ? prefix : 0;
    usize previousOffset = patchOffset_;
    u32 nextPaintOrdinal = static_cast<u32>(patchOffset_ + 1);
    const usize endBlock = patch_ ? dirtyEnd : blockCount;
    for (usize i = patch_ ? firstDirty : 0; i < endBlock; ++i)
    {
        Block& block = blocks_[i];
        const usize start = output.size();
        if (!block.dirty)
        {
            if (block.emitted != 0)
            {
                const auto entries = previous.subspan(previousOffset, block.emitted);
                output.insert(output.end(), entries.begin(), entries.end());
                if (patchOffset_ + start != previousOffset)
                {
                    for (usize pos = start; pos < output.size(); ++pos)
                    {
                        output[pos].paintOrdinal = static_cast<u32>(patchOffset_ + pos + 1);
                    }
                }
                nextPaintOrdinal += block.emitted;
            }
        }
        else
        {
            for (u32 bits = block.mask; bits != 0; bits &= bits - 1U)
            {
                const usize index = i * BlockSize + static_cast<usize>(std::countr_zero(bits));
                if (auto status = sourceAdapter.appendEntries(sourceContext, output, layoutEntries[index],
                                                              nextPaintOrdinal); !status)
                {
                    return status;
                }
            }
            block.dirty = false;
        }
        previousOffset += block.emitted;
        block.emitted = static_cast<u32>(output.size() - start);
    }
    if (patch_ && output.size() != oldRange)
    {
        // Only assembly knows the actual number of unclipped entries. Restore
        // both ends without calling the source (including caret effects) twice.
        patch_ = false;
        const auto head = previous.first(prefix);
        const auto tail = previous.last(suffix);
        output.insert(output.begin(), head.begin(), head.end());
        const usize tailStart = output.size();
        output.insert(output.end(), tail.begin(), tail.end());
        for (usize pos = tailStart; pos < output.size(); ++pos)
        {
            output[pos].paintOrdinal = static_cast<u32>(pos + 1);
        }
    }
    layoutCount_ = layoutEntries.size();
    emittedCount_ = patch_ ? previous.size() : output.size();
    return Core::success();
}

} // namespace Tina::UI::Detail
