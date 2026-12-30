#pragma once

#include <tina/ui/UIControlBinding.hpp>
#include <tina/ui/UIPaint.hpp>

#include <memory>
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

// Closed interval in the same absolute units as UITrackKey::time.
struct UITrackTimeRange final {
    float first = 0;
    float last = 1;
    auto operator<=>(const UITrackTimeRange&) const = default;
};

struct UITrackConfig final {
    UITrackKind kind = UITrackKind::Curve;
    UILogicalSize size{360, 128};
    float duration = 1.0F;
    float snap = 0.0F;
    u8 lanes = 1;
    std::span<const UITrackKey> keys{};
    // Fixed at build. Zero reserves at least 128 slots and fits the seed keys.
    // Only timelines can exceed the inline capacity.
    usize keyCapacity = 0;
};

class UITrackEditor final : public UIControlBinding {
  public:
    static constexpr usize InlineKeyCapacity = 128;
    static constexpr usize MaximumTimelineKeyCapacity = 100'000;
    static constexpr usize TimelineMarkerCapacity = 192;
    [[nodiscard]] Core::Status build(UITreeUpdater& tree, UINodeId parent, const UITrackConfig& config);
    [[nodiscard]] Core::Status sync(UITreeUpdater& tree);
    [[nodiscard]] Core::Status insert(UITrackKey key);
    [[nodiscard]] Core::Status update(UITrackKey key);
    [[nodiscard]] Core::Status erase(u64 key);
    [[nodiscard]] Core::Status seek(float time);
    // Timelines only. Wheel zooms about the pointer, middle drag pans.
    // Sampling, edits and the playhead always use absolute time.
    [[nodiscard]] Core::Status setVisibleTimeRange(UITrackTimeRange range);
    [[nodiscard]] UITrackTimeRange visibleTimeRange() const noexcept { return m_range; }
    [[nodiscard]] usize keyCapacity() const noexcept { return m_keys.size(); }
    [[nodiscard]] Core::Result<UITrackKey> sample(float time, u8 lane = 0) const;
    [[nodiscard]] std::span<const UITrackKey> keys() const noexcept { return {m_keys.data(), m_count}; }
    [[nodiscard]] u64 selectedKey() const noexcept { return m_selection; }
    [[nodiscard]] float playhead() const noexcept { return m_time; }

  private:
    // Indexed by stable ID. Store a time coordinate instead of an array offset
    // so dragging one key past its neighbours only changes one index entry.
    struct KeyLocation { u64 key; float time; u8 lane; };
    [[nodiscard]] Core::Status loadKeys(std::span<const UITrackKey> keys, usize capacity);
    [[nodiscard]] bool validKey(const UITrackKey& key) const noexcept;
    [[nodiscard]] KeyLocation* location(u64 key) const noexcept;
    [[nodiscard]] Core::Status publishCurveOrGradient(UITreeUpdater& tree) const;
    [[nodiscard]] Core::Status publishTimeline(UITreeUpdater& tree) const;
    [[nodiscard]] std::span<const UITrackKey> visibleKeys(u8 lane) const noexcept;
    [[nodiscard]] usize nearestKey(UILogicalPoint p) const noexcept;
    [[nodiscard]] usize find(u64 key) const noexcept;
    [[nodiscard]] Core::Status store(UITrackKey key, bool replace);
    [[nodiscard]] UILogicalPoint handle(const UITrackKey& key) const noexcept;
    [[nodiscard]] float timeX(float time) const noexcept;
    [[nodiscard]] float timeAt(float x) const noexcept;
    void moveRange(double first, double span) noexcept;
    bool onPointer(const UIRoutedPointerEvent& event) noexcept override;
    UITrackKind m_kind{};
    UILogicalSize m_size{};
    float m_duration = 1.0F;
    float m_snap = 0.0F;
    u8 m_lanes = 1;
    std::array<UITrackKey, InlineKeyCapacity> m_inlineKeys{};
    std::unique_ptr<UITrackKey[]> m_largeKeys;
    std::unique_ptr<KeyLocation[]> m_locations;
    std::span<UITrackKey> m_keys{m_inlineKeys};
    usize m_count = 0;
    UITrackTimeRange m_range{};
    float m_time = 0.0F;
    u64 m_selection = 0;
    u64 m_nextKey = 1;
    u64 m_published = 0;
    enum class Drag : u8 { None, Move, Insert, Seek, Remove, Pan };
    Drag m_drag{};
    UITrackKey m_origin{};
    UILogicalPoint m_offset{};
    UILogicalPoint m_start{};
    float m_startTime = 0;
    UITrackTimeRange m_startRange{};
    u64 m_startSelection = 0;
};

} // namespace Tina::UI
