#include <tina/ui/UIZoomCanvas.hpp>

static_assert(Tina::UI::UIZoomCanvasConfig{}.chunks.image == nullptr);
static_assert(Tina::UI::UICanvasChunkKey{-1, 2}.level == 0);
static_assert(Tina::UI::UIZoomCanvasConfig{}.graph.nodes == 32);
static_assert(Tina::UI::UIGraphCapacity{}.links == 64);
static_assert(Tina::UI::UIGraphCapacity{}.commands == 1024);
static_assert(Tina::UI::UIGraphViewStatistics{}.visibleTitles == 0);
