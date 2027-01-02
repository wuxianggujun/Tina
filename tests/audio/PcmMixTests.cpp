#include "audio/kernels/PcmMix.hpp"

#include <gtest/gtest.h>
#include <array>

namespace Tina::Audio {
TEST(PcmMixTest, InterleavedGainPanAndTailsLeaveCanariesIntact)
{
    const auto mix = Detail::selectPcmMixer();
    std::array<float, 80> source{};
    for (usize i = 0; i < source.size(); ++i) source[i] = static_cast<float>(i) * 0.0625F - 1.0F;
    for (usize channels : {1U, 2U}) {
        for (usize frames = 0; frames <= 35; ++frames) {
            std::array<float, 80> output;
            output.fill(-0.125F);
            auto expected = output;
            const float left = channels == 1 ? 1.0F : 0.25F;
            mix(output.data() + 1, source.data() + 3, frames * channels, 0.75F, left, 1.0F);
            for (usize i = 0; i < frames * channels; ++i)
                expected[1 + i] += source[3 + i] * 0.75F * (i % channels == 0 ? left : 1.0F);
            EXPECT_EQ(output, expected);
        }
    }
}
} // namespace Tina::Audio
