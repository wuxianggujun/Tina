#include <tina/core/BuildInfo.hpp>
#include <tina/core/cpu/CpuFeatures.hpp>
#include <tina/core/cpu/Simd.hpp>
#include <tina/math/Batch.hpp>

#include <array>
#include <iostream>
#include <string_view>

int main()
{
    const auto& build = Tina::Core::buildInfo();
    if (build.version != TINA_EXPECTED_SDK_VERSION ||
        build.buildId != TINA_EXPECTED_SDK_BUILD_ID || build.buildId.size() != 64)
    {
        std::cerr << "SDK archive and package metadata do not match\n";
        return 1;
    }
    const auto& cpu = Tina::Core::cpuFeatures();
    const auto arch = Tina::Core::architectureName(cpu.architecture);
    constexpr std::string_view slices = "," TINA_EXPECTED_ARCHITECTURES ",";
    bool found = false;
    for (auto pending = slices.substr(1); !pending.empty(); )
    {
        const auto separator = pending.find(',');
        if (separator == std::string_view::npos) break;
        found |= pending.substr(0, separator) == arch;
        pending.remove_prefix(separator + 1);
    }
    if (cpu.architecture != Tina::Core::CurrentArchitecture || !found)
    {
        std::cerr << "SDK target and consumer architectures do not match\n";
        return 2;
    }
    if (!Tina::Core::Simd::allFinite(std::array<float, 9>{})) return 3;
    std::array<Tina::Math::Vec3, 9> points{};
    const auto move = Tina::Math::translationMat4({1.0F, -2.0F, 3.0F});
    if (!Tina::Math::transformPoints(move * move, points, points) ||
        points.back() != Tina::Math::Vec3{2.0F, -4.0F, 6.0F}) return 4;
    std::cout << "{\"version\":\"" << build.version
              << "\",\"architecture\":\"" << arch
              << "\",\"buildId\":\"" << build.buildId
              << "\",\"configuration\":\"" << build.configuration
              << "\",\"features\":\"" << build.features << "\"}\n";
    return 0;
}
