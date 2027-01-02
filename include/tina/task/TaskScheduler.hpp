#pragma once

#include <tina/core/base/MoveOnlyFunction.hpp>
#include <tina/core/error/Result.hpp>
#include <tina/core/base/Types.hpp>

namespace Tina::Task {

// Owning, type-erased work item. Prefer small captures.
using TaskCallable = Core::MoveOnlyFunction<void()>;

// Borrowed worker capability. It cannot pump Main, stop or destroy the host task
// system. A rejection/exception means work was never accepted. Accepted work runs
// exactly once, including during shutdown, and releases its captures before join.
// World/UI/RenderDevice access remains restricted to their owner thread.
class ITaskScheduler {
  public:
    virtual ~ITaskScheduler() = default;
    [[nodiscard]] virtual Core::Status scheduleIo(TaskCallable work) = 0;
    [[nodiscard]] virtual Core::Status scheduleCpu(TaskCallable work) = 0;
};

} // namespace Tina::Task
