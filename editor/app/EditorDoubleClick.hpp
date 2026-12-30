#pragma once

#include <tina/core/time/MonotonicClock.hpp>
#include <tina/ui/UIEventRouting.hpp>

namespace Tina::EditorApp::WorkspaceInternal {

[[nodiscard]] std::chrono::milliseconds editorDoubleClickInterval() noexcept;

[[nodiscard]] inline bool reachedDragThreshold(UI::UILogicalPoint start,
                                               UI::UILogicalPoint point) noexcept
{
    const float dx = point.x - start.x;
    const float dy = point.y - start.y;
    return dx * dx + dy * dy >= 25.0F; // Five logical pixels.
}

// Virtual rows recycle their nodes. Pair two complete primary clicks by the
// model key and pointer, measuring down-to-down time independently of FPS.
template <typename Key>
class EditorDoubleClick final {
public:
    void press(const UI::UIPointerInputEvent& input, Key key,
               Core::MonotonicTimePoint now = Core::MonotonicNativeClock::now()) noexcept
    {
        const bool second = phase_ == Phase::Released && key == key_ &&
                            input.pointer == pointer_ &&
                            !reachedDragThreshold(position_, input.position) &&
                            now - pressedAt_ <= editorDoubleClickInterval();
        phase_ = second ? Phase::SecondDown : Phase::FirstDown;
        key_ = key;
        pointer_ = input.pointer;
        position_ = input.position;
        pressedAt_ = now;
    }

    [[nodiscard]] bool release(const UI::UIPointerInputEvent& input, Key key) noexcept
    {
        if (input.pointer != pointer_) {
            return false;
        }
        if (key != key_ || reachedDragThreshold(position_, input.position)) {
            reset();
            return false;
        }
        const bool completed = phase_ == Phase::SecondDown;
        phase_ = phase_ == Phase::FirstDown ? Phase::Released : Phase::Idle;
        return completed;
    }

    void reset() noexcept { phase_ = Phase::Idle; }

private:
    enum class Phase { Idle, FirstDown, Released, SecondDown };
    Phase phase_ = Phase::Idle;
    Key key_{};
    Platform::PointerId pointer_{};
    UI::UILogicalPoint position_{};
    Core::MonotonicTimePoint pressedAt_{};
};

} // namespace Tina::EditorApp::WorkspaceInternal
