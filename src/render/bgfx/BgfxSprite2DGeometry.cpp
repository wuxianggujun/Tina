#include "BgfxSprite2DGeometry.hpp"

#include <tina/core/base/ScopeExit.hpp>
#include <tina/render/RenderErrors.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <new>
#include <type_traits>
#include <utility>

namespace Tina::Render::Bgfx {
namespace {

inline constexpr u32 VerticesPerSprite = 4;
inline constexpr u32 IndicesPerSprite = 6;

static_assert(std::is_standard_layout_v<BgfxSprite2DVertex>);
static_assert(sizeof(BgfxSprite2DVertex) == sizeof(float) * 12U);

[[nodiscard]] bool finite(float value) noexcept
{
    return std::isfinite(value);
}

[[nodiscard]] bool finiteCamera(const RenderCamera2D& camera) noexcept
{
    const double right =
        static_cast<double>(camera.normalizedViewport.x) + static_cast<double>(camera.normalizedViewport.width);
    const double bottom =
        static_cast<double>(camera.normalizedViewport.y) + static_cast<double>(camera.normalizedViewport.height);
    return camera.stableCameraKey != 0 && finite(camera.centerX) && finite(camera.centerY) &&
           finite(camera.rotationRadians) && finite(camera.worldWidth) && finite(camera.worldHeight) &&
           finite(camera.actualPixelsPerMeter) && camera.worldWidth > 0.0F && camera.worldHeight > 0.0F &&
           camera.actualPixelsPerMeter > 0.0F && finite(camera.normalizedViewport.x) &&
           finite(camera.normalizedViewport.y) && finite(camera.normalizedViewport.width) &&
           finite(camera.normalizedViewport.height) && camera.normalizedViewport.x >= 0.0F &&
           camera.normalizedViewport.y >= 0.0F && camera.normalizedViewport.width > 0.0F &&
           camera.normalizedViewport.height > 0.0F && std::isfinite(right) && std::isfinite(bottom) && right <= 1.0 &&
           bottom <= 1.0;
}

[[nodiscard]] bool finiteSprite(const RenderSprite2DItem& sprite) noexcept
{
    return sprite.stableEntityKey != 0 && sprite.quad.isValid() && std::isfinite(sprite.sortDepth) &&
           Core::isValidColorTransform(sprite.colorTransform);
}

[[nodiscard]] bool sortedBeforeOrEquivalent(const RenderSprite2DItem& left, const RenderSprite2DItem& right) noexcept
{
    return !sprite2DOrderedBefore(right, left);
}

[[nodiscard]] Core::Result<BgfxSprite2DFrameRequirements> invalidFrame(const char* message)
{
    return Core::failure(RenderErrorCode::InvalidRenderSceneInput, message);
}


void writeSprite(const RenderSprite2DItem& sprite, std::span<BgfxSprite2DVertex> vertices, std::span<u32> indices,
                 u32 firstVertex) noexcept
{
    const Sprite2DQuad& quad = sprite.quad;

    // UV V is top=low / bottom=high to match the existing fixture convention (and flip tests).
    const float leftU = sprite.flipX ? sprite.u1 : sprite.u0;
    const float rightU = sprite.flipX ? sprite.u0 : sprite.u1;
    const float topV = sprite.flipY ? sprite.v1 : sprite.v0;
    const float bottomV = sprite.flipY ? sprite.v0 : sprite.v1;

    vertices[0] = BgfxSprite2DVertex{
        .positionX = quad.centerX - quad.halfAxisXX - quad.halfAxisYX,
        .positionY = quad.centerY - quad.halfAxisXY - quad.halfAxisYY,
        .textureU = leftU,
        .textureV = bottomV,
        .colorTransform = sprite.colorTransform,
    };
    vertices[1] = BgfxSprite2DVertex{
        .positionX = quad.centerX + quad.halfAxisXX - quad.halfAxisYX,
        .positionY = quad.centerY + quad.halfAxisXY - quad.halfAxisYY,
        .textureU = rightU,
        .textureV = bottomV,
        .colorTransform = sprite.colorTransform,
    };
    vertices[2] = BgfxSprite2DVertex{
        .positionX = quad.centerX + quad.halfAxisXX + quad.halfAxisYX,
        .positionY = quad.centerY + quad.halfAxisXY + quad.halfAxisYY,
        .textureU = rightU,
        .textureV = topV,
        .colorTransform = sprite.colorTransform,
    };
    vertices[3] = BgfxSprite2DVertex{
        .positionX = quad.centerX - quad.halfAxisXX + quad.halfAxisYX,
        .positionY = quad.centerY - quad.halfAxisXY + quad.halfAxisYY,
        .textureU = leftU,
        .textureV = topV,
        .colorTransform = sprite.colorTransform,
    };

    indices[0] = firstVertex;
    indices[1] = firstVertex + 1U;
    indices[2] = firstVertex + 2U;
    indices[3] = firstVertex;
    indices[4] = firstVertex + 2U;
    indices[5] = firstVertex + 3U;
}

[[nodiscard]] bool sameBatch(const RenderSprite2DItem& a, const RenderSprite2DItem& b) noexcept
{
    return a.texture == b.texture && a.normalTexture == b.normalTexture && a.shader == b.shader &&
           a.shaderUniforms == b.shaderUniforms && a.blendMode == b.blendMode;
}

[[nodiscard]] Core::Status resolveBatch(const RenderSprite2DItem& sprite, FrameResourceTableView resources,
                                        BgfxSprite2DBatch& batch) noexcept
{
    const auto resolve = [resources](FrameResourceRef ref, FrameResourceKind kind, u32& key) {
        const auto* descriptor = resources.resolve(ref, kind);
        if (!descriptor || descriptor->deviceBindingKey > (std::numeric_limits<u32>::max)()) return false;
        key = static_cast<u32>(descriptor->deviceBindingKey);
        return true;
    };
    if (!resolve(sprite.texture, FrameResourceKind::Texture2D, batch.textureKey) ||
        (sprite.normalTexture && !resolve(sprite.normalTexture, FrameResourceKind::Texture2D, batch.normalKey)))
        return Core::failure(RenderErrorCode::InvalidFrameResource,
                             "Sprite2D requires valid packet-local base and normal texture bindings");
    if ((sprite.shader && !resolve(sprite.shader, FrameResourceKind::Shader, batch.shaderKey)) ||
        (sprite.shaderUniforms && (!sprite.shader ||
            !resolve(sprite.shaderUniforms, FrameResourceKind::ShaderUniforms, batch.uniformKey))))
        return Core::failure(RenderErrorCode::InvalidFrameResource,
                             "Sprite2D requires a valid shader for its packet-local uniform bindings");
    return Core::success();
}

} // namespace

Core::Result<BgfxSprite2DFrameRequirements>
checkedSprite2DFrame(RenderSceneView scene, FrameResourceTableView resources,
                     std::vector<BgfxSprite2DBatch>* batches, bool suspended)
{
    const auto sprites = scene.sprites2D();
    if (sprites.empty()) return BgfxSprite2DFrameRequirements{};
    if (!suspended && (!scene.camera2D().has_value() || !finiteCamera(*scene.camera2D())))
        return invalidFrame("Sprite2D sprites require a valid Camera2D");
    if (sprites.size() > (std::numeric_limits<u32>::max)() / IndicesPerSprite)
        return Core::failure(Core::CoreErrorCode::CapacityExceeded, "Sprite2D exceeds geometry count limits");

    const auto count = static_cast<u32>(sprites.size());
    const usize start = batches ? batches->size() : 0;
    auto rollback = Core::makeScopeExit([&]() noexcept {
        if (batches) batches->resize(start);
    });
    u32 batchCount = 0;
    for (u32 i = 0; i < count; ++i)
    {
        const auto& sprite = sprites[i];
        if (!suspended && (!finiteSprite(sprite) || (i && !sortedBeforeOrEquivalent(sprites[i - 1U], sprite))))
            return invalidFrame("Sprite2D items must have valid geometry and be sorted by RenderScene");
        if (i && sameBatch(sprites[i - 1U], sprite))
        {
            if (batches) ++batches->back().spriteCount;
            continue;
        }
        BgfxSprite2DBatch batch{.firstSprite = i, .spriteCount = 1};
        if (auto status = resolveBatch(sprite, resources, batch); !status)
            return Core::failure(std::move(status.error()));
        if (batches)
        {
            try { batches->push_back(batch); }
            catch (const std::bad_alloc&) { return Core::failure(Core::CoreErrorCode::OutOfMemory); }
        }
        ++batchCount;
    }
    rollback.release();
    return BgfxSprite2DFrameRequirements{count, count * VerticesPerSprite, count * IndicesPerSprite, batchCount};
}

void writePreparedSprite2DGeometry(std::span<const RenderSprite2DItem> sprites,
                                   std::span<BgfxSprite2DVertex> vertices, std::span<u32> indices) noexcept
{
    for (usize spriteIndex = 0; spriteIndex < sprites.size(); ++spriteIndex)
    {
        const usize vertexOffset = spriteIndex * VerticesPerSprite;
        const usize indexOffset = spriteIndex * IndicesPerSprite;
        writeSprite(sprites[spriteIndex], vertices.subspan(vertexOffset, VerticesPerSprite),
                    indices.subspan(indexOffset, IndicesPerSprite), static_cast<u32>(vertexOffset));
    }
}

Core::Result<BgfxSprite2DFrameRequirements>
writeSprite2DGeometry(RenderSceneView scene, FrameResourceTableView resources,
                      std::span<BgfxSprite2DVertex> vertices, std::span<u32> indices)
{
    auto requirements = checkedSprite2DFrame(scene, resources);
    if (!requirements)
    {
        return Core::failure(std::move(requirements.error()));
    }
    if (vertices.size() < requirements->vertexCount || indices.size() < requirements->indexCount)
    {
        return Core::failure(Core::CoreErrorCode::CapacityExceeded,
                             "Sprite2D output buffers do not have enough capacity");
    }

    writePreparedSprite2DGeometry(scene.sprites2D(), vertices, indices);
    return *requirements;
}

} // namespace Tina::Render::Bgfx
