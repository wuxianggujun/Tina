#include "UIPaintSnapshotBuilder.hpp"

#include <tina/ui/UIErrors.hpp>

#include <algorithm>
#include <bit>
#include <limits>

namespace Tina::UI::Detail {
namespace {
constexpr usize BitsPerByte = std::numeric_limits<u8>::digits;
} // namespace

UIPaintSnapshotBuilder::UIPaintSnapshotBuilder(usize entryCapacity) noexcept : entryCapacity_(entryCapacity)
{
}

std::span<u8> UIPaintSnapshotBuilder::resetMask(std::span<u8> scratch, usize layoutEntryCount) noexcept
{
    const usize bytes = layoutEntryCount / BitsPerByte + (layoutEntryCount % BitsPerByte != 0);
    if (bytes > scratch.size())
    {
        return {};
    }
    const auto mask = scratch.first(bytes);
    std::ranges::fill(mask, u8{0});
    return mask;
}

Core::Status UIPaintSnapshotBuilder::build(std::pmr::vector<UICommittedPaintEntry>& output,
                                           std::span<const UICommittedLayoutEntry> layoutEntries,
                                           std::span<u8> maskScratch, void* sourceContext,
                                           UIPaintSnapshotSourceAdapter sourceAdapter) const
{
    if (sourceContext == nullptr || sourceAdapter.countEntries == nullptr || sourceAdapter.appendEntries == nullptr)
    {
        return Core::failure(Core::CoreErrorCode::Internal, "UI paint snapshot source is not configured");
    }

    const auto mask = resetMask(maskScratch, layoutEntries.size());
    if (mask.empty() && !layoutEntries.empty())
    {
        return Core::failure(Core::CoreErrorCode::Internal, "UI paint snapshot mask scratch is too small");
    }

    usize remaining = entryCapacity_;
    bool exhausted = false;
    for (usize index = 0; index < layoutEntries.size(); ++index)
    {
        const auto& layoutEntry = layoutEntries[index];
        if (layoutEntry.effectiveVisibility != UIVisibility::Visible)
        {
            continue;
        }

        auto nodeEntryCount = sourceAdapter.countEntries(sourceContext, layoutEntry);
        if (!nodeEntryCount)
        {
            return Core::failure(nodeEntryCount.error());
        }
        if (*nodeEntryCount == 0)
        {
            continue;
        }
        if (*nodeEntryCount > remaining)
        {
            // Keep validating later sources so their errors retain precedence.
            exhausted = true;
            continue;
        }
        remaining -= *nodeEntryCount;
        mask[index / BitsPerByte] |= static_cast<u8>(1U << (index % BitsPerByte));
    }

    if (exhausted)
    {
        return Core::failure(UIErrorCode::CapacityExceeded, "UI committed paint snapshot capacity has been exhausted");
    }

    output.clear();
    if (remaining == entryCapacity_)
    {
        return Core::success();
    }

    // Layout entries are already in layer and menu order. Visit set bits from
    // low to high so neither node indices nor tree preorder affect painting.
    u32 nextPaintOrdinal = 1;
    for (usize byte = 0; byte < mask.size(); ++byte)
    {
        for (unsigned bits = mask[byte]; bits != 0; bits &= bits - 1U)
        {
            const usize index = byte * BitsPerByte + static_cast<usize>(std::countr_zero(bits));
            if (Core::Status status = sourceAdapter.appendEntries(
                    sourceContext, output, layoutEntries[index], nextPaintOrdinal);
                !status)
            {
                return status;
            }
        }
    }
    return Core::success();
}

} // namespace Tina::UI::Detail
