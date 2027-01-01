#include "TextureImport.hpp"
#include "DerivedAssetId.hpp"
#include "SourceImportCook.hpp"
#include "asset_format/Texture2DPayloadWriter.hpp"
#include <tina/asset/AssetErrors.hpp>
#include <tina/asset_format/SpritePayload.hpp>

#include <algorithm>
#include <array>
#include <cstring>

namespace Tina::Asset::Detail {
namespace {
using namespace AssetFormat;

struct Rgba8 {
    Core::u8 rgb[3];
    Core::u8 alpha;
};
static_assert(sizeof(Rgba8) == 4);
using BlockPixels = Rgba8[16];

Core::u64 encodeAlpha(const BlockPixels& pixels, int a0, int a1) noexcept
{
    Core::u64 alphas = static_cast<Core::u64>(a0 | (a1 << 8));
    if (a0 == a1) return alphas;

    const int range = a0 - a1;
    for (Core::u32 i = 0; i < 16; ++i) {
        const int step = ((a0 - pixels[i].alpha) * 7 + range / 2) / range;
        const int selector = step == 0 ? 0 : step == 7 ? 1 : step + 1;
        alphas |= static_cast<Core::u64>(selector) << (16U + 3U*i);
    }
    return alphas;
}

struct Color { int r, g, b; };

int distanceSquared(const Rgba8& a, const Color& b) noexcept
{
    const int r = a.rgb[0] - b.r, g = a.rgb[1] - b.g, bDiff = a.rgb[2] - b.b;
    return r*r + g*g + bDiff*bDiff;
}

Core::u64 encodeColor(const BlockPixels& pixels, Rgba8 high, Rgba8 low, bool bc1) noexcept
{
    const auto pack = [](Rgba8 pixel) {
        const auto& color = pixel.rgb;
        return ((color[0]*31+127)/255 << 11) | ((color[1]*63+127)/255 << 5) | ((color[2]*31+127)/255);
    };
    const auto unpack = [](int p) -> Color {
        const int r = p >> 11, g = (p >> 5) & 63, b = p & 31;
        return {r*8 + (r >> 2), g*4 + (g >> 4), b*8 + (b >> 2)};
    };
    const auto blend = [](Color a, Color b) -> Color {
        return {(2*a.r + b.r)/3, (2*a.g + b.g)/3, (2*a.b + b.b)/3};
    };
    int c0 = pack(high), c1 = pack(low);
    // BC1 uses the four-color palette only when endpoint 0 is greater.
    // BC3 always uses it, so preserve its existing endpoint order and bytes.
    if (bc1 && c0 < c1) std::swap(c0, c1);
    Core::u64 colors = static_cast<Core::u64>(c0) | (static_cast<Core::u64>(c1) << 16U);
    // Multiple source colors can round to the same RGB565 endpoint. All four
    // palette entries then tie and selector zero wins, even for hidden texels.
    if (c0 == c1) return colors;

    const auto a = unpack(c0), b = unpack(c1);
    const Color palette[]{a, b, blend(a, b), blend(b, a)};
    for (Core::u32 i = 0; i < 16; ++i) {
        Core::u32 best = 0;
        int error = distanceSquared(pixels[i], palette[0]);
        for (Core::u32 j = 1; j < 4; ++j) {
            const auto d = distanceSquared(pixels[i], palette[j]);
            if (d < error) { best = j; error = d; }
        }
        colors |= static_cast<Core::u64>(best) << (32U + 2U*i);
    }
    return colors;
}

// Choose RGB endpoints along the widest channel and fit selectors against the
// quantized palette. BC3 ignores fully transparent texels when fitting endpoints.
void encodeBlock(const Texture2DLevelDesc& level, Core::u32 left, Core::u32 top,
                 bool bc1, std::byte* out) noexcept
{
    // Read full rows in one copy. Only the last block in a short row needs
    // horizontal padding. Repeat the edge texel just as for the bottom row.
    BlockPixels pixels;
    for (Core::u32 row = 0; row < 4; ++row) {
        const auto y = std::min(top + row, level.height - 1U);
        const auto* src = level.bytes.data() + 4U * (left + y * level.width);
        auto* dst = pixels + 4U * row;
        if (left + 4U <= level.width) {
            std::memcpy(dst, src, 4U * sizeof(Rgba8));
        } else {
            const auto width = level.width - left;
            std::memcpy(dst, src, width * sizeof(Rgba8));
            for (auto x = width; x < 4; ++x) dst[x] = dst[width - 1U];
        }
    }

    Rgba8 low[3]{}, high[3]{};
    int a0 = 0, a1 = 255;
    for (const auto& pixel : pixels) {
        if (pixel.alpha < a1) a1 = pixel.alpha;
        if (pixel.alpha == 0) continue;
        if (a0 == 0) {
            for (int c = 0; c < 3; ++c) low[c] = high[c] = pixel;
        } else {
            for (int c = 0; c < 3; ++c) {
                if (pixel.rgb[c] < low[c].rgb[c]) low[c] = pixel;
                if (pixel.rgb[c] > high[c].rgb[c]) high[c] = pixel;
            }
        }
        if (pixel.alpha > a0) a0 = pixel.alpha;
    }
    if (a0 == 0) {
        std::memset(out, 0, 16);
        return;
    }

    const auto extent = [&](int c) { return high[c].rgb[c] - low[c].rgb[c]; };
    int axis = 0;
    for (int c = 1; c < 3; ++c) {
        if (extent(c) > extent(axis)) axis = c;
    }
    const auto colors = encodeColor(pixels, high[axis], low[axis], bc1);
    if (!bc1) {
        const auto alphas = encodeAlpha(pixels, a0, a1);
        for (Core::u32 i = 0; i < 8; ++i)
            out[i] = static_cast<std::byte>((alphas >> (8U*i)) & 255U);
        out += 8;
    }
    for (Core::u32 i = 0; i < 8; ++i) {
        out[i] = static_cast<std::byte>((colors >> (8U*i)) & 255U);
    }
}

[[nodiscard]] Core::Result<std::vector<std::byte>> writeBcTexturePayload(
    Texture2DLevelDesc base, Texture2DColorSpace colorSpace,
    Texture2DSamplerDesc sampler, Texture2DPixelFormat format, TextureCheckpoint& checkpoint)
{
    const bool bc1 = format == Texture2DPixelFormat::Bc1Rgba;
    const std::string_view phase = bc1 ? "compressBc1" : "compressBc3";
    const auto compressionFailure = [phase](Core::Error error) {
        return Core::failure(std::move(error).withContext("encodeImportedTexture", phase));
    };
    TextureLevels layout{};
    layout[0] = {base.width, base.height, {}};
    Core::usize count = 1U;
    if (sampler.mipFilter != Texture2DMipFilterMode::None) {
        auto levelCount = describeRgba8MipLevels(base, colorSpace, layout);
        if (!levelCount)
            return Core::failure(std::move(levelCount.error()).withContext("encodeImportedTexture", "buildMipChain"));
        if (auto status = checkpoint("textureAllocate"); !status)
            return Core::failure(std::move(status.error()).withContext("encodeImportedTexture", "buildMipChain"));
        count = *levelCount;
        layout[0].bytes = {};
    } else {
        if (auto status = checkpoint("textureBase"); !status) return compressionFailure(std::move(status.error()));
        const auto size = texture2DLevelByteSize(Texture2DPixelFormat::Rgba8Unorm, base.width, base.height);
        if (size == 0 || base.bytes.size() != size)
            return compressionFailure(Core::Error{AssetErrorCode::InvalidCatalogConfig, "invalid block-compressed source level"});
    }
    if (bc1) {
        for (Core::u32 y = 0; y < base.height; ++y) {
            if (auto status = checkpoint(phase); !status) return compressionFailure(std::move(status.error()));
            const auto row = base.bytes.subspan(static_cast<Core::usize>(y) * base.width * 4U,
                                                static_cast<Core::usize>(base.width) * 4U);
            for (Core::usize alpha = 3; alpha < row.size(); alpha += 4) {
                if (row[alpha] != std::byte{255})
                    return compressionFailure(Core::Error{AssetErrorCode::InvalidCatalogConfig,
                        "BC1 texture import requires fully opaque pixels; use BC3 or RGBA8 for alpha"});
            }
        }
    }
    if (count == 1U) sampler.mipFilter = Texture2DMipFilterMode::None;
    if (auto status = checkpoint("textureReserve"); !status) return compressionFailure(std::move(status.error()));
    auto payload = AssetFormat::Detail::beginTexture2DPayload({
        .pixelFormat = format, .colorSpace = colorSpace, .sampler = sampler,
        .levels = std::span{layout}.first(count),
    }, AssetFormat::Detail::TextureLevelSource::GenerateAllLevels);
    if (!payload) return compressionFailure(std::move(payload.error()));

    // Keep temporary compressed data bounded. encodeBlock fills every byte of
    // a block, and the reserved payload is unpublished until every block is done.
    const Core::u32 blockBytes = bc1 ? 8U : 16U;
    constexpr Core::u32 BlocksPerBatch = 1024U;
    std::array<std::byte, 16U * BlocksPerBatch> blocks;
    // Each pass reads the previous uncompressed level and writes into a different
    // buffer. The buffers alternate roles so smaller levels reuse their capacity.
    std::vector<std::byte> mipBuffers[2];
    auto level = base;
    for (Core::usize index = 0; index < count; ++index) {
        if (index != 0) {
            const auto& next = layout[index];
            auto& output = mipBuffers[(index - 1U) % 2U];
            if (auto status = buildNextRgba8MipLevel(level, next.width, next.height, colorSpace, output,
                                                     &checkpoint); !status)
                return Core::failure(std::move(status.error()).withContext("encodeImportedTexture", "buildMipChain"));
            level = {next.width, next.height, output};
        }
        for (Core::u32 y = 0; y < level.height; y += 4) {
            for (Core::u32 x = 0; x < level.width;) {
                if (auto status = checkpoint(phase); !status)
                    return compressionFailure(std::move(status.error()));
                const auto endX = (std::min)(static_cast<Core::u32>(level.width), x + 4U * BlocksPerBatch);
                auto* out = blocks.data();
                for (; x < endX; x += 4, out += blockBytes) encodeBlock(level, x, y, bc1, out);
                payload->insert(payload->end(), blocks.data(), out);
            }
        }
    }
    if (auto status = checkpoint("textureComplete"); !status) return compressionFailure(std::move(status.error()));
    return payload;
}
} // namespace

Core::Result<std::vector<std::byte>> encodeImportedTexture(
    Core::u16 width, Core::u16 height, std::span<const std::byte> pixels,
    TextureImportSettings settings, Core::CancellationToken cancellation)
{
    const auto mip = !settings.mipmaps ? Texture2DMipFilterMode::None :
        settings.filter == Texture2DFilterMode::Point ? Texture2DMipFilterMode::Point : Texture2DMipFilterMode::Linear;
    Texture2DSamplerDesc sampler{settings.wrap, settings.wrap, settings.filter, settings.filter, mip};
    TextureCheckpoint checkpoint = [cancellation](std::string_view) { return checkStopped(cancellation); };
    if (settings.compression != TextureImportCompression::Bc1 && settings.compression != TextureImportCompression::Bc3)
        return writeRgba8TexturePayload({width, height, pixels}, settings.colorSpace, sampler, &checkpoint);

    const auto format = settings.compression == TextureImportCompression::Bc1 ? Texture2DPixelFormat::Bc1Rgba :
                                                                            Texture2DPixelFormat::Bc3Rgba;
    return writeBcTexturePayload({width, height, pixels}, settings.colorSpace, sampler, format, checkpoint);
}

Core::Status appendSheetCells(CatalogCookRequest& request, Core::AssetId texture,
                              TextureImportSettings settings, TextureCheckpoint& checkpoint)
{
    if (auto status = checkpoint("sheetReserve"); !status) return status;
    request.assets.reserve(request.assets.size() + static_cast<Core::usize>(settings.columns) * settings.rows);
    const auto seed = texture.canonicalText();
    for (Core::u32 row = 0; row < settings.rows; ++row) {
        for (Core::u32 column = 0; column < settings.columns; ++column) {
            if (auto status = checkpoint("sheetCell"); !status) return status;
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
    return checkpoint("sheetComplete");
}
} // namespace Tina::Asset::Detail
