#pragma once

#include <tina/core/error/Result.hpp>
#include <deque>
#include <limits>
#include <map>
#include <span>
#include <type_traits>
#include <utility>

namespace Tina::Network {

// Locally predicted fixed ticks. State and Input must be owning value types.
// Step is a pure deterministic function of state and input. The authoritative
// state is for the end of ackTick. Only newer inputs are replayed.
template<class State, class Input>
class Prediction final {
    static_assert(std::is_nothrow_move_assignable_v<State>);
  public:
    Prediction(State initial, Core::u64 tick, Core::usize capacity)
        : m_current(std::move(initial)), m_ack(tick), m_tick(tick), m_capacity(capacity) {}
    template<class Step>
    [[nodiscard]] Core::Status predict(Input input, Step&& step)
    try {
        if (m_pending.size() >= m_capacity || m_tick == (std::numeric_limits<Core::u64>::max)())
            return Core::failure(Core::CoreErrorCode::CapacityExceeded);
        State next = m_current;
        if (auto status = step(next, std::as_const(input)); !status) return status;
        m_pending.push_back(std::move(input));
        m_current = std::move(next);
        ++m_tick;
        return Core::success();
    } catch (const std::bad_alloc&) { return Core::failure(Core::CoreErrorCode::OutOfMemory); }
      catch (...) { return Core::failure(Core::CoreErrorCode::Internal); }
    template<class Step>
    [[nodiscard]] Core::Status reconcile(Core::u64 ackTick, State authoritative, Step&& step)
    try {
        if (ackTick <= m_ack || ackTick > m_tick) return Core::failure(Core::CoreErrorCode::InvalidArgument);
        const auto consumed = static_cast<Core::usize>(ackTick - m_ack);
        for (Core::usize i = consumed; i < m_pending.size(); ++i)
            if (auto status = step(authoritative, std::as_const(m_pending[i])); !status) return status;
        for (Core::usize i = 0; i < consumed; ++i) m_pending.pop_front();
        m_current = std::move(authoritative);
        m_ack = ackTick;
        return Core::success();
    } catch (...) { return Core::failure(Core::CoreErrorCode::Internal); }
    [[nodiscard]] const State& state() const noexcept { return m_current; }
    [[nodiscard]] Core::u64 tick() const noexcept { return m_tick; }
    [[nodiscard]] Core::u64 acknowledged() const noexcept { return m_ack; }
  private:
    State m_current;
    Core::u64 m_ack, m_tick;
    Core::usize m_capacity;
    std::deque<Input> m_pending;
};

// Applies a complete server snapshot atomically. Absence means despawn.
// Keys are persistent game network IDs, never local Scene generations.
template<class State>
class ReplicatedSet final {
  public:
    struct Entry final { Core::u64 id; State state; };
    [[nodiscard]] Core::Status apply(Core::u64 sequence, std::span<const Entry> entries)
    try {
        if (sequence <= m_sequence) return Core::failure(Core::CoreErrorCode::InvalidArgument);
        std::map<Core::u64, State> next;
        for (const auto& item : entries)
            if (!item.id || !next.emplace(item.id, item.state).second) return Core::failure(Core::CoreErrorCode::InvalidArgument);
        m_live.swap(next);
        m_sequence = sequence;
        return Core::success();
    } catch (const std::bad_alloc&) { return Core::failure(Core::CoreErrorCode::OutOfMemory); }
      catch (...) { return Core::failure(Core::CoreErrorCode::Internal); }
    [[nodiscard]] const State* find(Core::u64 id) const noexcept
    {
        const auto it = m_live.find(id);
        return it == m_live.end() ? nullptr : &it->second;
    }
    [[nodiscard]] Core::u64 sequence() const noexcept { return m_sequence; }
  private:
    Core::u64 m_sequence = 0;
    std::map<Core::u64, State> m_live;
};
} // namespace Tina::Network
