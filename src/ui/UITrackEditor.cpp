#include <tina/ui/UITrackEditor.hpp>
#include "detail/UIControlCanvas.hpp"

#include <tina/core/base/ScopeExit.hpp>

#include <algorithm>
#include <cmath>
#include <new>
#include <tuple>

namespace Tina::UI {
namespace {
constexpr float Inset = 8.0F;
constexpr float Ruler = 18.0F;
constexpr u8 MaxLanes = 16;
constexpr auto Accent = rgb(0x60d9f4);
constexpr auto Selected = rgb(0xffbc57);
constexpr auto Grid = rgb(0x343f56);
constexpr usize GridDivisions = 16;
constexpr double MaxWheelZoom = 1U << 22;

template<usize N>
void drawTimeGrid(Detail::ControlCanvas<N>& canvas, UILogicalSize size) noexcept
{
    for (usize i = 0; i <= GridDivisions; ++i)
    {
        const float fraction = static_cast<float>(i) / GridDivisions;
        const float x = Inset + fraction * (size.width - 2 * Inset);
        canvas.line({x, 4}, {x, size.height - 4}, Grid);
    }
}

bool earlier(const UITrackKey& a, const UITrackKey& b) noexcept
{
    return std::tie(a.lane, a.time) < std::tie(b.lane, b.time);
}

UITrackKey interpolate(UITrackKey a, const UITrackKey& b, float time) noexcept
{
    float t = (time - a.time) / (b.time - a.time);
    if (a.interpolation == UITrackInterpolation::Hold) t = 0;
    if (a.interpolation == UITrackInterpolation::Smooth) t = t * t * (3 - 2 * t);
    const auto mix = [t](u8 from, u8 to) {
        return static_cast<u8>(std::lround(std::lerp(static_cast<float>(from), static_cast<float>(to), t)));
    };
    a.color = rgba8(mix(a.color.red, b.color.red), mix(a.color.green, b.color.green),
                    mix(a.color.blue, b.color.blue), mix(a.color.alpha, b.color.alpha));
    a.time = time;
    a.value = std::lerp(a.value, b.value, t);
    a.key = 0;
    return a;
}
} // namespace

Core::Status UITrackEditor::build(UITreeUpdater& tree, UINodeId parent, const UITrackConfig& config)
{
    if (mounted() || config.kind > UITrackKind::Timeline || !Detail::validCanvasSize(config.size) ||
        !std::isfinite(config.duration) || config.duration <= 0 || !std::isfinite(config.snap) ||
        config.snap < 0 || config.snap > config.duration || !config.lanes || config.lanes > MaxLanes ||
        (config.kind != UITrackKind::Timeline && config.lanes != 1))
        return Core::failure(UIErrorCode::InvalidControlValue, "Invalid track configuration");
    m_kind = config.kind;
    m_size = config.size;
    m_duration = config.duration;
    m_snap = config.snap;
    m_lanes = config.lanes;
    m_range = {0, m_duration};
    m_time = 0;
    m_count = 0;
    m_selection = 0;
    m_nextKey = 1;
    m_drag = Drag::None;
    auto rollback = Core::makeScopeExit([this]() noexcept {
        m_count = 0;
        m_selection = 0;
        m_keys = m_inlineKeys;
        m_largeKeys.reset();
        m_locations.reset();
    });
    if (auto status = loadKeys(config.keys, config.keyCapacity); !status) return status;
    const auto name = m_kind == UITrackKind::Gradient ? "Gradient" : m_kind == UITrackKind::Curve ? "Curve" : "Timeline";
    auto root = tree.createElement(parent, Detail::controlCanvas(m_size, name));
    if (!root) return Core::failure(root.error());
    if (auto status = bind(tree, *root, m_kind == UITrackKind::Timeline); !status) return status;
    if (auto status = sync(tree); !status)
    {
        rollbackMount(tree);
        return status;
    }
    rollback.release();
    return Core::success();
}

bool UITrackEditor::validKey(const UITrackKey& key) const noexcept
{
    return key.key && key.time >= 0 && key.time <= m_duration && key.value >= 0 && key.value <= 1 &&
           key.lane < m_lanes && key.interpolation <= UITrackInterpolation::Smooth;
}

Core::Status UITrackEditor::loadKeys(std::span<const UITrackKey> seed, usize capacity)
{
    if (!capacity) capacity = (std::max)(InlineKeyCapacity, seed.size());
    const auto limit = m_kind == UITrackKind::Timeline ? MaximumTimelineKeyCapacity : InlineKeyCapacity;
    if (capacity > limit || seed.size() > capacity)
        return Core::failure(UIErrorCode::CapacityExceeded, "Track key capacity exceeded");

    std::unique_ptr<UITrackKey[]> large;
    std::unique_ptr<KeyLocation[]> locations;
    if (capacity > InlineKeyCapacity)
    {
        large.reset(new (std::nothrow) UITrackKey[capacity]);
        locations.reset(new (std::nothrow) KeyLocation[capacity]);
        if (!large || !locations) return Core::failure(UIErrorCode::CapacityExceeded, "Track allocation failed");
    }
    // Bulk import is O(n log n) even for reverse-order input. Do not sort
    // until the floating-point fields have passed validation.
    std::array<KeyLocation, InlineKeyCapacity> scratch;
    auto* index = locations ? locations.get() : scratch.data();
    auto* data = large ? large.get() : m_inlineKeys.data();
    for (usize i = 0; i < seed.size(); ++i)
    {
        const auto& key = seed[i];
        if (!validKey(key)) return Core::failure(UIErrorCode::InvalidControlValue, "Invalid track key, lane or time");
        data[i] = key;
        index[i] = {key.key, key.time, key.lane};
    }
    std::sort(index, index + seed.size(), [](const auto& a, const auto& b) { return a.key < b.key; });
    std::sort(data, data + seed.size(), earlier);
    for (usize i = 0; i < seed.size(); ++i)
    {
        if (i && (index[i - 1].key == index[i].key || !earlier(data[i - 1], data[i])))
            return Core::failure(UIErrorCode::InvalidControlValue, "Duplicate track ID or key time in a lane");
        if (index[i].key == m_nextKey) ++m_nextKey;
    }
    m_largeKeys = std::move(large);
    m_locations = std::move(locations);
    m_keys = {data, capacity};
    m_count = seed.size();
    return Core::success();
}

UITrackEditor::KeyLocation* UITrackEditor::location(u64 key) const noexcept
{
    auto* first = m_locations.get();
    return std::lower_bound(first, first + m_count, key,
                            [](const KeyLocation& item, u64 id) { return item.key < id; });
}

usize UITrackEditor::find(u64 key) const noexcept
{
    if (m_locations)
    {
        const auto* at = location(key);
        if (at == m_locations.get() + m_count || at->key != key) return m_count;
        const auto* first = m_keys.data();
        const UITrackKey probe{.time = at->time, .lane = at->lane};
        return static_cast<usize>(std::lower_bound(first, first + m_count, probe, earlier) - first);
    }
    for (usize i = 0; i < m_count; ++i) if (m_keys[i].key == key) return i;
    return m_count;
}

Core::Status UITrackEditor::store(UITrackKey key, bool replace)
{
    const auto i = find(key.key);
    if (!validKey(key) || (i != m_count) != replace)
        return Core::failure(UIErrorCode::InvalidControlValue, "Invalid track key, lane or time");
    if (!replace && m_count == keyCapacity()) return Core::failure(UIErrorCode::CapacityExceeded, "Track is full");
    if (replace && m_keys[i] == key && m_selection == key.key) return Core::success();
    auto* first = m_keys.data();
    auto* place = std::lower_bound(first, first + m_count, key, earlier);
    if (place != first + m_count && place->key != key.key && !earlier(key, *place))
        return Core::failure(UIErrorCode::InvalidControlValue, "Duplicate key time in a lane");
    if (m_locations)
    {
        auto* at = location(key.key);
        auto* end = m_locations.get() + m_count;
        if (!replace) std::move_backward(at, end, end + 1);
        *at = {key.key, key.time, key.lane};
    }
    if (place > first + i)
    {
        std::move(first + i + 1, place, first + i);
        --place;
    }
    else if (place < first + i) std::move_backward(place, first + i, first + i + 1);
    *place = key;
    if (!replace) ++m_count;
    m_selection = key.key;
    changed();
    return Core::success();
}

Core::Status UITrackEditor::insert(UITrackKey key) { return store(key, false); }
Core::Status UITrackEditor::update(UITrackKey key) { return store(key, true); }

Core::Status UITrackEditor::erase(u64 key)
{
    const auto i = find(key);
    if (i == m_count) return Core::failure(UIErrorCode::InvalidControlValue, "Missing key");
    if (m_locations)
    {
        auto* at = location(key);
        std::move(at + 1, m_locations.get() + m_count, at);
    }
    std::move(m_keys.begin() + i + 1, m_keys.begin() + m_count, m_keys.begin() + i);
    --m_count;
    if (key == m_selection) m_selection = 0;
    changed();
    return Core::success();
}

Core::Status UITrackEditor::seek(float time)
{
    if (!std::isfinite(time)) return Core::failure(UIErrorCode::InvalidControlValue, "Invalid playhead");
    time = std::clamp(time, 0.0F, m_duration);
    if (time != m_time)
    {
        m_time = time;
        changed();
    }
    return Core::success();
}

Core::Status UITrackEditor::setVisibleTimeRange(UITrackTimeRange range)
{
    if (!mounted()) return Core::failure(UIErrorCode::InvalidNode, "Track is not mounted");
    if (m_kind != UITrackKind::Timeline || dragging() ||
        !(range.first >= 0 && range.first < range.last && range.last <= m_duration))
        return Core::failure(UIErrorCode::InvalidControlValue, "Invalid time range or active track gesture");
    if (range != m_range)
    {
        m_range = range;
        changed();
    }
    return Core::success();
}

void UITrackEditor::moveRange(double first, double span) noexcept
{
    first = std::clamp(first, 0.0, m_duration - span);
    UITrackTimeRange next{static_cast<float>(first), static_cast<float>(first + span)};
    // A tightly zoomed window can be narrower than a float ULP after a pan.
    if (next.first == next.last)
    {
        if (next.last == m_duration) next.first = std::nextafter(next.last, 0.0F);
        else next.last = std::nextafter(next.first, m_duration);
    }
    if (next != m_range)
    {
        m_range = next;
        changed();
    }
}

Core::Result<UITrackKey> UITrackEditor::sample(float time, u8 lane) const
{
    if (!std::isfinite(time) || lane >= m_lanes)
        return Core::failure(UIErrorCode::InvalidControlValue, "Invalid sample time or lane");
    const UITrackKey probe{.time = time, .lane = lane};
    const auto range = keys();
    auto right = std::lower_bound(range.begin(), range.end(), probe, earlier);
    const bool hasRight = right != range.end() && right->lane == lane;
    const bool hasLeft = right != range.begin() && (right - 1)->lane == lane;
    if (hasRight && (!hasLeft || right->time == time)) return *right;
    if (!hasLeft) return Core::failure(UIErrorCode::InvalidControlValue, "Empty track lane");
    if (!hasRight) return *(right - 1);
    return interpolate(*(right - 1), *right, time);
}

std::span<const UITrackKey> UITrackEditor::visibleKeys(u8 lane) const noexcept
{
    const auto* data = m_keys.data();
    const auto* first = std::lower_bound(data, data + m_count, UITrackKey{.time = m_range.first, .lane = lane}, earlier);
    const auto* end = std::upper_bound(first, data + m_count, UITrackKey{.time = m_range.last, .lane = lane}, earlier);
    return {first, end};
}

float UITrackEditor::timeX(float time) const noexcept
{
    const double fraction = (static_cast<double>(time) - m_range.first) /
                            (static_cast<double>(m_range.last) - m_range.first);
    return static_cast<float>(Inset + fraction * (m_size.width - 2 * Inset));
}

UILogicalPoint UITrackEditor::handle(const UITrackKey& key) const noexcept
{
    const float x = timeX(key.time);
    if (m_kind == UITrackKind::Timeline)
        return {x, Ruler + (key.lane + 0.5F) * (m_size.height - Ruler) / m_lanes};
    if (m_kind == UITrackKind::Gradient) return {x, m_size.height - Inset};
    return {x, Inset + (1 - key.value) * (m_size.height - 2 * Inset)};
}

float UITrackEditor::timeAt(float x) const noexcept
{
    const double fraction = std::clamp((static_cast<double>(x) - Inset) / (m_size.width - 2 * Inset), 0.0, 1.0);
    const double t = std::lerp(static_cast<double>(m_range.first), static_cast<double>(m_range.last), fraction);
    if (m_snap == 0) return static_cast<float>(t);
    const auto snapped = std::round(t / m_snap) * m_snap;
    return static_cast<float>(std::clamp(snapped, static_cast<double>(m_range.first), static_cast<double>(m_range.last)));
}

usize UITrackEditor::nearestKey(UILogicalPoint p) const noexcept
{
    float best = 9.0F * 9.0F;
    usize nearest = m_count;
    const auto consider = [&](const UITrackKey& key) {
        const auto at = handle(key);
        const float dx = at.x - p.x;
        const float dy = at.y - p.y;
        const float distance = dx * dx + dy * dy;
        if (distance <= best)
        {
            best = distance;
            nearest = static_cast<usize>(&key - m_keys.data());
        }
    };
    if (m_kind != UITrackKind::Timeline)
    {
        for (const auto& key : keys()) consider(key);
        return nearest;
    }
    // Each lane has a constant Y. Its nearest real key is one of the two
    // neighbours of the unsnapped pointer, even in a dense overview.
    for (u8 lane = 0; lane < m_lanes; ++lane)
    {
        const auto visible = visibleKeys(lane);
        const auto right = std::lower_bound(visible.begin(), visible.end(), p.x,
            [this](const UITrackKey& key, float x) { return timeX(key.time) < x; });
        if (right != visible.begin()) consider(*(right - 1));
        if (right != visible.end()) consider(*right);
    }
    return nearest;
}

bool UITrackEditor::onPointer(const UIRoutedPointerEvent& event) noexcept
{
    using Kind = UIRoutedPointerEventKind;
    using Button = Platform::PointerButton;
    const auto kind = event.input().kind;
    const auto p = event.localPosition();
    if (kind == Kind::Wheel)
    {
        const float delta = event.input().delta.y;
        if (m_kind != UITrackKind::Timeline || delta == 0) return false;
        const double anchor = std::clamp((static_cast<double>(p.x) - Inset) / (m_size.width - 2 * Inset), 0.0, 1.0);
        const double span = static_cast<double>(m_range.last) - m_range.first;
        const double zoomed = span * std::exp2(std::clamp(delta, -8.0F, 8.0F) * -0.25);
        const double next = std::clamp(zoomed, (std::min)(span, m_duration / MaxWheelZoom), static_cast<double>(m_duration));
        moveRange(m_range.first + (span - next) * anchor, next);
        return true;
    }
    if (kind == Kind::PointerCancel)
    {
        if (m_drag == Drag::Move) (void)update(m_origin);
        if (m_drag == Drag::Insert) (void)erase(m_origin.key);
        if (m_drag == Drag::Seek) (void)seek(m_startTime);
        if (m_drag == Drag::Pan) m_range = m_startRange;
        m_selection = m_startSelection;
        m_drag = Drag::None;
        changed();
        return true;
    }
    if (kind == Kind::ButtonDown)
    {
        m_drag = Drag::None;
        m_startSelection = m_selection;
        m_start = p;
        m_startTime = m_time;
        m_offset = {};
        if (m_kind == UITrackKind::Timeline && event.input().button == Button::Middle)
        {
            m_startRange = m_range;
            m_drag = Drag::Pan;
            return true;
        }
        const bool ruler = m_kind == UITrackKind::Timeline && p.y < Ruler;
        const auto nearest = ruler ? m_count : nearestKey(p);
        if (event.input().button == Button::Secondary)
        {
            if (nearest == m_count) return false;
            m_origin = m_keys[nearest];
            m_drag = Drag::Remove;
            return true;
        }
        if (event.input().button != Button::Primary) return false;
        if (ruler) m_drag = Drag::Seek;
        else if (nearest != m_count)
        {
            m_origin = m_keys[nearest];
            const auto at = handle(m_origin);
            m_offset = {p.x - at.x, p.y - at.y};
            m_selection = m_origin.key;
            m_drag = Drag::Move;
            changed();
            return true;
        }
        else
        {
            if (m_count == keyCapacity()) return false;
            while (!m_nextKey || find(m_nextKey) != m_count) ++m_nextKey;
            m_origin = {.key = m_nextKey++, .time = timeAt(p.x)};
            if (m_kind == UITrackKind::Gradient && m_count)
            {
                auto color = sample(m_origin.time);
                if (color) m_origin.color = color->color;
            }
            m_drag = Drag::Insert;
        }
    }
    if (m_drag == Drag::Pan)
    {
        const double span = static_cast<double>(m_startRange.last) - m_startRange.first;
        const double delta = (static_cast<double>(m_start.x) - p.x) / (m_size.width - 2 * Inset);
        moveRange(m_startRange.first + delta * span, span);
    }
    else if (m_drag == Drag::Seek) (void)seek(timeAt(p.x));
    else if (m_drag == Drag::Remove)
    {
        if (kind == Kind::ButtonUp) (void)erase(m_origin.key);
    }
    else if (m_drag == Drag::Insert || m_drag == Drag::Move)
    {
        if (m_drag == Drag::Move && kind == Kind::ButtonUp && p == m_start && find(m_origin.key) != m_count)
        {
            (void)update(m_origin);
            m_drag = Drag::None;
            return true;
        }
        auto key = m_origin;
        key.time = timeAt(p.x - m_offset.x);
        if (m_kind == UITrackKind::Curve)
            key.value = std::clamp(1 - (p.y - m_offset.y - Inset) / (m_size.height - 2 * Inset), 0.0F, 1.0F);
        if (m_kind == UITrackKind::Timeline)
            key.lane = static_cast<u8>(std::clamp((p.y - m_offset.y - Ruler) * m_lanes / (m_size.height - Ruler),
                                                 0.0F, static_cast<float>(m_lanes - 1)));
        if (kind == Kind::ButtonDown)
        {
            if (!insert(key)) { m_drag = Drag::None; return false; }
        }
        else (void)update(key);
    }
    if (kind == Kind::ButtonUp) m_drag = Drag::None;
    return true;
}

Core::Status UITrackEditor::sync(UITreeUpdater& tree)
{
    if (!tree.isAlive(root())) return Core::failure(UIErrorCode::InvalidNode, "Track has expired");
    if (auto rect = tree.committedLayoutRect(root()); rect && Detail::validCanvasSize(rect->size()) && rect->size() != m_size)
    {
        m_size = rect->size();
        changed();
    }
    if (revision() == m_published) return Core::success();
    auto status = m_kind == UITrackKind::Timeline ? publishTimeline(tree) : publishCurveOrGradient(tree);
    if (status) m_published = revision();
    return status;
}

Core::Status UITrackEditor::publishTimeline(UITreeUpdater& tree) const
{
    Detail::ControlCanvas<GridDivisions + 1 + MaxLanes + 2 + TimelineMarkerCapacity> canvas;
    drawTimeGrid(canvas, m_size);
    std::array<std::span<const UITrackKey>, MaxLanes> rows{};
    usize active = 0;
    usize total = 0;
    for (u8 lane = 0; lane < m_lanes; ++lane)
    {
        const float y = Ruler + lane * (m_size.height - Ruler) / m_lanes;
        canvas.line({0, y}, {m_size.width, y}, Grid);
        const auto row = visibleKeys(lane);
        if (!row.empty()) rows[active++] = row;
        total += row.size();
    }
    const auto visible = [this](float t) { return t >= m_range.first && t <= m_range.last; };
    if (visible(m_time))
    {
        const float x = timeX(m_time);
        canvas.line({x, 0}, {x, m_size.height}, Selected, 2);
        canvas.rect({x - 4, 2, 8, 9}, Selected);
    }
    const auto selected = m_selection ? find(m_selection) : m_count;
    const bool highlight = selected != m_count && visible(m_keys[selected].time);
    const bool dense = total > TimelineMarkerCapacity;
    usize remaining = TimelineMarkerCapacity;
    if (dense)
    {
        // Sparse rows take only the slots they need. Split the remaining
        // budget evenly among dense rows, reserving the exact selected key.
        if (highlight) --remaining;
        std::sort(rows.begin(), rows.begin() + active, [](auto a, auto b) { return a.size() < b.size(); });
    }
    const auto dot = [&](const UITrackKey& key) {
        if (key.key != m_selection) canvas.dot(handle(key), 5.0F, Accent);
    };
    for (usize i = 0; i < active; ++i)
    {
        const auto row = rows[i];
        const auto slots = dense ? (std::min)(row.size(), remaining / (active - i)) : row.size();
        remaining -= slots;
        if (row.size() == slots)
        {
            for (const auto& key : row) dot(key);
            continue;
        }
        // Jump between time buckets by binary search. Each occupied bucket
        // draws one dot or a bar spanning its first and last actual keys.
        auto first = row.begin();
        for (usize j = 1; j <= slots && first != row.end(); ++j)
        {
            const double edge = std::lerp(static_cast<double>(m_range.first), static_cast<double>(m_range.last),
                                           static_cast<double>(j) / static_cast<double>(slots));
            const auto end = j == slots ? row.end() : std::lower_bound(first, row.end(), edge,
                [](const UITrackKey& key, double t) { return key.time < t; });
            if (end == first) continue;
            if (end == first + 1) dot(*first);
            else
            {
                const auto a = handle(*first);
                const auto b = handle(*(end - 1));
                canvas.rect({a.x - 2, a.y - 2, b.x - a.x + 4, 4}, Accent);
            }
            first = end;
        }
    }
    if (highlight) canvas.dot(handle(m_keys[selected]), 7.0F, Selected);
    return canvas.publish(tree, root());
}

Core::Status UITrackEditor::publishCurveOrGradient(UITreeUpdater& tree) const
{
    Detail::ControlCanvas<544> canvas;
    const float width = m_size.width - 2 * Inset;
    const float height = m_size.height;
    if (m_kind == UITrackKind::Gradient)
    {
        if (m_count)
        {
            for (int i = 0; i < 96; ++i)
            {
                const auto color = sample((static_cast<float>(i) / 95) * m_duration);
                if (!color) return Core::failure(color.error());
                canvas.rect({Inset + static_cast<float>(i) * width / 96, 4, width / 96 + 0.1F, height - 18}, color->color);
            }
        }
    }
    else
    {
        drawTimeGrid(canvas, m_size);
        for (int i = 0; i <= 4; ++i)
        {
            const float y = Inset + static_cast<float>(i) * (height - 2 * Inset) / 4;
            canvas.line({Inset, y}, {Inset + width, y}, Grid);
        }
        for (usize i = 1; i < m_count; ++i)
        {
            const auto& a = m_keys[i - 1];
            const auto& b = m_keys[i];
            auto previous = handle(a);
            if (a.interpolation == UITrackInterpolation::Hold)
            {
                const UILogicalPoint corner{handle(b).x, previous.y};
                canvas.line(previous, corner, Accent, 2);
                previous = corner;
            }
            if (a.interpolation == UITrackInterpolation::Smooth)
            {
                const auto steps = 1 + static_cast<int>(96.0F * ((b.time - a.time) / m_duration));
                for (int j = 1; j < steps; ++j)
                {
                    const auto t = std::lerp(a.time, b.time, static_cast<float>(j) / static_cast<float>(steps));
                    const auto point = handle(interpolate(a, b, t));
                    canvas.line(previous, point, Accent, 2);
                    previous = point;
                }
            }
            canvas.line(previous, handle(b), Accent, 2);
        }
    }
    for (const auto& key : keys())
    {
        const auto point = handle(key);
        const bool selected = key.key == m_selection;
        canvas.dot(point, selected ? 7.0F : 5.0F, selected ? Selected : Accent);
        if (m_kind == UITrackKind::Gradient) canvas.dot(point, 3.5F, key.color);
    }
    return canvas.publish(tree, root());
}

} // namespace Tina::UI
