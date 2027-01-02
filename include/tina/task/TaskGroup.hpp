#pragma once

#include <tina/core/base/Types.hpp>
#include <tina/core/error/Result.hpp>
#include <tina/task/TaskSystem.hpp>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <memory_resource>

namespace Tina::Task {

// Structured worker group (ADR 0017).
// - add()/addIo() schedule CPU/IO work and share one lifetime barrier.
// - waitIdle() includes capture destruction, but does not pump Main or imply success.
// - No detach; destruction waits for pending work.
//
// add() and the wait functions may be called from different threads; the pending
// count and the condition variable are the synchronisation point.
class TaskGroup final {
  public:
    explicit TaskGroup(ITaskScheduler& system,
                       std::pmr::memory_resource& wrapperResource = *std::pmr::get_default_resource()) noexcept;
    ~TaskGroup() noexcept;

    TaskGroup(const TaskGroup&) = delete;
    TaskGroup& operator=(const TaskGroup&) = delete;
    TaskGroup(TaskGroup&&) = delete;
    TaskGroup& operator=(TaskGroup&&) = delete;

    // Schedule CPU work that is counted by this group.
    [[nodiscard]] Core::Status add(TaskCallable work);
    // Schedule blocking IO under the same accounting and capture lifetime rules.
    [[nodiscard]] Core::Status addIo(TaskCallable work);

    // Advisory observers. Another thread may add or complete work immediately
    // after the read, and add() itself briefly publishes a count it rolls back if
    // the schedule is rejected. Use waitIdle() when "no work outstanding" has to
    // be a guarantee rather than a sample.
    [[nodiscard]] bool isIdle() const noexcept;
    [[nodiscard]] Core::u32 pending() const noexcept;
    // Lifetime count of this group's accepted callables that threw. Also reported
    // by the underlying TaskSystem; rejected scheduling attempts are not counted.
    [[nodiscard]] Core::u64 failedCount() const noexcept;

    // Waits until pending==0. ITaskSystem shutdown drains accepted worker tasks, so
    // stopping is not a completion condition and must never let this group's
    // lifetime end while a callback still captures it.
    [[nodiscard]] Core::Status waitIdle();

    // Bounded wait. Returns WaitTimeout if pending work remains when the timeout
    // elapses, and success only when idle.
    //
    // A timeout leaves the group non-idle, and there is no detach (ADR 0017), so
    // the only recovery is to keep waiting or to destroy the group — destruction
    // itself waits until every accepted callback has completed.
    [[nodiscard]] Core::Status waitIdleFor(Core::Duration timeout);

  private:
    [[nodiscard]] Core::Status schedule(TaskCallable work, bool io);
    void onWorkFinished() noexcept;
    ITaskScheduler* m_system = nullptr;
    std::pmr::memory_resource* m_wrapperResource = nullptr;
    mutable std::mutex m_mutex;
    std::condition_variable m_cv;
    std::atomic<Core::u32> m_pending{0};
    std::atomic<Core::u64> m_failed{0};
};

} // namespace Tina::Task
