#pragma once

#include <tina/ui/UIControlBinding.hpp>
#include <tina/ui/UIPaint.hpp>

#include <memory>
#include <optional>
#include <span>
#include <string_view>

namespace Tina::UI {

struct UICanvasView final {
    UILogicalPoint pan{};
    float zoom = 1;
    [[nodiscard]] UILogicalPoint toWorld(UILogicalPoint local) const noexcept;
    [[nodiscard]] UILogicalPoint toLocal(UILogicalPoint world) const noexcept;
    auto operator<=>(const UICanvasView&) const = default;
};

struct UIGraphNode final {
    u64 key = 0;
    UILogicalRect bounds{};
    u8 inputs = 1;
    u8 outputs = 1;
};

struct UIGraphLink final {
    u64 from = 0;
    u64 to = 0;
    u8 output = 0;
    u8 input = 0;
    auto operator<=>(const UIGraphLink&) const = default;
};

// Model storage and viewport drawing are budgeted independently. Titles are
// copied into one UTF-8 arena. The preview cable has its own eight commands.
struct UIGraphCapacity final {
    usize nodes = 32;
    usize links = 64;
    usize titleBytes = 64 * 1024;
    usize commands = 1024;
};

// Counts from the last successful sync, before clipping individual primitives.
struct UIGraphViewStatistics final {
    usize nodeCandidates = 0;
    usize linkCandidates = 0;
    usize visibleNodes = 0;
    usize visibleLinks = 0;
    usize visibleTitles = 0;
};

// A level L image covers 2^L by 2^L base chunks. Coordinates are signed
// indices at that level, with the top-left corner of (0, 0) at world zero.
struct UICanvasChunkKey final {
    i64 column = 0;
    i64 row = 0;
    u8 level = 0;
    auto operator<=>(const UICanvasChunkKey&) const = default;
};

struct UICanvasChunkSource final {
    float chunkSize = 256.0F; // Base edge in world units, [1, 1e9].
    UIImageSampling sampling = UIImageSampling::Nearest;
    const void* state = nullptr;
    // Borrowed on the owner thread. A null callback disables the layer.
    // Empty results are cached too. Supply overview images for higher levels.
    std::optional<UIImageSource> (*image)(const void*, UICanvasChunkKey) noexcept = nullptr;
};

struct UIZoomCanvasConfig final {
    UILogicalSize size{640.0F, 360.0F};
    UICanvasView view{};
    float grid = 32.0F;
    // Called only on invalidation, after the grid, before graph overlays.
    // Return the number written. Returning more than the span rejects publication.
    const void* state = nullptr;
    usize (*draw)(const void*, UICanvasView, UILogicalRect visibleWorld,
                  std::span<UICanvasCommand> destination) noexcept = nullptr;
    // Optional image layer below the grid, custom commands and graph.
    UICanvasChunkSource chunks{};
    // Fixed at build. A canvas without nodes needs no graph storage.
    UIGraphCapacity graph{};
};

// Pan the background, zoom at the pointer, drag nodes or connect output to
// input. A secondary click on an input disconnects it. One source per input.
class UIZoomCanvas final : public UIControlBinding {
  public:
    static constexpr usize MaximumNodeCapacity = 16'384;
    static constexpr usize MaximumLinkCapacity = 65'536;
    static constexpr usize MaximumTitleBytes = 16 * 1024 * 1024;
    static constexpr usize PortCapacity = 4;
    static constexpr usize MaximumGraphCommands = MaximumNodeCapacity * (2 + 2 * PortCapacity) + 8 * MaximumLinkCapacity;
    static constexpr usize CustomCommandCapacity = 256;
    static constexpr usize ChunkCapacity = 256;
    UIZoomCanvas() noexcept;
    ~UIZoomCanvas();
    [[nodiscard]] Core::Status build(UITreeUpdater& tree, UINodeId parent, const UIZoomCanvasConfig& config);
    [[nodiscard]] Core::Status sync(UITreeUpdater& tree);
    void invalidate() noexcept;
    // Invalidate a base-level cell, including its visible overview if zoomed out.
    void invalidateChunk(i64 column, i64 row) noexcept;
    [[nodiscard]] Core::Status setView(UICanvasView view);
    [[nodiscard]] Core::Status zoomAt(UILogicalPoint local, float zoom);
    [[nodiscard]] UICanvasView view() const noexcept { return m_config.view; }
    [[nodiscard]] UILogicalRect visibleWorld() const noexcept;
    [[nodiscard]] std::optional<UILogicalPoint> takePick() noexcept;
    [[nodiscard]] Core::Status addNode(UITreeUpdater& tree, UIGraphNode node, std::string_view title);
    [[nodiscard]] Core::Status removeNode(UITreeUpdater& tree, u64 key);
    [[nodiscard]] Core::Status connect(UIGraphLink link);
    [[nodiscard]] Core::Status disconnect(u64 to, u8 input);
    [[nodiscard]] std::span<const UIGraphNode> nodes() const noexcept;
    [[nodiscard]] std::span<const UIGraphLink> links() const noexcept;
    [[nodiscard]] UIGraphCapacity graphCapacity() const noexcept { return m_config.graph; }
    [[nodiscard]] UIGraphViewStatistics graphViewStatistics() const noexcept { return m_graphStats; }
    [[nodiscard]] u64 selectedNode() const noexcept { return m_selected; }
    [[nodiscard]] Core::Result<UILogicalPoint> portPosition(u64 key, bool output, u8 port) const;

  private:
    struct ChunkCache;
    struct Graph;
    [[nodiscard]] Core::Status publish(UITreeUpdater& tree, std::span<UICanvasCommand> commands);
    [[nodiscard]] Core::Status publishGraph(UITreeUpdater& tree, std::span<UICanvasCommand> commands, usize prefix);
    [[nodiscard]] UILogicalRect localBounds(usize i) const noexcept;
    [[nodiscard]] UILogicalPoint portAt(usize i, bool output, u8 port) const noexcept;
    [[nodiscard]] bool hitPort(UILogicalPoint p, bool output, u64& key, u8& port) const noexcept;
    bool onPointer(const UIRoutedPointerEvent& event) noexcept override;
    UIZoomCanvasConfig m_config{};
    std::unique_ptr<ChunkCache> m_chunks;
    std::unique_ptr<Graph> m_graph;
    UIGraphViewStatistics m_graphStats{};
    u64 m_published = 0;
    u64 m_selected = 0;
    u64 m_startSelection = 0;
    enum class Drag : u8 { Pan, Move, Connect, Disconnect };
    Drag m_drag{};
    UIGraphLink m_pending{};
    UILogicalPoint m_point{};
    UILogicalPoint m_origin{};
    UILogicalPoint m_start{};
    std::optional<UILogicalPoint> m_pick{};
};

} // namespace Tina::UI
