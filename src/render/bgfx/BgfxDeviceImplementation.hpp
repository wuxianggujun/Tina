#pragma once

#include "BgfxRenderDevice.hpp"
#include <tina/core/cpu/CpuFeatures.hpp>

namespace Tina::Render::Bgfx::Implementation {

[[nodiscard]] Core::Status checkCpu(const Core::CpuFeatures& cpu);

// Call only from the baseline factory after checking the bx CPU requirements.
[[nodiscard]] Core::Result<std::unique_ptr<IRenderDevice>> createDevice(
    const RenderDeviceCreateParams& params, Integration::NativeWindowSurfaceLease lease);

} // namespace Tina::Render::Bgfx::Implementation
