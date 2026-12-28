#pragma once

#include <tina/ui/UIControlBinding.hpp>
#include <tina/ui/UINumberField.hpp>

#include <array>
#include <span>
#include <string_view>

namespace Tina::UI {

struct UIDragNumberFieldConfig final {
    std::string_view label{};
    float value = 0.0F;
    UINumberFieldValueSpec spec{-100000.0F, 100000.0F, 0.125F, 3};
    float pixelsPerStep = 4.0F;
    bool enabled = true;
};

struct UIVectorFieldConfig final {
    std::string_view label{};
    std::array<float, 4> values{};
    u8 dimensions = 3;
    UINumberFieldValueSpec spec{-100000.0F, 100000.0F, 0.125F, 3};
    float pixelsPerStep = 4.0F;
    bool enabled = true;
};

enum class UIPropertyKind : u8 { Number, Vector2, Vector3, Vector4, Toggle, Text };

struct UIProperty final {
    u64 key = 0;
    std::string_view label{};
    UIPropertyKind kind = UIPropertyKind::Number;
    std::array<float, 4> values{};
    UINumberFieldValueSpec spec{-100000.0F, 100000.0F, 0.125F, 3};
    float pixelsPerStep = 4.0F;
    bool checked = false;
    std::string_view text{};
    bool enabled = true;
};

struct UIPropertyParts final {
    u64 key = 0;
    UIPropertyKind kind{};
    UINodeId row{};
    std::array<UINodeId, 4> handles{};
    // Toggle and Text use editors[0]. Use isChecked / text on those nodes.
    std::array<UINodeId, 4> editors{};
    u8 dimensions = 0;
};

// The single numeric field and Vector2/3/4 share the same editing path as a
// grid row. Drag a label/axis to scrub, or type into the adjacent TextEdit.
class UIPropertyGrid final : public UIControlBinding {
  public:
    static constexpr usize Capacity = 64;
    [[nodiscard]] Core::Status build(UITreeUpdater& tree, UINodeId parent, std::span<const UIProperty> rows,
                                      UILayoutStyle layout = {}, float labelWidth = 108.0F);
    [[nodiscard]] Core::Status buildVectorField(UITreeUpdater& tree, UINodeId parent,
        const UIVectorFieldConfig& config, UILayoutStyle layout = {});
    [[nodiscard]] Core::Status buildDragNumberField(UITreeUpdater& tree, UINodeId parent,
        const UIDragNumberFieldConfig& config, UILayoutStyle layout = {});
    [[nodiscard]] const UIPropertyParts* find(u64 key = 1) const noexcept;
    [[nodiscard]] Core::Result<float> value(u64 key = 1, u8 axis = 0) const;
    [[nodiscard]] Core::Status setValue(UITreeUpdater& tree, u64 key, u8 axis, float value);
    [[nodiscard]] Core::Status commitText(UITreeUpdater& tree, u64 key, u8 axis);
    [[nodiscard]] Core::Status sync(UITreeUpdater& tree);

  private:
    struct Row final {
        UIPropertyParts parts{};
        UINumberFieldValueSpec spec{};
        float pixelsPerStep = 0.0F;
        std::array<float, 4> values{};
        bool enabled = true;
        u8 dirty = 0;
    };
    [[nodiscard]] Row* rowFor(u64 key) noexcept;
    bool onPointer(const UIRoutedPointerEvent& event) noexcept override;
    std::array<Row, Capacity> m_rows{};
    usize m_count = 0;
    usize m_dragRow = 0;
    u8 m_axis = 0;
    float m_startX = 0;
    float m_original = 0;
    UINodeId m_editing{};
    u64 m_textRevision = 0;
    bool m_pendingDrag = false;
};

struct UIBreadcrumbItem final {
    u64 key = 0;
    std::string_view label{};
};

struct UIBreadcrumbConfig final {
    std::span<const UIBreadcrumbItem> path{};
    void* state = nullptr;
    void (*navigate)(void* state, u64 key) noexcept = nullptr;
    UILayoutStyle layout{};
};

struct UIBreadcrumbParts final {
    UINodeId root{};
    std::array<UINodeId, 32> items{};
    usize count = 0;
};

[[nodiscard]] Core::Result<UIBreadcrumbParts> buildBreadcrumb(
    UITreeUpdater& tree, UINodeId parent, const UIBreadcrumbConfig& config);

} // namespace Tina::UI
