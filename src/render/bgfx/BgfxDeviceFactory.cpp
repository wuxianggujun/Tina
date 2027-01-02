#include "BgfxDeviceImplementation.hpp"

#include <tina/core/cpu/CpuFeatures.hpp>

#include <utility>

namespace Tina::Render::Bgfx {

Core::Status Implementation::checkCpu(const Core::CpuFeatures& cpu)
{
    if (cpu.architecture == Core::Architecture::X64 && (!cpu.sse41 || !cpu.sse42))
    {
        return Core::failure(Core::CoreErrorCode::Unsupported,
                             "The x86_64 bgfx renderer requires SSE4.1 and SSE4.2");
    }
    return Core::success();
}

Core::Result<std::unique_ptr<IRenderDevice>> createBgfxRenderDevice(
    const RenderDeviceCreateParams& params, Integration::NativeWindowSurfaceLease lease)
{
    if (auto status = Implementation::checkCpu(Core::cpuFeatures()); !status)
        return Core::failure(std::move(status.error()));
    return Implementation::createDevice(params, std::move(lease));
}

} // namespace Tina::Render::Bgfx
