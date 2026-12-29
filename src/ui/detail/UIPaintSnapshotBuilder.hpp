#pragma once

#include <tina/core/base/Types.hpp>
#include <tina/core/error/Result.hpp>
#include <tina/ui/UICommittedLayout.hpp>
#include <tina/ui/UICommittedPaint.hpp>

#include <memory_resource>
#include <span>
#include <vector>

namespace Tina::UI::Detail {

struct UIPaintSnapshotSourceAdapter final {
    // A zero count guarantees that the node needs no append work, including
    // caret geometry. A positive count may conservatively bound the output.
    using CountEntries = Core::Result<usize> (*)(const void* context, const UICommittedLayoutEntry& layoutEntry);
    using AppendEntries = Core::Status (*)(void* context, std::pmr::vector<UICommittedPaintEntry>& output,
                                           const UICommittedLayoutEntry& layoutEntry, u32& nextPaintOrdinal);

    CountEntries countEntries = nullptr;
    AppendEntries appendEntries = nullptr;
};

class UIPaintSnapshotBuilder final {
  public:
    explicit UIPaintSnapshotBuilder(usize entryCapacity) noexcept;

    // Paint and incremental layout share this prefix. Leave the rest of the
    // node pool untouched. Insufficient scratch returns an empty span.
    static std::span<u8> resetMask(std::span<u8> scratch, usize layoutEntryCount) noexcept;

    // Preflight the complete candidate before touching output. Scratch holds
    // one bit per layout position and is never retained between builds.
    [[nodiscard]] Core::Status build(std::pmr::vector<UICommittedPaintEntry>& output,
                                     std::span<const UICommittedLayoutEntry> layoutEntries,
                                     std::span<u8> maskScratch, void* sourceContext,
                                     UIPaintSnapshotSourceAdapter sourceAdapter) const;

  private:
    usize entryCapacity_ = 0;
};

} // namespace Tina::UI::Detail
