#include <tina/ui/UICommittedPaint.hpp>

static_assert(Tina::UI::UICommittedPaintView{}.empty());
static_assert(Tina::UI::UICommittedPaintEntry{}.gridPart == Tina::UI::UICommittedGridPart::None);
static_assert(Tina::UI::UICommittedPaintEntry{}.borderEdge == Tina::UI::UICommittedBorderEdge::None);
static_assert(Tina::UI::UICommittedPaintEntry{}.borderWidth == 0.0F);
static_assert(Tina::UI::UICommittedPaintEntry{}.roundedBorderInset == 0.0F);
