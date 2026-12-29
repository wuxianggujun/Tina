#include <tina/ui/UIAuthoring.hpp>

#include <type_traits>
#include <utility>

static_assert(!std::is_copy_constructible_v<Tina::UI::UIRootOwner>);
static_assert(std::is_nothrow_move_constructible_v<Tina::UI::UIRootOwner>);
static_assert(!std::is_copy_constructible_v<Tina::UI::UITreeUpdater>);
static_assert(std::is_nothrow_move_constructible_v<Tina::UI::UITreeUpdater>);
static_assert(std::is_same_v<decltype(std::declval<const Tina::UI::UITreeUpdater&>().hasCommittedLayout(
                                 std::declval<Tina::UI::UINodeId>())),
                             Tina::Core::Result<bool>>);
using SetEnabledResult = decltype(std::declval<Tina::UI::UITreeUpdater&>().setEnabled(
    std::declval<Tina::UI::UINodeId>(), true));
static_assert(std::is_same_v<SetEnabledResult, Tina::Core::Status>);
using SetTextLineClampResult = decltype(
    std::declval<Tina::UI::UITreeUpdater&>().setTextLineClamp(
        std::declval<Tina::UI::UINodeId>(), {}));
static_assert(std::is_same_v<SetTextLineClampResult, Tina::Core::Status>);
using SetImageResult = decltype(std::declval<Tina::UI::UITreeUpdater&>().setImage(
    std::declval<Tina::UI::UINodeId>(), std::declval<const Tina::UI::UIImageContent&>()));
static_assert(std::is_same_v<SetImageResult, Tina::Core::Status>);
using ClearImageResult = decltype(
    std::declval<Tina::UI::UITreeUpdater&>().clearImage(std::declval<Tina::UI::UINodeId>()));
static_assert(std::is_same_v<ClearImageResult, Tina::Core::Status>);
using ImageResult = decltype(
    std::declval<const Tina::UI::UITreeUpdater&>().image(std::declval<Tina::UI::UINodeId>()));
static_assert(std::is_same_v<ImageResult, Tina::Core::Result<Tina::UI::UIImageContent>>);
