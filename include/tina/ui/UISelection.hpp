#pragma once

#include <tina/core/base/Types.hpp>
#include <tina/ui/UIShortcut.hpp>

#include <algorithm>
#include <array>
#include <span>

namespace Tina::UI {

namespace Detail { struct UISelectionWriter; }

enum class UISelectionMode : u8 { Replace, Toggle, Range, AddRange };

[[nodiscard]] constexpr UISelectionMode selectionMode(UIKeyModifiers keys) noexcept
{
    const bool add = keys.control || keys.super;
    return keys.shift ? (add ? UISelectionMode::AddRange : UISelectionMode::Range)
                      : (add ? UISelectionMode::Toggle : UISelectionMode::Replace);
}

// Exclusively borrowed by one view. Keys survive reordering and tree collapse.
class UIMultiSelection final {
  public:
    static constexpr usize Capacity = 1024;
    [[nodiscard]] std::span<const u64> keys() const noexcept { return {m_keys.data(), m_size}; }
    [[nodiscard]] bool contains(u64 key) const noexcept
    {
        return std::binary_search(m_keys.begin(), m_keys.begin() + m_size, key);
    }
    [[nodiscard]] u64 anchorKey() const noexcept { return m_anchor; }

  private:
    friend struct Detail::UISelectionWriter;
    std::array<u64, Capacity> m_keys{};
    usize m_size = 0;
    u64 m_anchor = 0;
    u64 m_anchorIndex = 0;
};

} // namespace Tina::UI
