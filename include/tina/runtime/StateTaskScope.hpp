#pragma once

#include <tina/core/base/CancellationSignal.hpp>
#include <tina/core/base/MoveOnlyFunction.hpp>
#include <tina/core/base/Types.hpp>
#include <tina/core/error/Result.hpp>
#include <tina/task/TaskGroup.hpp>

#include <atomic>
#include <chrono>
#include <deque>
#include <mutex>
#include <thread>

namespace Tina {

// State-owned structured task capability.
//
// A scope is created with a GameState and is destroyed with that state. Worker work
// receives a non-owning cancellation token and the generation it was accepted
// under. Completions never enter the global TaskSystem main queue: they remain in
// this scope until the owner thread pumps them, which makes the scope the lifetime
// barrier for callbacks that capture state-owned data.
class StateTaskScope final {
  public:
    using Worker = Core::MoveOnlyFunction<void(Core::CancellationToken, Core::u64)>;
    using Completion = Core::MoveOnlyFunction<void()>;

    static constexpr Core::usize DefaultCompletionCapacity = 64;

    StateTaskScope(Task::ITaskSystem& taskSystem, std::thread::id ownerThread,
                   Core::usize completionCapacity = DefaultCompletionCapacity,
                   Core::Duration shutdownDeadline = Core::Duration{5.0});
    ~StateTaskScope() noexcept;

    StateTaskScope(const StateTaskScope&) = delete;
    StateTaskScope& operator=(const StateTaskScope&) = delete;
    StateTaskScope(StateTaskScope&&) = delete;
    StateTaskScope& operator=(StateTaskScope&&) = delete;

    // Schedules CPU work under the current state generation. Only the owner
    // thread may accept new work. The worker must poll the supplied token.
    [[nodiscard]] Core::Status scheduleCpu(Worker work);
    // Blocking IO counterpart; shares cancellation/generation and the join barrier.
    [[nodiscard]] Core::Status scheduleIo(Worker work);

    // For AssetSystem/SaveStore/DnsResolver. The capability and its consumers must
    // not outlive this scope. New work is owner-thread only and rejected after
    // cancellation. Already accepted module work still runs to publish its own
    // terminal state; cancelAndJoinFor waits for it and its captures.
    [[nodiscard]] Task::ITaskScheduler& scheduler() noexcept { return m_scheduler; }

    // Queues an owner-thread callback if generation is still current. This may
    // be called by a worker or by the owner thread. A stale/closed generation is
    // rejected and must be treated as a normal cancellation result.
    [[nodiscard]] Core::Status postCompletion(Core::u64 generation, Completion completion);

    // Executes queued callbacks on the owner thread. Each callback is checked
    // against the generation again immediately before invocation.
    [[nodiscard]] Core::Result<Core::u32> pumpCompletions(Core::u32 budget = 0);

    [[nodiscard]] Core::CancellationToken cancellationToken() const noexcept
    {
        return Core::CancellationToken{m_cancellation};
    }

    [[nodiscard]] Core::u64 generation() const noexcept
    {
        return m_generation.load(std::memory_order_acquire);
    }

    [[nodiscard]] bool isCurrent(Core::u64 generationValue) const noexcept
    {
        return m_active.load(std::memory_order_acquire) &&
               generationValue != 0 && generationValue == generation();
    }

    [[nodiscard]] bool cancellationRequested() const noexcept
    {
        return m_cancellation.cancellationRequested();
    }

    // Closes acceptance and invalidates completions without waiting. Idempotent;
    // allows a host to cancel every state before joining any of them.
    [[nodiscard]] Core::Status requestCancellation() noexcept;

    // Bounded lifecycle barrier. A timeout leaves accepted work and this scope
    // alive so the owner can retry; it never detaches or forcibly terminates a
    // worker. A zero deadline is a nonblocking poll.
    [[nodiscard]] Core::Status cancelAndJoinFor(Core::Duration deadline) noexcept;

  private:
    class ScopedScheduler final : public Task::ITaskScheduler {
      public:
        explicit ScopedScheduler(StateTaskScope& scope) noexcept : m_scope(scope) {}
        [[nodiscard]] Core::Status scheduleIo(Task::TaskCallable work) override;
        [[nodiscard]] Core::Status scheduleCpu(Task::TaskCallable work) override;
      private:
        StateTaskScope& m_scope;
    };
    [[nodiscard]] Core::Status scheduleWorker(Worker work, bool io);
    [[nodiscard]] Core::Status scheduleModuleWork(Task::TaskCallable work, bool io);
    struct QueuedCompletion final {
        Core::u64 generation = 0;
        Completion work{};
    };

    [[nodiscard]] bool onOwnerThread() const noexcept;
    void invalidateGeneration() noexcept;

    Task::TaskGroup m_taskGroup;
    ScopedScheduler m_scheduler{*this};
    Core::CancellationSignal m_cancellation;
    std::thread::id m_ownerThread{};
    const Core::usize m_completionCapacity;
    const Core::Duration m_shutdownDeadline;
    std::atomic<Core::u64> m_generation{1};
    std::atomic<bool> m_active{true};
    mutable std::mutex m_completionMutex;
    std::deque<QueuedCompletion> m_completions;
};

} // namespace Tina
