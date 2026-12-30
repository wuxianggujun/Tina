#pragma once

#include <tina/ui/UINodeId.hpp>
#include <tina/ui/UIShortcut.hpp>

#include <bitset>

namespace Tina::Runtime::Input {

// One frame, one focused edit. Keep the first press of each letter so another
// unhandled chord cannot hide it or change its modifiers before updateUI.
struct TextEditShortcuts final {
    using Key = Platform::Key;
    static constexpr usize LetterCount = static_cast<usize>(Key::Z) - static_cast<usize>(Key::A) + 1;

    UI::UINodeId source{};
    std::bitset<LetterCount> pressed{};
    std::bitset<LetterCount> shifted{};

    [[nodiscard]] static constexpr bool accepts(UI::UIShortcut chord) noexcept
    {
        return chord.key >= Key::A && chord.key <= Key::Z && chord.modifiers.control &&
               !chord.modifiers.alt && !chord.modifiers.super;
    }

    void record(UI::UINodeId field, UI::UIShortcut chord) noexcept
    {
        if (!accepts(chord)) return;
        if (field != source) *this = {.source = field};
        const usize index = static_cast<usize>(chord.key) - static_cast<usize>(Key::A);
        if (pressed[index]) return;
        pressed[index] = true;
        shifted[index] = chord.modifiers.shift;
    }

    [[nodiscard]] bool matches(UI::UIShortcut chord) const noexcept
    {
        if (!source.hasValue() || !accepts(chord)) return false;
        const usize index = static_cast<usize>(chord.key) - static_cast<usize>(Key::A);
        return pressed[index] && shifted[index] == chord.modifiers.shift;
    }
};

} // namespace Tina::Runtime::Input
