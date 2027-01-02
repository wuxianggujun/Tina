#include "SimdBenchmark.hpp"
#include "BenchmarkTiming.hpp"

#include "audio/kernels/PcmMix.hpp"
#include "core/cpu/FiniteKernels.hpp"
#include <tina/core/BuildInfo.hpp>
#include <tina/core/text/JsonWriter.hpp>
#include <tina/math/Batch.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <limits>
#include <memory>
#include <ostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace Tina::Bench {
namespace {

using Core::Simd::Backend;
using Clock = std::chrono::steady_clock;

std::string_view name(Backend backend)
{
    switch (backend) {
    case Backend::Scalar: return "scalar";
    case Backend::Sse2: return "sse2";
    case Backend::Avx2: return "avx2";
    case Backend::Neon: return "neon";
    case Backend::WasmSimd128: return "wasm_simd128";
    }
    return "unknown";
}

std::string_view hostOperatingSystem() noexcept
{
    switch (Core::CurrentOperatingSystem) {
    case Core::OperatingSystem::Windows: return "windows";
    case Core::OperatingSystem::Linux: return "linux";
    case Core::OperatingSystem::MacOS: return "macos";
    case Core::OperatingSystem::Android: return "android";
    case Core::OperatingSystem::IOS: return "ios";
    case Core::OperatingSystem::Web: return "web";
    case Core::OperatingSystem::Unknown: return "unknown";
    }
    return "unknown";
}

struct Report final {
    Core::JsonWriter& writer;
    u64 warmup;
    std::vector<u64> totals;
    u64 checksum = 14695981039346656037ULL;

    // Each totals[i] is a complete sweep of iteration i across all cases.
    // Exclude input generation, reference comparisons and JSON formatting.
    template<class Run>
    void measure(std::string_view operation, std::string_view backend, usize count, usize offset,
                 std::string_view invalid, bool fullScan, Run run)
    {
        const usize repeats = count <= 256 ? 64 : 1;
        std::vector<u64> times(totals.size());
        for (u64 i = 0; i < warmup; ++i)
            for (usize r = 0; r < repeats; ++r) (void)run();
        for (usize i = 0; i < times.size(); ++i) {
            u64 observed = 0;
            const auto start = Clock::now();
            for (usize r = 0; r < repeats; ++r) observed += run();
            const auto elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start);
            times[i] = static_cast<u64>(elapsed.count());
            totals[i] += times[i];
            checksum = (checksum ^ observed) * 1099511628211ULL;
        }
        const auto timing = summarize(std::move(times));
        const double ns = static_cast<double>(timing.p50) / static_cast<double>(repeats);
        writer.beginObjectElement();
        writer.member("operation", operation);
        writer.member("backend", backend);
        writer.member("elements", count);
        writer.member("offset_floats", offset);
        writer.member("invalid_at", invalid);
        writer.member("calls_per_sample", repeats);
        writer.member("median_ns_per_call", ns);
        writer.member("p99_ns_per_call", static_cast<double>(timing.p99) / static_cast<double>(repeats));
        if (fullScan && count != 0) {
            writer.member("ns_per_element", ns / static_cast<double>(count));
            if (operation == "allFinite" && ns > 0.0)
                writer.member("input_GB_per_s", static_cast<double>(count * sizeof(float)) / ns);
        }
        writer.endObject();
    }
};

void pcmCases(Report& report, u64 seed)
{
    using Core::Simd::Detail::selectFiniteKernel;
    auto baseline = Core::cpuFeatures();
    baseline.avx2 = false;
    const auto scalar = selectFiniteKernel({});
    const auto base = selectFiniteKernel(baseline);
    const auto native = selectFiniteKernel(Core::cpuFeatures());
    constexpr std::array<usize, 9> sizes{1, 7, 64, 256, 1024, 4096, 262144, 1048576, 4194304};
    std::vector<float> storage(sizes.back() + 9);
    void* first = storage.data();
    usize space = storage.size() * sizeof(float);
    auto* aligned = static_cast<float*>(std::align(32, (sizes.back() + 1) * sizeof(float), first, space));
    if (!aligned) throw std::runtime_error("PCM alignment failed");
    // The allocator may insert a different number of floats before the aligned
    // window in each process. Seed the window itself so checksums are stable.
    for (usize i = 0; i <= sizes.back(); ++i)
        aligned[i] = static_cast<float>((seed + i) & 255U) / 256.0F - 0.5F;
    for (const auto count : sizes) {
        for (const usize offset : {0U, 1U}) {
            float* input = aligned + offset;
            for (const std::string_view kind : {"none", "first", "middle", "last"}) {
                const bool valid = kind == "none";
                const usize index = kind == "first" ? 0 : kind == "middle" ? count / 2 : count - 1;
                const float previous = input[index];
                if (!valid) input[index] = (std::numeric_limits<float>::quiet_NaN)();
                auto check = [&](auto kernel, bool dispatch) {
                    if (kernel.check(input, count) != valid || Core::Simd::allFinite({input, count}) != valid)
                        throw std::runtime_error("PCM kernel returned the wrong result");
                    report.measure(dispatch ? "allFinite_dispatch" : "allFinite", name(kernel.backend),
                        count, offset, kind, valid, [=] {
                            return dispatch ? Core::Simd::allFinite({input, count}) : kernel.check(input, count);
                        });
                };
                check(scalar, false);
                if (base.backend != scalar.backend) check(base, false);
                if (native.backend != base.backend) check(native, false);
                if (count <= 256 && valid) check(native, true);
                input[index] = previous;
            }
        }
    }
    const auto mix = Audio::Detail::selectPcmMixer();
    std::array<float, 4096> output{};
    for (const usize count : {64U, 256U, 1024U, 4096U}) {
        output.fill(0.0F);
        report.measure("mix_stereo", name(native.backend), count, 1, "none", true, [&] {
            mix(output.data(), aligned + 1, count, 0.5F, 0.75F, 1.0F);
            return std::bit_cast<u32>(output[count - 1]);
        });
    }
}

void mathCases(Report& report, u64 seed)
{
    const auto backend = name(Core::Simd::backend());
    const auto camera = Math::preparePerspectiveCuller({}, {0, 0, -1}, {0, 1, 0}, 60, 1.5F, 1, 100);
    const auto frustum = Math::frustumFromPerspective({}, {0, 0, -1}, {0, 1, 0}, Math::radians(60), 1.5F, 1, 100);
    if (!frustum) throw std::runtime_error("Invalid reference frustum");
    for (const usize n : {7U, 64U, 257U, 4096U}) {
        std::vector<Math::Vec3> points(n), out(n), target(n);
        std::vector<Math::Sphere> bounds(n);
        std::vector<Math::SphereVisibility> visibility(n);
        std::vector<Math::Aabb3> boxes(n);
        std::vector<u8> flags(n);
        std::vector<float> matrices(n * 16), products(n * 16);
        Math::Mat4 matrix;
        matrix.columns[0] = 2.0F;
        matrix.columns[13] = -2.5F;
        for (usize i = 0; i < n; ++i) {
            const auto x = static_cast<float>((i + seed) % 97U) - 48.0F;
            points[i] = {x, 0.25F * x, -20.0F};
            target[i] = {-x, -2.0F, -5.0F};
            bounds[i] = {points[i], 0.5F};
            boxes[i] = {points[i], points[i] + Math::Vec3{1, 1, 1}};
            std::copy_n(matrix.columns.data(), 16, matrices.data() + i * 16);
            matrices[i * 16 + 12] = x;
        }
        auto measure = [&](std::string_view operation, auto fn) {
            report.measure(operation, backend, n, 0, "none", true, fn);
        };
        measure("transform_points", [&] {
            if (!Math::transformPoints(matrix, points, out)) throw std::runtime_error("Transform failed");
            return std::bit_cast<u32>(out.back().x);
        });
        measure("lerp_vectors", [&] {
            if (!Math::lerpVectors(points, target, 0.25F, out)) throw std::runtime_error("Blend failed");
            return std::bit_cast<u32>(out.back().y);
        });
        measure("matrix_palette", [&] {
            if (!Math::multiplyMatrices(matrices, matrices, products)) throw std::runtime_error("Product failed");
            return std::bit_cast<u32>(products[n * 16 - 4]);
        });
        measure("sphere_visibility", [&] {
            if (!Math::cullPerspectiveSpheres(camera, bounds, visibility)) throw std::runtime_error("Cull failed");
            return visibility.back().visible;
        });
        measure("box_visibility", [&] {
            if (!Math::cullBoxes(*frustum, boxes, flags)) throw std::runtime_error("AABB cull failed");
            return flags.back();
        });
    }
}

} // namespace

int runSimdBenchmark(std::string_view id, u64 warmup, u64 samples, u64 seed,
                     std::ostream& out, std::ostream& errors)
{
    if (!isSimdWorkload(id) || samples == 0 || samples > std::vector<u64>{}.max_size()) return 2;
    try {
        Core::JsonWriter writer(out);
        const auto& build = Core::buildInfo();
        Report report{writer, warmup, std::vector<u64>(static_cast<usize>(samples))};
        writer.beginObject();
        writer.member("schema", 1);
        writer.member("schemaName", "tina_bench");
        writer.member("conclusion", "provisional");
        writer.beginObjectMember("workload");
        writer.member("id", id);
        writer.member("version", 1);
        writer.member("seed", seed);
        writer.beginObjectMember("parameters");
        writer.member("warmup_iterations", warmup);
        writer.member("measure_iterations", samples);
        writer.endObject();
        writer.endObject();
        writer.beginObjectMember("fingerprint");
        writer.member("buildType", build.configuration);
        writer.member("compiler", build.compiler);
        writer.member("compilerVersion", build.compilerVersion);
        writer.member("hostOs", hostOperatingSystem());
        writer.member("architecture", Core::architectureName(Core::cpuFeatures().architecture));
        writer.member("backend", name(Core::Simd::backend()));
        writer.endObject();
        writer.member("buildId", build.buildId);
        writer.beginArrayMember("cases");
        if (id == "simd_pcm_v1") pcmCases(report, seed);
        else mathCases(report, seed);
        writer.endArray();
        writer.beginObjectMember("timing_ns");
        writeTimingSummary(writer, summarize(std::move(report.totals)));
        writer.endObject();
        writer.member("checksum", std::to_string(report.checksum));
        writer.member("status", "ok");
        writer.endObject();
        out << '\n';
        return writer.balanced() && !writer.failed() && out ? 0 : 1;
    } catch (const std::exception& error) {
        errors << error.what() << '\n';
        return 1;
    }
}

} // namespace Tina::Bench
