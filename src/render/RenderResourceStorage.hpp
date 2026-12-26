#pragma once

#include <tina/core/id/GenerationId.hpp>
#include <tina/render/RenderDevice.hpp>

#include <algorithm>
#include <cassert>
#include <limits>
#include <new>
#include <stdexcept>
#include <utility>
#include <vector>

namespace Tina::Render::Detail {

// Track the logical parts that both backends can measure identically.
inline constexpr Core::u64 PackedSkinVertexBytes = 4 * sizeof(Core::u8) + 4 * sizeof(float);

inline void recordPayloadPeak(RenderStatistics& stats) noexcept
{
    stats.peakTrackedPayloadBytes = (std::max)(stats.peakTrackedPayloadBytes, stats.trackedPayloadBytes());
}

[[nodiscard]] inline Core::u64 recordTextureUpload(RenderStatistics& stats,
                                                    const Texture2DUploadDesc& desc) noexcept
{
    Core::u64 bytes = 0;
    for (const auto& level : desc.levels) bytes += level.bytes.size();
    stats.uploadedTextureLevels += desc.levels.size();
    stats.uploadedTextureBytes += bytes;
    stats.liveTextureBytes += bytes;
    recordPayloadPeak(stats);
    return bytes;
}

inline constexpr Core::u32 NoResourceSlot = (std::numeric_limits<Core::u32>::max)();

// The same link belongs to at most one list. Index links survive vector growth.
// Only acquisition may allocate. Releasing a resource must never grow storage.
template <class Slot>
class ResourceSlotTable {
  public:
    [[nodiscard]] auto size() const noexcept { return slots_.size(); }
    [[nodiscard]] bool hasFreeSlot() const noexcept { return free_ != NoResourceSlot; }
    [[nodiscard]] Slot& operator[](Core::u32 index) noexcept { return slots_[index]; }
    [[nodiscard]] const Slot& operator[](Core::u32 index) const noexcept { return slots_[index]; }
    [[nodiscard]] auto begin() noexcept { return slots_.begin(); }
    [[nodiscard]] auto end() noexcept { return slots_.end(); }

    [[nodiscard]] Core::Result<Core::u32> acquire()
    {
        if (hasFreeSlot())
        {
            const auto index = free_;
            free_ = std::exchange(slots_[index].nextSlot, NoResourceSlot);
            return index;
        }
        if (slots_.size() >= NoResourceSlot)
        {
            return Core::failure(Core::CoreErrorCode::CapacityExceeded);
        }
        const auto index = static_cast<Core::u32>(slots_.size());
        try
        {
            slots_.emplace_back();
        }
        catch (const std::bad_alloc&)
        {
            return Core::failure(Core::CoreErrorCode::OutOfMemory);
        }
        catch (const std::length_error&)
        {
            return Core::failure(Core::CoreErrorCode::CapacityExceeded);
        }
        return index;
    }

    void clear() noexcept
    {
        free_ = NoResourceSlot;
        std::vector<Slot>{}.swap(slots_);
    }

  protected:
    void recycle(Core::u32 index) noexcept
    {
        auto& slot = slots_[index];
        assert(!slot.live && slot.nextSlot == NoResourceSlot);
        slot.nextSlot = std::exchange(free_, index);
    }

  private:
    std::vector<Slot> slots_{};
    Core::u32 free_ = NoResourceSlot;
};

template <class Slot>
class ImmediateResourceSlots final : public ResourceSlotTable<Slot> {
  public:
    void release(Core::u32 index) noexcept
    {
        auto& slot = (*this)[index];
        assert(slot.live);
        const auto next = Core::Detail::nextGeneration(slot.generation);
        slot = Slot{};
        slot.generation = next.value_or(0U);
        if (next) this->recycle(index);
    }
};

// At most one readback marker is in flight. A marker seals one FIFO batch.
// New requests, including requests from completion callbacks, join the next batch.
template <class Slot>
class DeferredResourceSlots final : public ResourceSlotTable<Slot> {
  public:
    void queue(Core::u32 index, FramePin& pin) noexcept
    {
        auto& slot = (*this)[index];
        assert(!slot.live && !slot.retirementPending && slot.nextSlot == NoResourceSlot);
        slot.retirementPending = true;
        slot.completionPin = std::move(pin);
        if (tail_ == NoResourceSlot) queued_ = index;
        else (*this)[tail_].nextSlot = index;
        tail_ = index;
        ++count_;
    }

    [[nodiscard]] Core::u32 beginRetirements() noexcept
    {
        assert(waiting_ == NoResourceSlot);
        waiting_ = std::exchange(queued_, NoResourceSlot);
        tail_ = NoResourceSlot;
        return std::exchange(count_, 0U);
    }

    // Logical release already advanced identity. A generation exhausted at that
    // point can finish its native release but must never be allocated again.
    void finish(Core::u32 index) noexcept
    {
        auto& slot = (*this)[index];
        assert(!slot.live && slot.nextSlot == NoResourceSlot);
        auto pin = std::move(slot.completionPin);
        slot.retirementPending = false;
        if (!slot.identity.permanentlyRetired()) this->recycle(index);
        // Callback may immediately reuse the slot or grow the table. Do not
        // access slot or release the pin through a vector reference afterwards.
        pin.release();
    }

    template <class Destroy>
    [[nodiscard]] Core::u32 completeRetirements(Destroy&& destroy) noexcept
    {
        Core::u32 completed = 0;
        auto index = std::exchange(waiting_, NoResourceSlot);
        while (index != NoResourceSlot)
        {
            auto& slot = (*this)[index];
            const auto next = std::exchange(slot.nextSlot, NoResourceSlot);
            destroy(slot);
            finish(index);
            ++completed;
            index = next;
        }
        return completed;
    }

    void clear() noexcept
    {
        queued_ = tail_ = waiting_ = NoResourceSlot;
        count_ = 0;
        ResourceSlotTable<Slot>::clear();
    }

  private:
    Core::u32 queued_ = NoResourceSlot;
    Core::u32 tail_ = NoResourceSlot;
    Core::u32 waiting_ = NoResourceSlot;
    Core::u32 count_ = 0;
};

} // namespace Tina::Render::Detail
