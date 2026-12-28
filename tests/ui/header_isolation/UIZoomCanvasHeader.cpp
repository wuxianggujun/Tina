#include <tina/ui/UIZoomCanvas.hpp>

static_assert(Tina::UI::UIZoomCanvasConfig{}.chunks.image == nullptr);
static_assert(Tina::UI::UICanvasChunkKey{-1, 2}.level == 0);
