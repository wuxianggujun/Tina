#pragma once

#include <tina/core/error/Result.hpp>
#include <tina/ui/UIEventRouting.hpp>
#include <tina/ui/UIRoutedPointerListenerToken.hpp>

#include <array>
#include <utility>

namespace Tina::UI {

// Application-defined stable identities. Zero in either field declines the press.
struct UIDragPayload final {
    u64 type = 0;
    u64 key = 0;
    auto operator<=>(const UIDragPayload&) const = default;
};

enum class UIDragPhase : u8 { Start, Enter, Over, Leave, Drop, Cancel };

struct UIDragPreview final {
    UIDragPayload payload{};
    UINodeId source{};
    Platform::PointerId pointer = Platform::PrimaryPointerId;
    UILogicalPoint origin{};
    UILogicalPoint position{};
    UIKeyModifiers modifiers{};
    // Empty outside an accepted target. Coordinates are window logical units.
    UINodeId target{};
    UILogicalRect targetRect{};
};

struct UIDragDropConfig final {
    float threshold = 4.0F;
    void* state = nullptr;
    // Query once at press, before a virtualized item can be rebound.
    UIDragPayload (*pick)(const void*, const UIRoutedPointerEvent&) noexcept = nullptr;
    // Pure query, nearest candidate first. Release always rechecks acceptance.
    bool (*accept)(const void*, const UIDragPreview&) noexcept = nullptr;
    // Borrowed for this call only. Defer tree edits until after dispatch.
    void (*notify)(void*, UIDragPhase, const UIDragPreview&) noexcept = nullptr;
};

// One owner-thread gesture per binding. The source may delegate presses from
// descendants. Keep this object and callback state alive through dispatch.
class UIDragDrop final {
  public:
    UIDragDrop() noexcept = default;
    UIDragDrop(const UIDragDrop&) = delete;
    UIDragDrop& operator=(const UIDragDrop&) = delete;

    // Works with both tree updaters. The updater is never retained, and a
    // partial listener reservation cannot destroy the borrowed source node.
    template <class TreeUpdater>
    [[nodiscard]] Core::Status bind(TreeUpdater& tree, UINodeId source, const UIDragDropConfig& config)
    {
        if (auto status = validate(config); !status) return status;
        using Kind = UIRoutedPointerEventKind;
        constexpr std::array kinds{Kind::ButtonDown, Kind::Move, Kind::ButtonUp, Kind::PointerCancel};
        std::array<UIRoutedPointerListenerToken, kinds.size()> tokens{};
        for (usize i = 0; i < kinds.size(); ++i)
        {
            auto token = tree.addRoutedPointerListener(
                {source, kinds[i], UIEventPhaseMask::Target | UIEventPhaseMask::Bubble},
                UIRoutedPointerCallback{[this](UIRoutedPointerEvent& event) noexcept { route(event); }});
            if (!token) return Core::failure(token.error());
            tokens[i] = std::move(*token);
        }
        m_tokens = std::move(tokens);
        m_config = config;
        m_drag = {};
        m_started = false;
        return Core::success();
    }

    // Null until the threshold is crossed, and again after Drop or Cancel.
    [[nodiscard]] const UIDragPreview* preview() const noexcept { return m_started ? &m_drag : nullptr; }

  private:
    [[nodiscard]] Core::Status validate(const UIDragDropConfig& config) const;
    void route(UIRoutedPointerEvent& event) noexcept;
    void retarget(const UIRoutedPointerEvent& event) noexcept;
    void finish(bool drop) noexcept;

    UIDragDropConfig m_config{};
    UIDragPreview m_drag{};
    bool m_started = false;
    std::array<UIRoutedPointerListenerToken, 4> m_tokens{};
};

} // namespace Tina::UI
