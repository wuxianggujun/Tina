#pragma once

#include <tina/ui/UINumberField.hpp>

#include <algorithm>

namespace Tina::UI::Detail {

// A drag may deliver many moves before the next publication. Keep stepping
// independent of string formatting and share its quantization with NumberField.
[[nodiscard]] inline Core::Result<float> steppedNumber(float value, i32 steps,
                                                       const UINumberFieldValueSpec& spec) noexcept
{
    auto normalized = normalizeNumberFieldValue(value, spec);
    if (!normalized) return Core::failure(normalized.error());
    const double next = static_cast<double>(*normalized) + static_cast<double>(steps) * spec.step;
    const double clamped = std::clamp(next, static_cast<double>(spec.minValue), static_cast<double>(spec.maxValue));
    return normalizeNumberFieldValue(static_cast<float>(clamped), spec);
}

} // namespace Tina::UI::Detail
