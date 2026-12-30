#include <tina/ui/UITilePalette.hpp>

static_assert(Tina::UI::UITilePaletteConfig{}.sampling == Tina::UI::UIImageSampling::Nearest);
static_assert(!Tina::UI::UITilePalette::gridStyle().stretchLastRow);
static_assert(Tina::UI::UITilePalette::gridStyle(32.0F).minimumItemWidth == 32.0F);
