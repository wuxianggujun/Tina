#include <tina/ui/UITreeView.hpp>

static_assert(Tina::UI::UITreeViewStyle{}.rowTextOverflow == Tina::UI::UITextOverflow::Clip);
static_assert(!Tina::UI::UITreeViewItemDescriptor{}.icon.has_value());
static_assert(Tina::UI::UITreeViewStyle{}.iconExtent > 0.0F);
