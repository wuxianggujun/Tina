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
    // Counts bound output capacity. Empty nodes normally skip append.
    using CountEntries = Core::Result<usize> (*)(const void* context, const UICommittedLayoutEntry& layoutEntry);
    using AppendEntries = Core::Status (*)(void* context, std::pmr::vector<UICommittedPaintEntry>& output,
                                           const UICommittedLayoutEntry& layoutEntry, u32& nextPaintOrdinal);

    CountEntries countEntries = nullptr;
    AppendEntries appendEntries = nullptr;
    // Sources with dependencies outside the dirty queue must be visited every time.
    bool (*requiresRefresh)(const void*, const UICommittedLayoutEntry&) noexcept = nullptr;
    // One focused text input can have viewport state to commit without quads.
    UINodeId appendEvenIfEmpty{};
};

class UIPaintSnapshotBuilder final {
  public:
    UIPaintSnapshotBuilder(usize entryCapacity, usize layoutCapacity, std::pmr::memory_resource& resource);

    void invalidate() noexcept { reusable_ = false; }
    void invalidateEntry(u32 paintOrdinal) noexcept;
    // Both buffers share the context's allocator. Only publish after Semantics
    // succeeds: the candidate can hold several disjoint replacement ranges.
    void publish(std::pmr::vector<UICommittedPaintEntry>& published,
                 std::pmr::vector<UICommittedPaintEntry>& candidate) noexcept;

    // Output and previous must be distinct snapshot buffers. A failed candidate
    // leaves the published buffer intact and forces a full preflight on retry.
    [[nodiscard]] Core::Status build(std::pmr::vector<UICommittedPaintEntry>& output,
                                     std::span<const UICommittedLayoutEntry> layoutEntries,
                                     std::span<const UICommittedPaintEntry> previous, void* sourceContext,
                                     UIPaintSnapshotSourceAdapter sourceAdapter);

  private:
    static constexpr usize BlockSize = 32;
    struct Block final {
        u32 mask = 0;
        u32 bound = 0;
        u32 emitted = 0;
        bool dirty = false;
        bool dynamic = false;
        bool staged = false;
    };
    usize entryCapacity_ = 0;
    usize layoutCount_ = 0;
    usize emittedCount_ = 0;
    usize patchOffset_ = 0;
    usize patchBegin_ = 0;
    usize patchEnd_ = 0;
    bool patch_ = false;
    bool reusable_ = false;
    std::pmr::vector<Block> blocks_;
};

} // namespace Tina::UI::Detail
