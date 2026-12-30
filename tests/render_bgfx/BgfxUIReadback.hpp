#pragma once

#include "BgfxRenderDevice.hpp"
#include "WindowSurfaceLeaseAccess.hpp"

#include <tina/core/id/GenerationPool.hpp>
#include <tina/render/RenderFramePacket.hpp>

#include <gtest/gtest.h>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <memory>
#include <optional>
#include <thread>
#include <type_traits>
#include <utility>

namespace Tina::Render::Bgfx {

// Hidden Win32 swap chain for opt-in pixel tests. Keep the HWND alive until
// the backend has released its lease, including on a fatal test assertion.
class BgfxUIReadback final {
public:
    void initialize(u32 width, u32 height)
    {
        m_window.reset(CreateWindowExW(0, L"STATIC", L"Tina UI readback", WS_POPUP, 0, 0,
                                       static_cast<int>(width), static_cast<int>(height), nullptr,
                                       nullptr, GetModuleHandleW(nullptr), nullptr));
        ASSERT_NE(m_window.get(), nullptr) << GetLastError();
        struct Surface final {};
        auto pool = Core::GenerationPool<Surface, Integration::WindowSurfaceRegistryTag>::Create(1);
        ASSERT_TRUE(pool);
        const auto id = pool->tryEmplace();
        ASSERT_TRUE(id);
        auto control = std::make_shared<Integration::Detail::NativeWindowSurfaceLeaseControl>();
        control->ownerThread = std::this_thread::get_id();
        auto lease = Integration::Detail::NativeWindowSurfaceLeaseAccess::Create(
            control, *id, {.kind = Integration::Detail::NativeWindowBindingKind::Win32,
                           .nativeWindow = reinterpret_cast<Core::uintptr>(m_window.get())});
        ASSERT_TRUE(lease) << lease.error().message;
        m_surface = {
            .surface = {id->owner().value(), id->index(), id->generation()},
            .framebufferExtent = {width, height},
            .sourceMetricsRevision = 1,
            .surfaceRevision = 1,
            .availability = RenderSurfaceAvailability::Active,
        };
        auto created = createBgfxRenderDevice({.initialPrimaryWindowSurface = m_surface,
                                               .shadowMapExtents = {128, 128, 128},
                                               .rendererApi = RendererApi::Direct3D11,
                                               .msaaSamples = 0, .vsync = false}, std::move(*lease));
        ASSERT_TRUE(created) << created.error().message;
        m_device = std::move(*created);
    }

    [[nodiscard]] IRenderDevice& device() const { return *m_device; }

    void capture(RenderFramePacket& packet, UIDisplayListView ui, RenderSceneView world, Rgba8FrameCapture& out,
                 std::optional<UIGlyphAtlasPageView> atlas = {})
    {
        ASSERT_TRUE(m_device->requestPrimaryFrameCaptureOnNextPresent());
        auto submitted = m_device->submitFrame({.frameIndex = packet.frameIndex(), .primaryWindowSurface = m_surface,
                                                .resources = packet.resourceTableView(),
                                                .primaryWindowUIDisplayList = ui, .primaryWindowUIGlyphAtlas = atlas,
                                                .primaryWorldScene = world});
        ASSERT_TRUE(submitted) << submitted.error().message;
        ASSERT_TRUE(submitted->requiresPresent());
        ASSERT_TRUE(m_device->present());
        auto frame = m_device->collectPrimaryFrameCapture();
        ASSERT_TRUE(frame) << frame.error().message;
        ASSERT_TRUE(packet.complete());
        ASSERT_EQ(frame->width, m_surface.framebufferExtent.width);
        ASSERT_EQ(frame->height, m_surface.framebufferExtent.height);
        ASSERT_EQ(frame->byteCount(), frame->width * frame->height * 4U);
        out = std::move(*frame);
    }

private:
    std::unique_ptr<std::remove_pointer_t<HWND>, decltype(&DestroyWindow)> m_window{nullptr, &DestroyWindow};
    RenderSurfaceState m_surface{};
    std::unique_ptr<IRenderDevice> m_device;
};

} // namespace Tina::Render::Bgfx
