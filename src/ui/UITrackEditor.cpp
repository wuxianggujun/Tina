#include <tina/ui/UITrackEditor.hpp>
#include "detail/UIControlCanvas.hpp"

#include <tina/core/base/ScopeExit.hpp>

#include <algorithm>
#include <cmath>
#include <tuple>

namespace Tina::UI {
namespace {
constexpr float Inset = 8.0F;
constexpr float Ruler = 18.0F;
constexpr auto Accent = rgb(0x60d9f4);
constexpr auto Selected = rgb(0xffbc57);
constexpr auto Grid = rgb(0x343f56);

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
        config.snap < 0 || config.snap > config.duration || !config.lanes || config.lanes > 16 ||
        (config.kind != UITrackKind::Timeline && config.lanes != 1))
        return Core::failure(UIErrorCode::InvalidControlValue, "Invalid track configuration");
    m_kind = config.kind;
    m_size = config.size;
    m_duration = config.duration;
    m_snap = config.snap;
    m_lanes = config.lanes;
    m_time = 0;
    m_count = 0;
    m_nextKey = 1;
    m_drag = Drag::None;
    auto rollback = Core::makeScopeExit([this]() noexcept {
        m_count = 0;
        m_selection = 0;
    });
    for (const auto& key : config.keys)
    {
        if (auto status = insert(key); !status) return status;
    }
    m_selection = 0;
    const auto name = m_kind == UITrackKind::Gradient ? "Gradient" : m_kind == UITrackKind::Curve ? "Curve" : "Timeline";
    auto root = tree.createElement(parent, Detail::controlCanvas(m_size, name));
    if (!root) return Core::failure(root.error());
    if (auto status = bind(tree, *root); !status) return status;
    if (auto status = sync(tree); !status)
    {
        rollbackMount(tree);
        return status;
    }
    rollback.release();
    return Core::success();
}

usize UITrackEditor::find(u64 key) const noexcept
{
    for (usize i = 0; i < m_count; ++i) if (m_keys[i].key == key) return i;
    return m_count;
}

Core::Status UITrackEditor::store(UITrackKey key, bool replace)
{
    const auto i = find(key.key);
    if (key.key == 0 || (i != m_count) != replace || !std::isfinite(key.time) || key.time < 0 ||
        key.time > m_duration || !std::isfinite(key.value) || key.value < 0 || key.value > 1 ||
        key.lane >= m_lanes || key.interpolation > UITrackInterpolation::Smooth)
        return Core::failure(UIErrorCode::InvalidControlValue, "Invalid track key, lane or time");
    if (!replace && m_count == Capacity) return Core::failure(UIErrorCode::CapacityExceeded, "Track is full");
    for (const auto& other : keys())
        if (other.key != key.key && other.lane == key.lane && other.time == key.time)
            return Core::failure(UIErrorCode::InvalidControlValue, "Duplicate key time in a lane");
    if (replace && m_keys[i] == key && m_selection == key.key) return Core::success();
    if (!replace) ++m_count;
    usize position = i;
    while (position && earlier(key, m_keys[position - 1]))
    {
        m_keys[position] = m_keys[position - 1];
        --position;
    }
    while (position + 1 < m_count && earlier(m_keys[position + 1], key))
    {
        m_keys[position] = m_keys[position + 1];
        ++position;
    }
    m_keys[position] = key;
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

UILogicalPoint UITrackEditor::handle(const UITrackKey& key) const noexcept
{
    const float x = Inset + (key.time / m_duration) * (m_size.width - 2 * Inset);
    if (m_kind == UITrackKind::Timeline)
        return {x, Ruler + (key.lane + 0.5F) * (m_size.height - Ruler) / m_lanes};
    if (m_kind == UITrackKind::Gradient) return {x, m_size.height - Inset};
    return {x, Inset + (1 - key.value) * (m_size.height - 2 * Inset)};
}

float UITrackEditor::timeAt(float x) const noexcept
{
    const float t = std::clamp((x - Inset) / (m_size.width - 2 * Inset), 0.0F, 1.0F) * m_duration;
    if (m_snap == 0) return t;
    const auto snapped = std::round(static_cast<double>(t) / m_snap) * m_snap;
    return static_cast<float>((std::min)(snapped, static_cast<double>(m_duration)));
}

bool UITrackEditor::onPointer(const UIRoutedPointerEvent& event) noexcept
{
    using Kind = UIRoutedPointerEventKind;
    using Button = Platform::PointerButton;
    const auto kind = event.input().kind;
    const auto p = event.localPosition();
    if (kind == Kind::PointerCancel)
    {
        if (m_drag == Drag::Move) (void)update(m_origin);
        if (m_drag == Drag::Insert) (void)erase(m_origin.key);
        if (m_drag == Drag::Seek) (void)seek(m_startTime);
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
        float distance = 9.0F;
        usize nearest = m_count;
        for (usize i = 0; i < m_count; ++i)
        {
            const auto at = handle(m_keys[i]);
            const float d = std::hypot(at.x - p.x, at.y - p.y);
            if (d <= distance) { distance = d; nearest = i; }
        }
        if (event.input().button == Button::Secondary)
        {
            if (nearest == m_count) return false;
            m_origin = m_keys[nearest];
            m_drag = Drag::Remove;
            return true;
        }
        if (event.input().button != Button::Primary) return false;
        if (m_kind == UITrackKind::Timeline && p.y < Ruler) m_drag = Drag::Seek;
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
    if (m_drag == Drag::Seek) (void)seek(timeAt(p.x));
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
    return publish(tree);
}

Core::Status UITrackEditor::publish(UITreeUpdater& tree)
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
        for (int i = 0; i <= 16; ++i)
        {
            const float x = Inset + static_cast<float>(i) * width / 16;
            canvas.line({x, 4}, {x, height - 4}, Grid);
        }
        if (m_kind == UITrackKind::Curve)
        {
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
        else
        {
            for (u8 lane = 0; lane < m_lanes; ++lane)
            {
                const float y = Ruler + lane * (height - Ruler) / m_lanes;
                canvas.line({0, y}, {m_size.width, y}, Grid);
            }
            const float x = Inset + (m_time / m_duration) * width;
            canvas.line({x, 0}, {x, height}, Selected, 2);
            canvas.rect({x - 4, 2, 8, 9}, Selected);
        }
    }
    for (const auto& key : keys())
    {
        const auto point = handle(key);
        const bool selected = key.key == m_selection;
        canvas.dot(point, selected ? 7.0F : 5.0F, selected ? Selected : Accent);
        if (m_kind == UITrackKind::Gradient) canvas.dot(point, 3.5F, key.color);
    }
    if (auto status = canvas.publish(tree, root()); !status) return status;
    m_published = revision();
    return Core::success();
}

} // namespace Tina::UI
