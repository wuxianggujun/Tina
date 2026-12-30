#include <tina/ui/UIZoomCanvas.hpp>
#include <tina/core/base/ScopeExit.hpp>
#include <tina/core/text/Utf8.hpp>
#include "detail/UIControlCanvas.hpp"
#include "detail/UIPropertyNormalization.hpp"
#include "detail/UIZoomCanvasGraph.hpp"

#include <algorithm>
#include <bitset>
#include <cmath>
#include <new>
#include <utility>

namespace Tina::UI {
namespace {
constexpr float ZoomMin = 0.0625F;
constexpr float ZoomMax = 16.0F;
constexpr float CoordinateLimit = 1.0e9F;
constexpr auto OutputColor = rgb(0xf5b352);
constexpr auto InputColor = rgb(0x59d7eb);

bool valid(UILogicalPoint p) noexcept
{
    return std::abs(p.x) <= CoordinateLimit && std::abs(p.y) <= CoordinateLimit;
}

bool valid(UICanvasView view) noexcept
{
    return valid(view.pan) && view.zoom >= ZoomMin && view.zoom <= ZoomMax;
}

bool visible(UILogicalRect bounds, UILogicalSize size) noexcept
{
    return bounds.x < size.width && bounds.x + bounds.width > 0 &&
           bounds.y < size.height && bounds.y + bounds.height > 0;
}

bool cable(auto& canvas, UILogicalSize size, UILogicalPoint start, UILogicalPoint end, UIStraightSrgba8Color color)
{
    const float span = (std::max)(32.0F, std::abs(end.x - start.x) * 0.5F);
    // Cubic Bezier control points are start + (span,0) and end - (span,0).
    // Cull their convex hull, never just the two endpoints: a link can cross
    // the viewport even when neither node is visible. Allow for stroke width.
    if ((std::max)(start.y, end.y) < -1 || (std::min)(start.y, end.y) > size.height + 1 ||
        (std::max)(start.x + span, end.x) < -1 || (std::min)(start.x, end.x - span) > size.width + 1) return false;
    auto previous = start;
    for (int i = 1; i <= 8; ++i)
    {
        const float t = static_cast<float>(i) / 8;
        const float u = 1 - t;
        const UILogicalPoint point{
            std::lerp(start.x, end.x, t * t * (3 - 2 * t)) + 3 * u * t * (u - t) * span,
            std::lerp(start.y, end.y, t * t * (3 - 2 * t))};
        canvas.line(previous, point, color, 2);
        previous = point;
    }
    return true;
}
} // namespace

UILogicalPoint UICanvasView::toWorld(UILogicalPoint p) const noexcept
{
    return {(p.x - pan.x) / zoom, (p.y - pan.y) / zoom};
}

UILogicalPoint UICanvasView::toLocal(UILogicalPoint p) const noexcept
{
    return {p.x * zoom + pan.x, p.y * zoom + pan.y};
}

// Cache just the last published rectangle. Its row-major offset is also a
// constant-time lookup for the overlap with the next frame, including holes.
struct UIZoomCanvas::ChunkCache final {
    struct Page final {
        i64 left = 0, top = 0, right = 0, bottom = 0;
        u8 level = 0;
        std::array<std::optional<UIImageSource>, ChunkCapacity> images{};

        [[nodiscard]] usize index(i64 column, i64 row) const noexcept
        {
            if (column < left || column >= right || row < top || row >= bottom) return ChunkCapacity;
            return static_cast<usize>((row - top) * (right - left) + column - left);
        }
    };

    std::array<Page, 2> pages{};
    usize current = 0;
    std::bitset<ChunkCapacity> dirty{};

    bool invalidate(i64 column, i64 row) noexcept
    {
        const auto& page = pages[current];
        // Signed right shift rounds down, including for negative base cells.
        const auto index = page.index(column >> page.level, row >> page.level);
        if (index == ChunkCapacity || dirty[index]) return false;
        dirty.set(index);
        return true;
    }

    Core::Status stage(const UIZoomCanvasConfig& config, auto& canvas)
    {
        const auto& source = config.chunks;
        const auto& old = pages[current];
        auto& next = pages[1 - current];
        const double width = config.size.width, height = config.size.height;
        if (width > CoordinateLimit || height > CoordinateLimit)
            return Core::failure(UIErrorCode::InvalidControlValue, "Chunked canvas exceeds coordinate range");

        // Reserve one partially visible cell on each axis. The level therefore
        // stays fixed while panning, even across an exact chunk boundary.
        double step = static_cast<double>(source.chunkSize) * config.view.zoom;
        next.level = 0;
        while ((std::ceil(width / step) + 1) * (std::ceil(height / step) + 1) > ChunkCapacity)
        {
            step *= 2;
            ++next.level;
        }
        // Compute the half-open viewport directly in double. At large pans
        // adding the viewport width to a float world origin loses whole cells.
        const double x = config.view.pan.x, y = config.view.pan.y;
        next.left = static_cast<i64>(std::floor(-x / step));
        next.top = static_cast<i64>(std::floor(-y / step));
        next.right = static_cast<i64>(std::ceil((width - x) / step));
        next.bottom = static_cast<i64>(std::ceil((height - y) / step));
        if ((next.right - next.left) * (next.bottom - next.top) > static_cast<i64>(ChunkCapacity))
            return Core::failure(UIErrorCode::CapacityExceeded, "Canvas chunk window exceeds cache capacity");
        const auto edge = [step](i64 index, double pan) {
            return static_cast<float>(std::fma(static_cast<double>(index), step, pan));
        };
        usize count = 0;
        for (i64 row = next.top; row < next.bottom; ++row)
        {
            const float top = edge(row, y), bottom = edge(row + 1, y);
            for (i64 column = next.left; column < next.right; ++column)
            {
                const auto index = old.index(column, row);
                auto& image = next.images[count++];
                if (old.level == next.level && index != ChunkCapacity && !dirty[index])
                    image = old.images[index];
                else
                    image = source.image(source.state, {column, row, next.level});
                if (!image) continue;

                const float left = edge(column, x), right = edge(column + 1, x);
                // A zero-inset slice emits one image with shared-boundary
                // projection, avoiding cover rounding on adjacent chunks.
                canvas.add({.kind = UICanvasCommandKind::NineSlice,
                    .bounds = {left, top, right - left, bottom - top}, .color = rgb(0xffffff),
                    .imageSource = *image, .imageSampling = source.sampling});
            }
        }
        return Core::success();
    }

    void commit() noexcept
    {
        current = 1 - current;
        dirty.reset();
    }
};

UIZoomCanvas::UIZoomCanvas() noexcept = default;
UIZoomCanvas::~UIZoomCanvas() = default;

Core::Status UIZoomCanvas::build(UITreeUpdater& tree, UINodeId parent, const UIZoomCanvasConfig& config)
{
    if (mounted() || !Detail::validCanvasSize(config.size) || !valid(config.view) ||
        !std::isfinite(config.grid) || config.grid < 0 || config.grid > CoordinateLimit)
        return Core::failure(UIErrorCode::InvalidControlValue, "Invalid canvas size, view or grid");
    const auto budget = config.graph;
    if (!budget.nodes || budget.nodes > MaximumNodeCapacity || budget.links > MaximumLinkCapacity ||
        !budget.titleBytes || budget.titleBytes > MaximumTitleBytes ||
        budget.commands < 2 || budget.commands > MaximumGraphCommands)
        return Core::failure(UIErrorCode::InvalidControlValue, "Invalid canvas graph capacity");
    std::unique_ptr<ChunkCache> chunks;
    if (config.chunks.image)
    {
        if (!(config.chunks.chunkSize >= 1 && config.chunks.chunkSize <= CoordinateLimit) ||
            !Detail::isValidImageSampling(config.chunks.sampling))
            return Core::failure(UIErrorCode::InvalidControlValue, "Invalid chunk size or sampling");
        chunks.reset(new (std::nothrow) ChunkCache);
        if (!chunks) return Core::failure(UIErrorCode::CapacityExceeded, "Canvas chunk cache allocation failed");
    }
    auto root = tree.createElement(parent, Detail::controlCanvas(config.size, "Canvas"));
    if (!root) return Core::failure(root.error());
    if (auto status = bind(tree, *root, true); !status) return status;
    m_config = config;
    m_chunks = std::move(chunks);
    m_selected = 0;
    m_graph.reset();
    m_graphStats = {};
    m_pick.reset();
    if (auto status = sync(tree); !status)
    {
        rollbackMount(tree);
        m_config = {};
        m_chunks.reset();
        return status;
    }
    return Core::success();
}

void UIZoomCanvas::invalidate() noexcept
{
    if (m_chunks) m_chunks->dirty.set();
    changed();
}

void UIZoomCanvas::invalidateChunk(i64 column, i64 row) noexcept
{
    if (m_chunks && m_chunks->invalidate(column, row)) changed();
}

Core::Status UIZoomCanvas::setView(UICanvasView view)
{
    if (!valid(view)) return Core::failure(UIErrorCode::InvalidControlValue, "Invalid canvas transform");
    if (view != m_config.view)
    {
        m_config.view = view;
        changed();
    }
    return Core::success();
}

Core::Status UIZoomCanvas::zoomAt(UILogicalPoint p, float zoom)
{
    if (!valid(p) || !std::isfinite(zoom) || zoom <= 0)
        return Core::failure(UIErrorCode::InvalidControlValue, "Invalid zoom anchor or scale");
    zoom = std::clamp(zoom, ZoomMin, ZoomMax);
    if (zoom == view().zoom) return Core::success();
    const auto world = view().toWorld(p);
    return setView({{p.x - world.x * zoom, p.y - world.y * zoom}, zoom});
}

UILogicalRect UIZoomCanvas::visibleWorld() const noexcept
{
    const auto p = view().toWorld({});
    return {p.x, p.y, m_config.size.width / view().zoom, m_config.size.height / view().zoom};
}

std::optional<UILogicalPoint> UIZoomCanvas::takePick() noexcept { return std::exchange(m_pick, {}); }

std::span<const UIGraphNode> UIZoomCanvas::nodes() const noexcept
{
    if (!m_graph) return {};
    return {m_graph->nodes.get(), m_graph->nodeCount};
}

std::span<const UIGraphLink> UIZoomCanvas::links() const noexcept
{
    if (!m_graph) return {};
    return {m_graph->links.get(), m_graph->linkCount};
}

UILogicalRect UIZoomCanvas::localBounds(usize i) const noexcept
{
    const auto rect = m_graph->nodes[i].bounds;
    const auto p = view().toLocal(rect.origin());
    return {p.x, p.y, rect.width * view().zoom, rect.height * view().zoom};
}

UILogicalPoint UIZoomCanvas::portAt(usize i, bool output, u8 port) const noexcept
{
    const auto box = localBounds(i);
    const auto count = output ? m_graph->nodes[i].outputs : m_graph->nodes[i].inputs;
    return {box.x + (output ? box.width : 0), box.y + box.height * (port + 1.0F) / (count + 1.0F)};
}

Core::Result<UILogicalPoint> UIZoomCanvas::portPosition(u64 key, bool output, u8 port) const
{
    const auto i = m_graph ? m_graph->find(key) : Graph::None;
    if (i == Graph::None || port >= (output ? m_graph->nodes[i].outputs : m_graph->nodes[i].inputs))
        return Core::failure(UIErrorCode::InvalidControlValue, "Unknown graph node or port");
    return portAt(i, output, port);
}

bool UIZoomCanvas::hitPort(UILogicalPoint p, bool output, u64& key, u8& port) const noexcept
{
    if (!m_graph) return false;
    bool hit = false;
    const auto area = Graph::Bounds::window(view(), {p.x, p.y, 0, 0}, 8);
    m_graph->nodeIndex.visit<true>(area, [&](usize i) {
        if (!visible(localBounds(i), m_config.size)) return true;
        const auto& node = m_graph->nodes[i];
        const auto count = output ? node.outputs : node.inputs;
        for (u8 j = 0; j < count; ++j)
        {
            const auto at = portAt(i, output, j);
            const float dx = p.x - at.x, dy = p.y - at.y;
            if (dx * dx + dy * dy > 64) continue;
            key = node.key;
            port = j;
            hit = true;
            return false;
        }
        return true;
    });
    return hit;
}

Core::Status UIZoomCanvas::addNode(UITreeUpdater& tree, UIGraphNode node, std::string_view title)
{
    const auto rect = node.bounds;
    if (!tree.isAlive(root())) return Core::failure(UIErrorCode::InvalidNode, "Canvas has expired");
    if (!node.key || (m_graph && m_graph->find(node.key) != Graph::None) || title.empty() || !valid(rect.origin()) ||
        !(rect.width > 0 && rect.width <= CoordinateLimit && rect.height > 0 && rect.height <= CoordinateLimit) ||
        node.inputs > PortCapacity || node.outputs > PortCapacity)
        return Core::failure(UIErrorCode::InvalidControlValue, "Invalid graph node or duplicate key");
    const auto budget = graphCapacity();
    if (nodes().size() == budget.nodes || title.size() > budget.titleBytes - (m_graph ? m_graph->titleBytes : 0))
        return Core::failure(UIErrorCode::CapacityExceeded, "Graph node or title capacity exceeded");
    if (!Core::isStrictUtf8WithoutNul(title) || title.find('\r') != std::string_view::npos)
        return Core::failure(UIErrorCode::InvalidText, "Invalid graph title");
    if (!m_graph)
    {
        std::unique_ptr<Graph> graph(new (std::nothrow) Graph);
        if (!graph || !graph->reserve(budget, m_chunks != nullptr))
            return Core::failure(UIErrorCode::CapacityExceeded, "Canvas graph storage allocation failed");
        m_graph = std::move(graph);
    }
    auto& graph = *m_graph;
    const auto i = graph.nodeCount++;
    graph.nodes[i] = node;
    graph.data[i].offset = graph.titleBytes;
    graph.data[i].length = title.size();
    std::copy(title.begin(), title.end(), graph.titles.get() + graph.titleBytes);
    graph.titleBytes += title.size();
    graph.indexNode(i);
    changed();
    return Core::success();
}

Core::Status UIZoomCanvas::removeNode(UITreeUpdater& tree, u64 key)
{
    if (!tree.isAlive(root())) return Core::failure(UIErrorCode::InvalidNode, "Canvas has expired");
    const auto i = m_graph ? m_graph->find(key) : Graph::None;
    if (i == Graph::None || dragging()) return Core::failure(UIErrorCode::InvalidControlValue, "Unknown or busy graph node");
    m_graph->erase(i);
    if (m_selected == key) m_selected = 0;
    changed();
    return Core::success();
}

Core::Status UIZoomCanvas::connect(UIGraphLink link)
{
    if (!m_graph) return Core::failure(UIErrorCode::InvalidControlValue, "Empty graph");
    auto& graph = *m_graph;
    const auto from = graph.find(link.from);
    const auto to = graph.find(link.to);
    if (from == to || from == Graph::None || to == Graph::None || link.output >= graph.nodes[from].outputs ||
        link.input >= graph.nodes[to].inputs)
        return Core::failure(UIErrorCode::InvalidControlValue, "Invalid link endpoints");
    auto i = graph.data[to].inputs[link.input];
    if (i != Graph::None)
    {
        if (graph.links[i] == link) return Core::success();
        graph.detach(i);
    }
    else
    {
        if (graph.linkCount == graphCapacity().links)
            return Core::failure(UIErrorCode::CapacityExceeded, "Graph link capacity exceeded");
        i = graph.linkCount++;
    }
    graph.attach(i, link, from, to);
    changed();
    return Core::success();
}

Core::Status UIZoomCanvas::disconnect(u64 to, u8 input)
{
    const auto node = m_graph ? m_graph->find(to) : Graph::None;
    if (node == Graph::None || input >= m_graph->nodes[node].inputs)
        return Core::failure(UIErrorCode::InvalidControlValue, "Unknown graph input");
    auto& graph = *m_graph;
    const auto i = graph.data[node].inputs[input];
    if (i == Graph::None) return Core::failure(UIErrorCode::InvalidControlValue, "No link at input");
    graph.detach(i);
    const auto last = --graph.linkCount;
    if (i != last)
    {
        const auto endpoints = graph.endpoints[last];
        graph.detach(last);
        graph.attach(i, graph.links[last], endpoints.from, endpoints.to);
    }
    graph.linkIndex.set(last, {});
    changed();
    return Core::success();
}

bool UIZoomCanvas::onPointer(const UIRoutedPointerEvent& event) noexcept
{
    using Kind = UIRoutedPointerEventKind;
    using Button = Platform::PointerButton;
    const auto& input = event.input();
    const auto p = event.localPosition();
    if (input.kind == Kind::Wheel)
    {
        if (input.delta.y == 0) return false;
        return static_cast<bool>(zoomAt(p, view().zoom * std::exp2(std::clamp(input.delta.y, -8.0F, 8.0F) * 0.25F)));
    }
    if (input.kind == Kind::ButtonDown)
    {
        m_startSelection = m_selected;
        m_start = m_point = p;
        m_pending = {};
        if (input.button == Button::Secondary)
        {
            m_drag = Drag::Disconnect;
            return hitPort(p, false, m_pending.to, m_pending.input);
        }
        if (input.button != Button::Primary && input.button != Button::Middle) return false;
        if (input.button == Button::Primary)
        {
            if (hitPort(p, true, m_pending.from, m_pending.output))
            {
                m_drag = Drag::Connect;
                changed();
                return true;
            }
            if (m_graph)
            {
                const auto area = Graph::Bounds::window(view(), {p.x, p.y, 0, 0});
                bool hit = false;
                m_graph->nodeIndex.visit<true>(area, [&](usize i) {
                    const auto box = localBounds(i);
                    if (p.x < box.x || p.y < box.y || p.x >= box.x + box.width || p.y >= box.y + box.height)
                        return true;
                    m_selected = m_graph->nodes[i].key;
                    m_origin = m_graph->nodes[i].bounds.origin();
                    m_drag = Drag::Move;
                    changed();
                    hit = true;
                    return false;
                });
                if (hit) return true;
            }
        }
        m_origin = view().pan;
        m_drag = Drag::Pan;
        return true;
    }
    const bool cancel = input.kind == Kind::PointerCancel;
    const bool up = input.kind == Kind::ButtonUp;
    const float x = cancel ? 0.0F : p.x - m_start.x;
    const float y = cancel ? 0.0F : p.y - m_start.y;
    if (m_drag == Drag::Pan)
    {
        if (up && input.button == Button::Primary && std::hypot(x, y) < 3.0F)
        {
            (void)setView({m_origin, view().zoom});
            m_selected = 0;
            m_pick = view().toWorld(p);
            changed();
        }
        else (void)setView({{m_origin.x + x, m_origin.y + y}, view().zoom});
    }
    else if (m_drag == Drag::Move)
    {
        const auto i = m_graph->find(m_selected);
        const UILogicalPoint next{m_origin.x + x / view().zoom, m_origin.y + y / view().zoom};
        if (i != Graph::None && valid(next))
        {
            m_graph->move(i, next);
            changed();
        }
        if (cancel) m_selected = m_startSelection;
    }
    else if (m_drag == Drag::Connect)
    {
        m_point = p;
        if (up && hitPort(p, false, m_pending.to, m_pending.input)) (void)connect(m_pending);
        changed();
    }
    else if (up)
    {
        u64 key = 0;
        u8 port = 0;
        if (hitPort(p, false, key, port) && key == m_pending.to && port == m_pending.input)
            (void)disconnect(key, port);
    }
    return true;
}

Core::Status UIZoomCanvas::sync(UITreeUpdater& tree)
{
    if (!tree.isAlive(root())) return Core::failure(UIErrorCode::InvalidNode, "Canvas has expired");
    if (auto rect = tree.committedLayoutRect(root()); rect && Detail::validCanvasSize(rect->size()) &&
        rect->size() != m_config.size)
    {
        m_config.size = rect->size();
        changed();
    }
    if (m_published == revision()) return Core::success();
    if (m_graph) return publish(tree, {m_graph->commands.get(), m_graph->commandCount});
    std::array<UICanvasCommand, ChunkCapacity + CustomCommandCapacity + Graph::GridCommands> scratch;
    return publish(tree, scratch);
}

Core::Status UIZoomCanvas::publish(UITreeUpdater& tree, std::span<UICanvasCommand> commands)
{
    Detail::ControlCanvasView canvas{commands};
    const auto size = m_config.size;
    if (m_chunks)
    {
        if (auto status = m_chunks->stage(m_config, canvas); !status) return status;
    }
    if (m_config.grid > 0)
    {
        double spacing = static_cast<double>(m_config.grid) * view().zoom;
        const double minimum = (std::max)(12.0, static_cast<double>((std::max)(size.width, size.height)) / 63);
        while (spacing < minimum) spacing *= 2;
        const float step = static_cast<float>(spacing);
        const auto start = [step](float origin) { return std::fmod(std::fmod(origin, step) + step, step); };
        for (float x = start(view().pan.x); x < size.width; x += step)
            canvas.line({x, 0}, {x, size.height}, rgb(0x2b3546));
        for (float y = start(view().pan.y); y < size.height; y += step)
            canvas.line({0, y}, {size.width, y}, rgb(0x2b3546));
    }
    if (m_config.draw)
    {
        if (canvas.count + CustomCommandCapacity > commands.size())
            return Core::failure(UIErrorCode::CapacityExceeded, "Canvas grid overflow");
        auto buffer = commands.subspan(canvas.count, CustomCommandCapacity);
        // The graph reuses its scratch storage, including the previous frame's primitives.
        if (m_graph) std::ranges::fill(buffer, UICanvasCommand{});
        const auto written = m_config.draw(m_config.state, view(), visibleWorld(), buffer);
        if (written > buffer.size()) return Core::failure(UIErrorCode::CapacityExceeded, "Custom canvas command overflow");
        canvas.count += written;
    }
    auto status = m_graph ? publishGraph(tree, commands, canvas.count) : canvas.publish(tree, root());
    if (!status) return status;
    if (m_chunks) m_chunks->commit();
    m_published = revision();
    return Core::success();
}

Core::Status UIZoomCanvas::publishGraph(UITreeUpdater& tree, std::span<UICanvasCommand> commands, usize prefix)
{
    auto& graph = *m_graph;
    Detail::ControlCanvasView canvas{commands, prefix};
    UIGraphViewStatistics stats;
    const auto size = m_config.size;
    const UILogicalRect viewport{0, 0, size.width, size.height};
    usize limit = prefix + graphCapacity().commands;
    // The minimum handle length is in screen pixels, independent of zoom.
    graph.linkIndex.visit(Graph::Bounds::window(view(), viewport, 33), [&](usize i) {
        ++stats.linkCandidates;
        const auto& e = graph.endpoints[i];
        const auto& link = graph.links[i];
        if (cable(canvas, size, portAt(e.from, true, link.output), portAt(e.to, false, link.input), InputColor))
            ++stats.visibleLinks;
        return canvas.count <= limit;
    });
    if (canvas.count > limit) return Core::failure(UIErrorCode::CapacityExceeded, "Graph link command overflow");
    if (dragging() && m_drag == Drag::Connect)
    {
        const auto before = canvas.count;
        cable(canvas, size, portAt(graph.find(m_pending.from), true, m_pending.output), m_point, OutputColor);
        limit += canvas.count - before;
    }
    graph.nodeIndex.visit(Graph::Bounds::window(view(), viewport), [&](usize i) {
        ++stats.nodeCandidates;
        const auto box = localBounds(i);
        if (!visible(box, size)) return true;
        const auto& node = graph.nodes[i];
        canvas.rect(box, rgb(node.key == m_selected ? 0x365d91 : 0x2b384c));
        canvas.rect({box.x, box.y, box.width, (std::min)(box.height, 3.0F)}, InputColor);
        for (u8 j = 0; j < node.inputs; ++j) canvas.dot(portAt(i, false, j), 4, InputColor);
        for (u8 j = 0; j < node.outputs; ++j) canvas.dot(portAt(i, true, j), 4, OutputColor);
        if (canvas.count > limit) return false;
        ++stats.visibleNodes;
        if (box.width >= 36 && box.height >= 20)
        {
            auto& label = graph.labels[stats.visibleTitles++];
            label.title = graph.title(i);
            label.offset = {UILayoutLength::Px(box.x + 8), UILayoutLength::Px(box.y)};
            label.size = {UILayoutLength::Px(box.width - 16), UILayoutLength::Px(box.height)};
        }
        return true;
    });
    if (canvas.count > limit || canvas.count > commands.size())
        return Core::failure(UIErrorCode::CapacityExceeded, "Graph node command overflow");

    // Hidden slots retain only their element. Old text and geometry live in
    // the tree, independent of compaction of the graph model.
    const auto touched = (std::max)(stats.visibleTitles, graph.activeLabels);
    for (usize i = stats.visibleTitles; i < touched; ++i)
        graph.labels[i] = {.id = graph.labels[i].id};
    usize created = graph.labelCount;
    auto rollback = Core::makeScopeExit([&]() noexcept {
        while (created > graph.labelCount)
        {
            auto& label = graph.labels[--created];
            (void)tree.destroy(label.id);
            label.id = {};
        }
    });
    while (created < stats.visibleTitles)
    {
        auto descriptor = makeLabelElement();
        descriptor.layout.placement = UILayoutPlacement::Overlay;
        descriptor.layout.visibility = UIVisibility::Collapsed;
        descriptor.pointerHitPolicy = UIPointerHitPolicy::Ignore;
        descriptor.textWrapMode = UITextWrapMode::NoWrap;
        descriptor.contentAlignment = {UIAxisAlignment::Center, UIAxisAlignment::Center};
        auto id = tree.createElement(root(), descriptor);
        if (!id) return Core::failure(id.error());
        graph.labels[created++].id = *id;
    }
    if (auto status = tree.setLabeledCanvas(root(), commands.first(canvas.count),
            {graph.labels.get(), touched}, {graph.dirtyScratch.get(), touched + 1}); !status) return status;
    rollback.release();
    graph.labelCount = created;
    graph.activeLabels = stats.visibleTitles;
    m_graphStats = stats;
    return Core::success();
}

} // namespace Tina::UI
