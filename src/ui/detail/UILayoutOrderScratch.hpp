#pragma once

#include <tina/ui/UICommittedStructure.hpp>

#include <algorithm>
#include <memory_resource>
#include <span>
#include <vector>

namespace Tina::UI::Detail {

// Layout needs the whole preorder. Between commits dirty batches can borrow
// its prefix, including batches rejected by preflight. Both uses are bounded
// by node capacity because each batch stages distinct live slots.
class UILayoutOrderScratch final {
  public:
    explicit UILayoutOrderScratch(std::pmr::memory_resource* resource) : indices_(resource) {}

    void reserve(usize nodeCapacity) { indices_.reserve(nodeCapacity); }

    void beginDirtyBatch() noexcept { batchSize_ = 0; }

    void appendDirtyIndex(u32 index) noexcept
    {
        if (batchSize_ == indices_.size())
        {
            indices_.push_back(index);
        } else
        {
            indices_[batchSize_] = index;
        }
        ++batchSize_;
        overwrittenPrefix_ = (std::max)(overwrittenPrefix_, batchSize_);
    }

    [[nodiscard]] std::span<const u32> dirtyBatch() const noexcept
    {
        return {indices_.data(), batchSize_};
    }

    // Only a reusable layout guarantees the same structure, even when a
    // separate commitStructure() has replaced nodes without changing size.
    // Return the number of structure entries read to restore the order.
    usize restore(std::span<const UICommittedNodeEntry> structure, bool allowReuse) noexcept
    {
        const usize count = allowReuse && indices_.size() == structure.size()
                                ? overwrittenPrefix_ : structure.size();
        indices_.resize(structure.size());
        for (usize ordinal = 0; ordinal < count; ++ordinal)
        {
            indices_[ordinal] = structure[ordinal].node.index();
        }
        batchSize_ = 0;
        overwrittenPrefix_ = 0;
        return count;
    }

    [[nodiscard]] const std::pmr::vector<u32>& order() const noexcept { return indices_; }

  private:
    std::pmr::vector<u32> indices_;
    usize batchSize_ = 0;
    usize overwrittenPrefix_ = 0;
};

} // namespace Tina::UI::Detail
