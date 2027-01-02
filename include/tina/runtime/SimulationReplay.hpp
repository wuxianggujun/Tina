#pragma once

#include <tina/core/error/Result.hpp>
#include <tina/runtime/InputActions.hpp>
#include <deque>
#include <cmath>
#include <new>
#include <type_traits>
#include <vector>

namespace Tina::Runtime {

// Owning, bounded simulation history. Snapshots borrow until eviction or clear.
class SimulationReplay final {
  public:
    explicit SimulationReplay(usize capacity) : m_capacity(capacity) {}
    [[nodiscard]] Core::Status record(SimulationActionSnapshot snapshot)
    try {
        if (!m_capacity || (!m_frames.empty() && snapshot.targetSimulationTick <= m_frames.back().tick))
            return Core::failure(Core::CoreErrorCode::InvalidArgument);
        InputActionId previous;
        for (const auto& item : snapshot.states) {
            if (item.action <= previous || !std::isfinite(item.value)) return Core::failure(Core::CoreErrorCode::InvalidArgument);
            previous = item.action;
        }
        u64 previousSequence = 0;
        for (const auto& transition : snapshot.transitions) {
            const auto status = std::visit([&](const auto& item) -> Core::Status {
                using Transition = std::remove_cvref_t<decltype(item)>;
                if constexpr (std::is_same_v<Transition, InputActionTransition>) {
                    if (!item.action || item.kind > InputActionTransitionKind::Cancelled || !std::isfinite(item.value))
                        return Core::failure(Core::CoreErrorCode::InvalidArgument);
                } else if (item.reason > ActionInputStreamResetReason::ActionTransitionCapacityExceeded) {
                    return Core::failure(Core::CoreErrorCode::InvalidArgument);
                }
                if (item.sourceSequence < previousSequence) return Core::failure(Core::CoreErrorCode::InvalidArgument);
                previousSequence = item.sourceSequence;
                return Core::success();
            }, transition);
            if (!status) return status;
        }
        Frame frame{snapshot.targetSimulationTick, {snapshot.states.begin(), snapshot.states.end()},
                     {snapshot.transitions.begin(), snapshot.transitions.end()}};
        m_frames.push_back(std::move(frame));
        if (m_frames.size() > m_capacity) m_frames.pop_front();
        return Core::success();
    } catch (const std::bad_alloc&) { return Core::failure(Core::CoreErrorCode::OutOfMemory); }
    [[nodiscard]] Core::Result<SimulationActionSnapshot> at(u64 tick) const
    try
    {
        const auto it = std::ranges::lower_bound(m_frames, tick, {}, &Frame::tick);
        if (it == m_frames.end() || it->tick != tick) return Core::failure(Core::CoreErrorCode::NotFound);
        return SimulationActionSnapshot{tick, it->states, it->transitions};
    }
    catch (const std::bad_alloc&) { return Core::failure(Core::CoreErrorCode::OutOfMemory); }
    void clear() noexcept { m_frames.clear(); }
    [[nodiscard]] usize size() const noexcept { return m_frames.size(); }
  private:
    struct Frame final {
        u64 tick;
        std::vector<InputActionState> states;
        std::vector<SimulationActionTransition> transitions;
    };
    usize m_capacity;
    std::deque<Frame> m_frames;
};
} // namespace Tina::Runtime
