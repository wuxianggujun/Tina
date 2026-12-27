#include <tina/runtime/EngineConfig.hpp>

#include <type_traits>

static_assert(std::is_copy_constructible_v<Tina::EngineConfig>);
static_assert(std::is_same_v<decltype(Tina::EngineConfig::androidVulkanFrameLatency), Tina::Core::u8>);
static_assert(std::is_copy_constructible_v<Tina::PrimaryWindowUIDisplayListCapacityConfig>);
static_assert(std::is_copy_constructible_v<Tina::UI::UIContextCapacityConfig>);
