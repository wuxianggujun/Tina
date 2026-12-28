#include "TextureImport.hpp"
#include "DerivedAssetId.hpp"
#include "SourceImportCook.hpp"
#include <tina/asset/AssetErrors.hpp>
#include <tina/asset_format/SpritePayload.hpp>

#include <algorithm>
#include <array>
#include <limits>

namespace Tina::Asset::Detail {
namespace {
using namespace AssetFormat;
using Color = std::array<int, 3>;

int distanceSquared(const Color& a, const Color& b) noexcept
{
    const int r = a[0]-b[0], g = a[1]-b[1], bDiff = a[2]-b[2];
    return r*r + g*g + bDiff*bDiff;
}

// BC3 stores two independent 64-bit fields per block. Choose RGB endpoints
// along the widest channel and fit selectors against the quantized palette.
// Ignore fully transparent texels when fitting the endpoints.
void encodeBlock(const Texture2DLevelDesc& level, Core::u32 left, Core::u32 top, std::byte* out)
{
    std::array<Color, 16> pixels{};
    std::array<int, 16> alpha{};
    std::array<Color, 3> low{}, high{};
    int a0 = 0, a1 = 255;
    for (Core::u32 i = 0; i < 16; ++i) {
        const auto x = std::min(left + i % 4U, level.width - 1U);
        const auto y = std::min(top + i / 4U, level.height - 1U);
        const auto* src = level.bytes.data() + 4U * (x + y * level.width);
        pixels[i] = {int(src[0]), int(src[1]), int(src[2])};
        alpha[i] = int(src[3]);
        if (alpha[i] > 0) {
            for (int c = 0; c < 3; ++c) {
                if (a0 == 0 || pixels[i][c] < low[c][c]) low[c] = pixels[i];
                if (a0 == 0 || pixels[i][c] > high[c][c]) high[c] = pixels[i];
            }
        }
        a0 = std::max(a0, alpha[i]);
        a1 = std::min(a1, alpha[i]);
    }
    int axis = 0;
    for (int c = 1; c < 3; ++c) {
        if (high[c][c] - low[c][c] > high[axis][axis] - low[axis][axis]) axis = c;
    }
    const auto pack = [](Color color) {
        return ((color[0]*31+127)/255 << 11) | ((color[1]*63+127)/255 << 5) | ((color[2]*31+127)/255);
    };
    const auto unpack = [](int p) -> Color {
        const int r = p >> 11, g = (p >> 5) & 63, b = p & 31;
        return {r*8 + (r >> 2), g*4 + (g >> 4), b*8 + (b >> 2)};
    };
    const int c0 = pack(high[axis]), c1 = pack(low[axis]);
    std::array<Color, 4> palette{unpack(c0), unpack(c1)};
    for (int c = 0; c < 3; ++c) {
        palette[2][c] = (2*palette[0][c] + palette[1][c])/3;
        palette[3][c] = (palette[0][c] + 2*palette[1][c])/3;
    }
    Core::u64 alphas = static_cast<Core::u64>(a0 | (a1 << 8));
    Core::u64 colors = static_cast<Core::u64>(c0) | (static_cast<Core::u64>(c1) << 16U);
    for (Core::u32 i = 0; i < 16; ++i) {
        const int step = a0 == a1 ? 0 : ((a0-alpha[i])*7 + (a0-a1)/2)/(a0-a1);
        const int selector = step == 0 ? 0 : step == 7 ? 1 : step+1;
        alphas |= static_cast<Core::u64>(selector) << (16U + 3U*i);
        Core::u32 best = 0;
        int error = (std::numeric_limits<int>::max)();
        for (Core::u32 j = 0; j < 4; ++j) {
            const auto d = distanceSquared(pixels[i], palette[j]);
            if (d < error) { best = j; error = d; }
        }
        colors |= static_cast<Core::u64>(best) << (32U + 2U*i);
    }
    for (Core::u32 i = 0; i < 8; ++i) {
        out[i] = static_cast<std::byte>((alphas >> (8U*i)) & 255U);
        out[i+8] = static_cast<std::byte>((colors >> (8U*i)) & 255U);
    }
}

[[nodiscard]] Core::Status compressBc3Level(const Texture2DLevelDesc& level,
                                            std::vector<std::byte>& blocks,
                                            Core::CancellationToken cancellation)
{
    if (auto status = checkStopped(cancellation); !status) return status;
    blocks.resize(texture2DLevelByteSize(Texture2DPixelFormat::Bc3Rgba, level.width, level.height));
    auto* out = blocks.data();
    for (Core::u32 y = 0; y < level.height; y += 4) {
        if (auto status = checkStopped(cancellation); !status) return status;
        for (Core::u32 x = 0; x < level.width; x += 4, out += 16) encodeBlock(level, x, y, out);
    }
    return Core::success();
}
} // namespace

Core::Result<std::vector<std::byte>> encodeImportedTexture(
    Core::u16 width, Core::u16 height, std::span<const std::byte> pixels,
    TextureImportSettings settings, Core::CancellationToken cancellation)
{
    TextureLevels descs{};
    std::vector<std::byte> mipBytes;
    descs[0] = {width, height, pixels};
    Core::usize count = 1U;
    if (settings.mipmaps) {
        auto levelCount = buildRgba8MipLevels(descs[0], settings.colorSpace, MipBaseStorage::Borrow,
                                              mipBytes, descs, cancellation);
        if (!levelCount)
            return Core::failure(std::move(levelCount.error()).withContext("encodeImportedTexture", "buildMipChain"));
        count = *levelCount;
    }
    const bool compressed = settings.compression == TextureImportCompression::Bc3;
    const auto format = compressed ? Texture2DPixelFormat::Bc3Rgba : Texture2DPixelFormat::Rgba8Unorm;
    std::array<std::vector<std::byte>, Texture2DWire::MaxLevelCount> blocks;
    if (compressed) {
        for (Core::usize i = 0; i < count; ++i) {
            if (auto status = compressBc3Level(descs[i], blocks[i], cancellation); !status)
                return Core::failure(std::move(status.error()).withContext("encodeImportedTexture", "compressBc3"));
            descs[i].bytes = blocks[i];
        }
        // Every descriptor now borrows compressed blocks. Drop the RGBA8 tail
        // before the payload writer allocates the final contiguous buffer.
        std::vector<std::byte>{}.swap(mipBytes);
    }
    if (auto status = checkStopped(cancellation); !status) return Core::failure(std::move(status.error()));
    const auto mip = count == 1U ? Texture2DMipFilterMode::None :
        settings.filter == Texture2DFilterMode::Point ? Texture2DMipFilterMode::Point : Texture2DMipFilterMode::Linear;
    return writeTexture2DPayloadBytes({.pixelFormat = format, .colorSpace = settings.colorSpace,
        .sampler = {settings.wrap, settings.wrap, settings.filter, settings.filter, mip},
        .levels = std::span{descs}.first(count)});
}

Core::Status appendSheetCells(CatalogCookRequest& request, Core::AssetId texture, TextureImportSettings settings)
{
    if (!settings.sheet()) return Core::success();
    const auto seed = texture.canonicalText();
    for (Core::u32 row = 0; row < settings.rows; ++row) {
        for (Core::u32 column = 0; column < settings.columns; ++column) {
            // The cell coordinate survives adding columns, unlike a flat index.
            const auto id = deriveVersionedAssetId({seed.data(), 32U}, AssetKind::Sprite, SheetCellAssetIdTag,
                                                    (row << 16U) | column);
            auto bytes = writeSpritePayloadBytes({
                .u0 = static_cast<float>(column) / settings.columns,
                .v0 = static_cast<float>(row) / settings.rows,
                .u1 = static_cast<float>(column + 1U) / settings.columns,
                .v1 = static_cast<float>(row + 1U) / settings.rows,
                .textureId = texture});
            if (!bytes) return Core::failure(std::move(bytes.error()));
            request.assets.push_back({.assetKind = AssetKind::Sprite, .assetId = id,
                .assetTypeVersion = SpriteWire::SchemaVersion, .payload = std::move(*bytes),
                .dependencies = {{.assetId = texture, .expectedKind = AssetKind::Texture2D,
                                  .flags = DependencyFlags::Required}}});
        }
    }
    return Core::success();
}
} // namespace Tina::Asset::Detail
