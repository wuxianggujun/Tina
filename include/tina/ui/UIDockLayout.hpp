#pragma once

#include <tina/ui/UIControlBinding.hpp>

#include <array>
#include <cstddef>
#include <span>
#include <string_view>

namespace Tina::UI {

enum class UIDockPlacement : u8 { Center, Left, Right, Top, Bottom };

struct UIDockPanel final {
    u64 key = 0;
    std::string_view title{};
};

struct UIDockPanelParts final {
    u64 key = 0;
    UINodeId tab{};
    UINodeId content{};
};

// A binary split tree over tab groups. Tab and content nodes retain their
// parent and generation through splitting, redocking and empty-group collapse.
class UIDockLayout final : public UIControlBinding {
    static constexpr usize HeaderBytes = 6;
    static constexpr usize SplitBytes = 1 + sizeof(u32);
    static constexpr usize TabGroupBytes = 3;
    static constexpr usize PanelBytes = 1 + sizeof(u64);

  public:
    static constexpr usize Capacity = 16;
    static constexpr u8 LayoutSchemaVersion = 1;
    // Header, at most Capacity tab groups and panels, and one fewer split.
    static constexpr usize MaxLayoutBytes = HeaderBytes + Capacity * (TabGroupBytes + PanelBytes)
        + (Capacity - 1) * SplitBytes;
    [[nodiscard]] Core::Status build(UITreeUpdater& tree, UINodeId parent,
        std::span<const UIDockPanel> panels, UILogicalSize size);
    [[nodiscard]] Core::Status dock(u64 key, u64 target, UIDockPlacement placement, float fraction = 0.5F);
    [[nodiscard]] Core::Status activate(u64 key);
    // Save only the returned byte count. Restore requires the same set of panel
    // keys. All three operations require a mounted, idle dock. Call sync after
    // restore/reset to publish geometry without replacing the content nodes.
    [[nodiscard]] Core::Result<usize> saveLayout(std::span<std::byte> output) const;
    [[nodiscard]] Core::Status restoreLayout(std::span<const std::byte> bytes);
    [[nodiscard]] Core::Status resetLayout();
    [[nodiscard]] Core::Status sync(UITreeUpdater& tree);
    [[nodiscard]] const UIDockPanelParts* panel(u64 key) const noexcept;
    [[nodiscard]] bool active(u64 key) const noexcept;
    [[nodiscard]] UILogicalRect panelRect(u64 key) const noexcept;

  private:
    static constexpr u8 None = 255;
    struct Group final {
        bool used = false;
        bool vertical = false;
        float fraction = 0.5F;
        u8 first = None;
        u8 second = None;
        u8 active = None;
        UILogicalRect rect{};
        UILogicalRect divider{};
    };
    struct Panel final {
        UIDockPanelParts parts{};
        u8 group = 0;
        UILogicalRect tab{};
    };
    [[nodiscard]] u8 index(u64 key) const noexcept;
    [[nodiscard]] Core::Status checkLayoutAccess() const;
    void setDefaultLayout() noexcept;
    void replaceGroup(u8 from, u8 to) noexcept;
    void detach(u8 panel) noexcept;
    void arrange(u8 group, UILogicalRect rect) noexcept;
    void updateGeometry() noexcept;
    bool onPointer(const UIRoutedPointerEvent& event) noexcept override;
    std::array<Group, 2 * Capacity - 1> m_groups{};
    std::array<Panel, Capacity> m_panels{};
    // Visual order is independent of the stable storage returned by panel().
    std::array<u8, Capacity> m_order{};
    u8 m_count = 0;
    UILogicalSize m_size{};
    u8 m_tab = None;
    u8 m_split = None;
    float m_initialFraction = 0;
    UILogicalPoint m_start{};
    UINodeId m_indicator{};
    UILogicalRect m_preview{};
    u64 m_published = 0;
};

} // namespace Tina::UI
