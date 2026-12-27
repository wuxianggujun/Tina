#pragma once

#include <tina/core/error/Result.hpp>
#include <tina/core/io/ContentRoot.hpp>
#include <tina/core/time/FixedStepAccumulator.hpp>
#include <tina/platform/PlatformFrame.hpp>
#include <tina/platform/Window.hpp>
#include <tina/render/RenderDevice.hpp>
#include <tina/render/RenderFramePacket.hpp>
#include <tina/render/RenderScene.hpp>
#include <tina/runtime/InputActionMap.hpp>
#include <tina/runtime/PlatformEvents.hpp>
#include <tina/ui/UIContextConfig.hpp>

#include <string>

namespace Tina {

struct PrimaryWindowUIDisplayListCapacityConfig final {
    static constexpr Core::u32 DefaultCommandCapacity = 4096;
    static constexpr Core::u32 DefaultClipCapacity = 4096;
    static constexpr Core::u32 DefaultBatchCapacity = 4096;
    static constexpr Core::u32 MaximumEntryCapacity = 1'048'576;

    Core::u32 commandCapacity = DefaultCommandCapacity;
    Core::u32 clipCapacity = DefaultClipCapacity;
    Core::u32 batchCapacity = DefaultBatchCapacity;
};

struct EngineConfig final {
    static constexpr Core::u32 MaximumFixedStepsPerFrame = 4;

    std::string applicationName;
    // Where this product's shipped, read-only content lives. Empty by default, because a
    // game with no shipped content is legitimate and must not fail to start.
    //
    // The frontend fills this in: only the composition root knows what its platform offers,
    // which is a directory beside the executable on desktop, a preloaded virtual filesystem
    // in a browser, and an extraction directory on Android. Content then reaches it through
    // the EngineConfig it already receives on every phase context, so no gameplay code
    // spells out a path or learns which platform it is on.
    Core::ContentRoot contentRoot;
    Platform::PrimaryWindowConfig primaryWindow;
    Platform::PlatformFrameCapacityConfig platformFrameCapacities{};
    UI::UIContextCapacityConfig primaryWindowUICapacities{};
    PrimaryWindowUIDisplayListCapacityConfig primaryWindowUIDisplayListCapacities{};
    Render::RenderSceneCapacity renderSceneCapacities{};
    Render::ShadowMapExtentConfig shadowMapExtents{};
    // Graphics API for the render device. Automatic uses Tina's platform preference
    // (Vulkan on Android, backend choice on desktop -- see Render::preferredRendererApi).
    // An explicit API the backend cannot create fails engine creation rather than
    // silently falling back, so a game that requires Vulkan learns it did not get it.
    Render::RendererApi rendererApi = Render::RendererApi::Automatic;
    // Initial per-frame backend draw/compute storage reservation. A backend
    // with dynamic storage can grow to its own hard limit. Independent of
    // RenderScene and UI capacities.
    Core::u32 renderDrawCallCapacity =
        Render::RenderDeviceCreateParams::DefaultDrawCallCapacity;
    // Shared per-frame geometry limits in bytes, fixed when creating the device.
    // Tune alongside RenderScene and frame resource capacities.
    Core::u32 renderTransientVertexBufferBytes =
        Render::RenderDeviceCreateParams::DefaultTransientVertexBufferBytes;
    Core::u32 renderTransientIndexBufferBytes =
        Render::RenderDeviceCreateParams::DefaultTransientIndexBufferBytes;
    // Backbuffer MSAA sample count (0 = off, 2/4/8/16). Pixel-evidence gates
    // and samples keep the 0 default; interactive tools may opt in.
    Core::u8 renderMsaaSamples = 0;
    // Initial vertical sync. This seeds the device only; a game exposing vsync
    // as a display option changes it at runtime through
    // IRenderDevice::setVsyncEnabled rather than by editing this config.
    bool renderVsync = true;
    // Android Vulkan only. Keep one in flight unless verified on the target device.
    Core::u8 androidVulkanFrameLatency = 1;
    // Fixed per-frame resource descriptor/pin budget. The packet reserves this
    // storage during host creation and never grows during extraction.
    Core::u32 renderFrameResourceCapacity =
        Render::RenderFramePacketConfig::DefaultResourceCapacity;
    InputActionMapConfig inputActions;
    PlatformEventSubscriptionConfig platformEventSubscriptions{};
    Core::FixedStepConfig fixedSimulation;
    double gameplayTimeScale = 1.0;
    // Shared worker-wait budget per stop attempt (all State scopes + TaskSystem).
    // User exit callbacks and Audio/Render shutdown are not included.
    Core::Duration shutdownDeadline{5.0};

    [[nodiscard]] static EngineConfig Defaults();
    [[nodiscard]] Core::Status validate() const;
};

} // namespace Tina
