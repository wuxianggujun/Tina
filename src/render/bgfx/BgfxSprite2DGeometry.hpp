#pragma once

#include <tina/core/error/Result.hpp>
#include <tina/render/RenderScene.hpp>

#include <span>
#include <vector>

namespace Tina::Render::Bgfx {

struct BgfxSprite2DVertex final {
    float positionX = 0.0F;
    float positionY = 0.0F;
    float textureU = 0.0F;
    float textureV = 0.0F;
    Core::ColorTransform colorTransform{};
};

struct BgfxSprite2DFrameRequirements final {
    u32 spriteCount = 0;
    u32 vertexCount = 0;
    u32 indexCount = 0;
    u32 batchCount = 0;
};

// Packet-local binding keys and contiguous ranges, in original paint order.
struct BgfxSprite2DBatch final {
    u32 firstSprite = 0;
    u32 spriteCount = 0;
    u32 textureKey = 0;
    u32 normalKey = 0;
    u32 shaderKey = 0;
    u32 uniformKey = 0;
};

// Optionally append the validated batches for the device's submit walk. Suspended
// frames still validate packet references, even when no camera will be used.
[[nodiscard]] Core::Result<BgfxSprite2DFrameRequirements>
checkedSprite2DFrame(RenderSceneView scene, FrameResourceTableView resources,
                     std::vector<BgfxSprite2DBatch>* batches = nullptr, bool suspended = false);

// Only for the same immutable scene and output sizes checked above.
void writePreparedSprite2DGeometry(std::span<const RenderSprite2DItem> sprites,
                                   std::span<BgfxSprite2DVertex> vertices, std::span<u32> indices) noexcept;

// Allocation-free and transactional: the scene and exact output extents are
// validated before the first write. Indices are always absolute u32 indices.
[[nodiscard]] Core::Result<BgfxSprite2DFrameRequirements>
writeSprite2DGeometry(RenderSceneView scene, FrameResourceTableView resources,
                      std::span<BgfxSprite2DVertex> vertices, std::span<u32> indices);

} // namespace Tina::Render::Bgfx
