#pragma once

#include <tina/core/error/Result.hpp>
#include <tina/ui/UIEventRouting.hpp>
#include <tina/ui/UIRoutedPointerListenerToken.hpp>

#include <array>
#include <optional>

namespace Tina::UI {

class UITreeUpdater;

// Owner-thread controller. Its stable address is borrowed only by its own five
// listener tokens. Destroying the controller disconnects them, leaving the tree
// under the root owner's lifetime. Call sync after input and before publication.
class UIControlBinding {
  public:
    UIControlBinding(const UIControlBinding&) = delete;
    UIControlBinding& operator=(const UIControlBinding&) = delete;
    [[nodiscard]] UINodeId root() const noexcept { return m_root; }
    [[nodiscard]] bool dragging() const noexcept { return m_pointer.has_value(); }
    [[nodiscard]] u64 revision() const noexcept { return m_revision; }

  protected:
    UIControlBinding() noexcept = default;
    ~UIControlBinding() = default;
    [[nodiscard]] Core::Status bind(UITreeUpdater& tree, UINodeId node, bool wheel = false);
    void rollbackMount(UITreeUpdater& tree) noexcept;
    [[nodiscard]] bool mounted() const noexcept { return m_tokens[0].isActive(); }
    void changed() noexcept { ++m_revision; }
    // True on down claims this gesture. Move, up and cancellation are delivered
    // only for that pointer. A secondary down may also perform a one-shot edit.
    virtual bool onPointer(const UIRoutedPointerEvent& event) noexcept = 0;

  private:
    void route(UIRoutedPointerEvent& event) noexcept;
    UINodeId m_root{};
    std::optional<Platform::PointerId> m_pointer{};
    Platform::PointerButton m_button{};
    u64 m_revision = 0;
    std::array<UIRoutedPointerListenerToken, 5> m_tokens{};
};

} // namespace Tina::UI
