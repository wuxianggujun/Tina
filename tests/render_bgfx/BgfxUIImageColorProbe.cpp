#include "BgfxRenderDevice.hpp"
#include "WindowSurfaceLeaseAccess.hpp"

#include <tina/core/id/GenerationPool.hpp>
#include <tina/render/RenderFramePacket.hpp>
#include <tina/ui/UIPaint.hpp>

#include <gtest/gtest.h>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <format>
#include <memory>
#include <span>
#include <thread>
#include <type_traits>
#include <utility>

namespace Tina::Render::Bgfx {
namespace {

constexpr u16 Swatches = 260;
constexpr u32 Scale = 4;
constexpr i32 RowHeight = 16;
constexpr u32 Width = Swatches * Scale;
constexpr u32 Height = 5 * RowHeight;
using Texel = std::array<u8, 4>;

constexpr auto Pixels = [] {
    std::array<Texel, Swatches> pixels{};
    for (u32 i = 0; i < 256; ++i)
    {
        pixels[i] = {static_cast<u8>(i), static_cast<u8>(255 - i), static_cast<u8>(i ^ 0x80U), 255};
    }
    pixels[256] = {21, 20, 39, 255};
    pixels[257] = {54, 199, 188, 255};
    pixels[258] = {54, 199, 188, 128};
    pixels[259] = {21, 20, 39, 0};
    return pixels;
}();

// White destination, straight source. Hardware sRGB decoding applies only to RGB.
i32 overWhite(u8 value, u8 alpha, bool decode)
{
    double c = value / 255.0;
    if (decode)
    {
        c = c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
    }
    return static_cast<i32>(std::lround(c * alpha + (255 - alpha)));
}

void checkColorRows(const Rgba8FrameCapture& frame)
{
    ASSERT_EQ(frame.width, Width);
    ASSERT_EQ(frame.height, Height);
    ASSERT_EQ(frame.byteCount(), Width * Height * 4U);
    constexpr std::array rows{"SpriteLinear", "ImageLinear", "Solid", "ImageSrgb", "SpriteSrgb"};
    for (u32 row = 0; row < rows.size(); ++row)
    {
        const u32 y = row * RowHeight + RowHeight / 2;
        const bool decode = row >= 3;
        const auto channel = [&](u32 x, u32 c) {
            return std::to_integer<i32>(frame.rgba8Pixels[(y * Width + x) * 4 + c]);
        };
        const auto rgb = [&](u32 i) {
            const u32 x = i * Scale;
            return std::format("({},{},{})", channel(x, 0), channel(x, 1), channel(x, 2));
        };
        ::testing::Test::RecordProperty(rows[row], std::format("{} {} {} {}", rgb(256), rgb(257), rgb(258), rgb(259)));
        for (u32 x = 0; x < Width; ++x)
        {
            const auto& source = Pixels[x / Scale];
            const i32 tolerance = decode || source[3] != 255 ? 1 : 0;
            for (u32 c = 0; c < 3; ++c)
            {
                const i32 actual = channel(x, c);
                const i32 expected = overWhite(source[c], source[3], decode);
                ASSERT_LE(std::abs(actual - expected), tolerance)
                    << rows[row] << " x=" << x << " channel=" << c << " expected=" << expected
                    << " actual=" << actual;
            }
        }
    }
}

TEST(BgfxUIImageColorProbe, DirectPresentationMatchesSolidPaintWithUndecodedAtlas)
{
    // A real swap chain with no visible window or input focus. Destroy it after the device.
    std::unique_ptr<std::remove_pointer_t<HWND>, decltype(&DestroyWindow)> window(
        CreateWindowExW(0, L"STATIC", L"Tina UI color probe", WS_POPUP, 0, 0, Width, Height,
                        nullptr, nullptr, GetModuleHandleW(nullptr), nullptr), &DestroyWindow);
    ASSERT_NE(window.get(), nullptr) << GetLastError();
    struct Surface final {};
    auto pool = Core::GenerationPool<Surface, Integration::WindowSurfaceRegistryTag>::Create(1);
    ASSERT_TRUE(pool);
    const auto id = pool->tryEmplace();
    ASSERT_TRUE(id);
    auto control = std::make_shared<Integration::Detail::NativeWindowSurfaceLeaseControl>();
    control->ownerThread = std::this_thread::get_id();
    auto lease = Integration::Detail::NativeWindowSurfaceLeaseAccess::Create(
        control, *id, {.kind = Integration::Detail::NativeWindowBindingKind::Win32,
                       .nativeWindow = reinterpret_cast<Core::uintptr>(window.get())});
    ASSERT_TRUE(lease) << lease.error().message;
    const RenderSurfaceState surface{
        .surface = {id->owner().value(), id->index(), id->generation()},
        .framebufferExtent = {Width, Height},
        .sourceMetricsRevision = 1,
        .surfaceRevision = 1,
        .availability = RenderSurfaceAvailability::Active,
    };
    auto created = createBgfxRenderDevice({.initialPrimaryWindowSurface = surface,
                                           .shadowMapExtents = {128, 128, 128},
                                           .rendererApi = RendererApi::Direct3D11,
                                           .vsync = false}, std::move(*lease));
    ASSERT_TRUE(created) << created.error().message;
    auto& device = **created;

    const Texture2DUploadLevel level{Swatches, 1, std::as_bytes(std::span{Pixels})};
    RenderFramePacket packet({.resourceCapacity = 2});
    ASSERT_TRUE(packet.beginFrame(0));
    auto scene = RenderSceneBuilder::Create({.spriteCapacity = 2});
    ASSERT_TRUE(scene);
    ASSERT_TRUE(scene->beginFrame());
    auto writer = scene->writer();
    ASSERT_TRUE(writer.setClearColor({1, 1, 1, 1}));
    ASSERT_TRUE(writer.setCamera2D({.stableCameraKey = 1, .worldWidth = Width, .worldHeight = Height}));
    auto ui = UIDisplayListBuilder::Create({.commandCount = Swatches + 2, .clipCount = 0, .batchCount = 3});
    ASSERT_TRUE(ui);
    ASSERT_TRUE(ui->beginFrame());

    // Top to bottom: raw Sprite, raw Image, SolidQuad, decoded Image, decoded Sprite.
    constexpr std::array spaces{GpuTextureColorSpace::Linear, GpuTextureColorSpace::Srgb};
    std::array<GpuTextureId, 2> textures{};
    for (u32 i = 0; i < spaces.size(); ++i)
    {
        auto texture = device.createTexture2D({
            .format = GpuTextureFormat::Rgba8Unorm,
            .colorSpace = spaces[i],
            .sampler = {.wrapU = GpuTextureWrapMode::Clamp, .wrapV = GpuTextureWrapMode::Clamp,
                        .minFilter = GpuTextureFilterMode::Point, .magFilter = GpuTextureFilterMode::Point,
                        .mipFilter = GpuTextureMipFilterMode::None},
            .levels = std::span{&level, 1},
        });
        ASSERT_TRUE(texture) << texture.error().message;
        textures[i] = *texture;
        auto binding = device.createTexture2DBinding(*texture);
        ASSERT_TRUE(binding) << binding.error().message;
        auto ref = packet.intern({.kind = FrameResourceKind::Texture2D, .deviceBindingKey = *binding},
                                 FramePin{FramePinKind::Custom, *binding, nullptr, nullptr});
        ASSERT_TRUE(ref) << ref.error().message;
        ASSERT_TRUE(writer.addSprite2D({.texture = *ref, .stableEntityKey = i + 1,
                                        .quad = {.centerY = (i == 0 ? 2.0F : -2.0F) * RowHeight,
                                                 .halfAxisXX = Width * 0.5F, .halfAxisYY = RowHeight * 0.5F}}));
        ASSERT_TRUE(ui->addImageQuad({.paintOrdinal = i + 1,
                                      .bounds = {0, (i == 0 ? 1 : 3) * RowHeight, Width, RowHeight},
                                      .color = {255, 255, 255, 255}, .texture = *ref, .resourceOrdinal = i,
                                      .sampling = UITextureSampling::Nearest}));
    }
    for (u32 i = 0; i < Pixels.size(); ++i)
    {
        const auto [r, g, b, a] = Pixels[i];
        const auto fill = UI::premultiply(UI::rgba8(r, g, b, a));
        ASSERT_TRUE(ui->addSolidQuad({.paintOrdinal = i + 3,
                                     .bounds = {static_cast<i32>(i * Scale), 2 * RowHeight, Scale, RowHeight},
                                     .color = {fill.red, fill.green, fill.blue, fill.alpha}}));
    }
    auto world = scene->commit();
    ASSERT_TRUE(world) << world.error().message;
    auto list = ui->commit();
    ASSERT_TRUE(list) << list.error().message;
    ASSERT_TRUE(device.requestPrimaryFrameCaptureOnNextPresent());
    auto submitted = device.submitFrame({.frameIndex = packet.frameIndex(), .primaryWindowSurface = surface,
                                         .resources = packet.resourceTableView(),
                                         .primaryWindowUIDisplayList = *list, .primaryWorldScene = *world});
    ASSERT_TRUE(submitted) << submitted.error().message;
    ASSERT_TRUE(submitted->requiresPresent());
    ASSERT_TRUE(device.present());
    auto frame = device.collectPrimaryFrameCapture();
    ASSERT_TRUE(frame) << frame.error().message;
    ASSERT_TRUE(packet.complete());
    for (auto texture : textures)
    {
        EXPECT_TRUE(device.destroyTexture2D(texture));
    }

    checkColorRows(*frame);
}

} // namespace
} // namespace Tina::Render::Bgfx
