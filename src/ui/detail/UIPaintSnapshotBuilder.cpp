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
        // Both buffers were reserved to the preflight limit at context creation.
        // Keep aligned gaps in place even when the final dirty block changed size.
        if (published.size() != emittedCount_) { published.resize(emittedCount_); }
        usize read = 0;
        usize write = patchOffset_;
        for (usize i = patchBegin_; i < patchEnd_; ++i)
        {
            const Block& block = blocks_[i];
            if (block.staged && block.emitted != 0)
            {
                std::copy_n(candidate.data() + read, block.emitted, published.data() + write);
                read += block.emitted;
            }
            write += block.emitted;
        }
        // Only a length change appends the shifted suffix to a sparse candidate.
        if (read < candidate.size())
        {
            std::copy_n(candidate.data() + read, candidate.size() - read, published.data() + write);
        }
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
    usize cleanEntries = 0;
    for (usize i = 0; i < blockCount; ++i)
    {
        Block& block = blocks_[i];
        block.dirty = !reuse || block.dirty || block.dynamic;
        if (!block.dirty)
        {
            cleanEntries += block.emitted;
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
    // Distant edits need not copy the clean entries between them. Estimate
    // the writeback cost from actual previous lengths, never preflight bounds.
    patch_ = reuse && previous.size() - cleanEntries < cleanEntries;
    patchOffset_ = patch_ ? prefix : 0;
    patchBegin_ = patch_ ? firstDirty : 0;
    patchEnd_ = patch_ ? dirtyEnd : blockCount;
    usize previousOffset = patchOffset_;
    usize nextOffset = patchOffset_;
    for (usize i = patchBegin_; i < patchEnd_; ++i)
    {
        Block& block = blocks_[i];
        // A length change shifts even clean blocks until the offsets meet
        // again. Stage those blocks with their new ordinals as part of the edit.
        block.staged = !patch_ || block.dirty || nextOffset != previousOffset;
        u32 nextPaintOrdinal = static_cast<u32>(nextOffset + 1);
        if (!block.dirty)
        {
            if (block.staged && block.emitted != 0)
            {
                const usize start = output.size();
                const auto entries = previous.subspan(previousOffset, block.emitted);
                output.insert(output.end(), entries.begin(), entries.end());
                if (nextOffset != previousOffset)
                {
                    for (usize pos = start; pos < output.size(); ++pos)
                    {
                        output[pos].paintOrdinal = nextPaintOrdinal++;
                    }
                }
            }
            previousOffset += block.emitted;
        }
        else
        {
            const usize start = output.size();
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
            previousOffset += block.emitted;
            block.emitted = static_cast<u32>(output.size() - start);
        }
        nextOffset += block.emitted;
    }
    if (patch_ && nextOffset != previousOffset)
    {
        // A contiguous edit can still swap a full candidate. For disjoint
        // edits leave aligned gaps untouched and stage only the shifted tail.
        // Neither path calls a source (including caret effects) a second time.
        if (nextOffset == prefix + output.size())
        {
            patch_ = false;
            const auto head = previous.first(prefix);
            output.insert(output.begin(), head.begin(), head.end());
        }
        const auto tail = previous.last(suffix);
        const usize tailStart = output.size();
        output.insert(output.end(), tail.begin(), tail.end());
        for (usize pos = tailStart; pos < output.size(); ++pos)
        {
            output[pos].paintOrdinal = static_cast<u32>(nextOffset + (pos - tailStart) + 1);
        }
    }
    layoutCount_ = layoutEntries.size();
    emittedCount_ = patch_ ? nextOffset + suffix : output.size();
    return Core::success();
}

} // namespace Tina::UI::Detail
