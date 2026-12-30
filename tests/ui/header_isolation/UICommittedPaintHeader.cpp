#include <tina/ui/UICommittedPaint.hpp>

static_assert(Tina::UI::UICommittedPaintView{}.empty());
static_assert(Tina::UI::UICommittedPaintEntry{}.roundedBorderInset == 0.0F);
