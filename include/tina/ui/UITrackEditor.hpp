#pragma once

#include <tina/ui/UIControlBinding.hpp>
#include <tina/ui/UIPaint.hpp>

#include <span>

namespace Tina::UI {

enum class UITrackKind : u8 { Gradient, Curve, Timeline };
enum class UITrackInterpolation : u8 { Linear, Hold, Smooth };

// Time is in caller units, curve values are normalized. Timeline lanes allow
// coincident times across lanes. An outgoing segment owns the interpolation.
struct UITrackKey final {
    u64 key = 0;
    float time = 0;
    float value = 0;
    UIStraightSrgba8Color color = rgb(0xffffff);
    u8 lane = 0;
    UITrackInterpolation interpolation = UITrackInterpolation::Linear;

    auto operator<=>(const UITrackKey&) const = default;
};

struct UITrackConfig final {
    UITrackKind kind = UITrackKind::Curve;
    UILogicalSize size{360, 128};
    float duration = 1.0F;
    float snap = 0.0F;
    u8 lanes = 1;
    std::span<const UITrackKey> keys{};
};

class UITrackEditor final : public UIControlBinding {
  public:
    static constexpr usize Capacity = 128;
    [[nodiscard]] Core::Status build(UITreeUpdater& tree, UINodeId parent, const UITrackConfig& config);
    [[nodiscard]] Core::Status sync(UITreeUpdater& tree);
    [[nodiscard]] Core::Status insert(UITrackKey key);
    [[nodiscard]] Core::Status update(UITrackKey key);
    [[nodiscard]] Core::Status erase(u64 key);
    [[nodiscard]] Core::Status seek(float time);
    [[nodiscard]] Core::Result<UITrackKey> sample(float time, u8 lane = 0) const;
    [[nodiscard]] std::span<const UITrackKey> keys() const noexcept { return {m_keys.data(), m_count}; }
    [[nodiscard]] u64 selectedKey() const noexcept { return m_selection; }
    [[nodiscard]] float playhead() const noexcept { return m_time; }

  private:
    [[nodiscard]] Core::Status publish(UITreeUpdater& tree);
    [[nodiscard]] usize find(u64 key) const noexcept;
    [[nodiscard]] Core::Status store(UITrackKey key, bool replace);
    [[nodiscard]] UILogicalPoint handle(const UITrackKey& key) const noexcept;
    [[nodiscard]] float timeAt(float x) const noexcept;
    bool onPointer(const UIRoutedPointerEvent& event) noexcept override;
    UITrackKind m_kind{};
    UILogicalSize m_size{};
    float m_duration = 1.0F;
    float m_snap = 0.0F;
    u8 m_lanes = 1;
    std::array<UITrackKey, Capacity> m_keys{};
    usize m_count = 0;
    float m_time = 0.0F;
    u64 m_selection = 0;
    u64 m_nextKey = 1;
    u64 m_published = 0;
    enum class Drag : u8 { None, Move, Insert, Seek, Remove };
    Drag m_drag{};
    UITrackKey m_origin{};
    UILogicalPoint m_offset{};
    UILogicalPoint m_start{};
    float m_startTime = 0;
    u64 m_startSelection = 0;
};

} // namespace Tina::UI
