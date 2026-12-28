#include <tina/ui/UIListView.hpp>

constexpr Tina::UI::UIListViewStyle DefaultListViewStyle{};
static_assert(DefaultListViewStyle.rowTextOverflow == Tina::UI::UITextOverflow::Clip);
static_assert(!Tina::UI::UIListViewItemDescriptor{}.icon.has_value());
static_assert(DefaultListViewStyle.iconExtent > 0.0F);
