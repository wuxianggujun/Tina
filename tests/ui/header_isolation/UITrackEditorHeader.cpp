#include <tina/ui/UITrackEditor.hpp>

static_assert(Tina::UI::UITrackConfig{}.keyCapacity == 0);
static_assert(Tina::UI::UITrackTimeRange{1, 2}.last == 2);
static_assert(Tina::UI::UITrackEditor::MaximumTimelineKeyCapacity >= 100'000);
