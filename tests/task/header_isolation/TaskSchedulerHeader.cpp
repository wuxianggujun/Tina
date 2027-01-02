#include <tina/task/TaskScheduler.hpp>

#include <type_traits>
static_assert(std::has_virtual_destructor_v<Tina::Task::ITaskScheduler>);
