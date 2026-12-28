#pragma once

#include "UIControlCanvas.hpp"

#include <tina/ui/UIZoomCanvas.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>
#include <new>

namespace Tina::UI {

// The graph owns model data. Only the visible titles have retained elements.
// All arrays are sized together on first use and stay put during interaction.
struct UIZoomCanvas::Graph final {
    static constexpr usize None = (std::numeric_limits<usize>::max)();
    static constexpr usize GridCommands = 128;
    static constexpr usize PreviewCommands = 8;

    struct Bounds final {
        static constexpr float Infinity = std::numeric_limits<float>::infinity();
        float left = Infinity, top = Infinity, right = -Infinity, bottom = -Infinity;

        static Bounds merged(Bounds a, Bounds b) noexcept
        {
            return {(std::min)(a.left, b.left), (std::min)(a.top, b.top),
                    (std::max)(a.right, b.right), (std::max)(a.bottom, b.bottom)};
        }

        static Bounds node(UILogicalRect r) noexcept
        {
            // Be conservative when a large origin and width cancel out in
            // local space. Leaf checks still use the actual projected geometry.
            constexpr float error = 8 * std::numeric_limits<float>::epsilon();
            const float dx = (std::abs(r.x) + r.width) * error;
            const float dy = (std::abs(r.y) + r.height) * error;
            return {r.x - dx, r.y - dy, r.x + r.width + dx, r.y + r.height + dy};
        }

        static Bounds window(UICanvasView view, UILogicalRect local, float margin = 0) noexcept
        {
            const auto a = view.toWorld({local.x - margin, local.y - margin});
            const auto b = view.toWorld({local.x + local.width + margin, local.y + local.height + margin});
            return {a.x, a.y, b.x, b.y};
        }

        bool intersects(Bounds other) const noexcept
        {
            return left <= other.right && top <= other.bottom && right >= other.left && bottom >= other.top;
        }
        bool operator==(const Bounds&) const = default;
    };

    // Leaves keep authoring order. A forward walk paints back to front, a
    // reverse walk picks the topmost match. No sort or rebuild on pan/zoom.
    struct Index final {
        usize base = 0;
        std::unique_ptr<Bounds[]> boxes;

        bool reserve(usize capacity) noexcept
        {
            base = std::bit_ceil(capacity);
            boxes.reset(new (std::nothrow) Bounds[2 * base]);
            return boxes != nullptr;
        }

        void set(usize i, Bounds bounds) noexcept
        {
            for (usize slot = base + i; boxes[slot] != bounds;)
            {
                boxes[slot] = bounds;
                if (slot == 1) break;
                slot /= 2;
                bounds = Bounds::merged(boxes[slot * 2], boxes[slot * 2 + 1]);
            }
        }

        template<bool Reverse = false>
        void visit(Bounds query, auto&& accept) const noexcept
        {
            static_assert(MaximumNodeCapacity <= MaximumLinkCapacity);
            std::array<usize, std::bit_width(MaximumLinkCapacity)> pending{};
            pending[0] = 1;
            usize count = 1;
            while (count)
            {
                const auto slot = pending[--count];
                if (!boxes[slot].intersects(query)) continue;
                if (slot >= base)
                {
                    if (!accept(slot - base)) return;
                    continue;
                }
                pending[count++] = slot * 2 + (Reverse ? 0 : 1);
                pending[count++] = slot * 2 + (Reverse ? 1 : 0);
            }
        }
    };

    struct NodeData final {
        usize offset = 0, length = 0;
        usize nextKey = None;
        usize outgoing = None;
        std::array<usize, PortCapacity> inputs{};
    };
    struct Endpoints final {
        usize from = None, to = None;
        usize previous = None, next = None;
    };
    std::unique_ptr<UIGraphNode[]> nodes;
    std::unique_ptr<UIGraphLink[]> links;
    std::unique_ptr<NodeData[]> data;
    std::unique_ptr<Endpoints[]> endpoints;
    std::unique_ptr<usize[]> buckets;
    std::unique_ptr<char[]> titles;
    std::unique_ptr<Detail::UICanvasLabel[]> labels;
    std::unique_ptr<UINodeId[]> dirtyScratch;
    std::unique_ptr<UICanvasCommand[]> commands;
    Index nodeIndex, linkIndex;
    usize nodeCount = 0, linkCount = 0, titleBytes = 0;
    usize labelCount = 0, activeLabels = 0;
    usize commandCount = 0;

    bool reserve(UIGraphCapacity capacity, bool chunks) noexcept
    {
        if (!nodeIndex.reserve(capacity.nodes) || !linkIndex.reserve(capacity.links)) return false;
        const usize maximum = capacity.nodes * (2 + 2 * PortCapacity) + capacity.links * 8;
        commandCount = (chunks ? ChunkCapacity : 0) + GridCommands + CustomCommandCapacity +
                       PreviewCommands + (std::min)(maximum, capacity.commands);
        nodes.reset(new (std::nothrow) UIGraphNode[capacity.nodes]);
        links.reset(new (std::nothrow) UIGraphLink[capacity.links]);
        data.reset(new (std::nothrow) NodeData[capacity.nodes]);
        endpoints.reset(new (std::nothrow) Endpoints[capacity.links]);
        buckets.reset(new (std::nothrow) usize[nodeIndex.base]);
        titles.reset(new (std::nothrow) char[capacity.titleBytes]);
        // A node body always takes at least two commands, even without ports.
        const usize slots = (std::min)(capacity.nodes, capacity.commands / 2);
        labels.reset(new (std::nothrow) Detail::UICanvasLabel[slots]);
        dirtyScratch.reset(new (std::nothrow) UINodeId[slots + 1]);
        commands.reset(new (std::nothrow) UICanvasCommand[commandCount]);
        if (!nodes || !links || !data || !endpoints || !buckets || !titles || !labels || !dirtyScratch || !commands)
            return false;
        std::fill_n(buckets.get(), nodeIndex.base, None);
        return true;
    }

    std::string_view title(usize i) const noexcept { return {titles.get() + data[i].offset, data[i].length}; }

    usize bucket(u64 key) const noexcept
    {
        // Fold both halves so keys with a common low word also distribute.
        key ^= key >> 32;
        key *= 0x9e3779b97f4a7c15ULL;
        return static_cast<usize>(key ^ (key >> 32)) & (nodeIndex.base - 1);
    }

    usize find(u64 key) const noexcept
    {
        for (usize i = buckets[bucket(key)]; i != None; i = data[i].nextKey)
            if (nodes[i].key == key) return i;
        return None;
    }

    void indexNode(usize i) noexcept
    {
        auto& head = buckets[bucket(nodes[i].key)];
        data[i].nextKey = head;
        head = i;
        data[i].inputs.fill(None);
        data[i].outgoing = None;
        nodeIndex.set(i, Bounds::node(nodes[i].bounds));
    }

    void updateLinkBounds(usize i) noexcept
    {
        const auto a = nodes[endpoints[i].from].bounds, b = nodes[endpoints[i].to].bounds;
        auto box = Bounds::merged(Bounds::node(a), Bounds::node(b));
        // Include the cubic's two control points. The minimum 32 px handle
        // depends on zoom and is added to the viewport at query time instead.
        const float span = std::abs(a.x + a.width - b.x) * 0.5F;
        box.left -= span;
        box.right += span;
        linkIndex.set(i, box);
    }

    void move(usize i, UILogicalPoint p) noexcept
    {
        nodes[i].bounds.x = p.x;
        nodes[i].bounds.y = p.y;
        nodeIndex.set(i, Bounds::node(nodes[i].bounds));
        for (auto link : data[i].inputs) if (link != None) updateLinkBounds(link);
        for (usize link = data[i].outgoing; link != None; link = endpoints[link].next) updateLinkBounds(link);
    }

    void attach(usize i, UIGraphLink link, usize from, usize to) noexcept
    {
        links[i] = link;
        auto& head = data[from].outgoing;
        endpoints[i] = {from, to, None, head};
        if (head != None) endpoints[head].previous = i;
        head = i;
        data[to].inputs[link.input] = i;
        updateLinkBounds(i);
    }

    void detach(usize i) noexcept
    {
        const auto e = endpoints[i];
        if (e.previous == None) data[e.from].outgoing = e.next;
        else endpoints[e.previous].next = e.next;
        if (e.next != None) endpoints[e.next].previous = e.previous;
        data[e.to].inputs[links[i].input] = None;
    }

    void erase(usize i) noexcept
    {
        const auto key = nodes[i].key;
        const auto offset = data[i].offset, bytes = data[i].length;
        std::move(titles.get() + offset + bytes, titles.get() + titleBytes, titles.get() + offset);
        titleBytes -= bytes;
        --nodeCount;
        for (usize j = i; j < nodeCount; ++j)
        {
            nodes[j] = nodes[j + 1];
            data[j] = data[j + 1];
            data[j].offset -= bytes;
        }
        nodeIndex.set(nodeCount, {});
        // Compaction preserves paint order. Refresh offsets and adjacency
        // together so neither swapped links nor recycled keys go stale.
        std::fill_n(buckets.get(), nodeIndex.base, None);
        for (usize j = 0; j < nodeCount; ++j) indexNode(j);
        usize kept = 0;
        for (usize j = 0; j < linkCount; ++j)
        {
            const auto link = links[j];
            if (link.from == key || link.to == key) continue;
            attach(kept++, link, find(link.from), find(link.to));
        }
        while (linkCount > kept) linkIndex.set(--linkCount, {});
    }
};

} // namespace Tina::UI
