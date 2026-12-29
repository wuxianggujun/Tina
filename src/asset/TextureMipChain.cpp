#include <tina/asset/TextureMipChain.hpp>
#include "TextureImport.hpp"
#include "asset_format/Texture2DPayloadWriter.hpp"
#include <tina/core/base/Types.hpp>

#include <tina/asset/AssetErrors.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <new>
#include <utility>

namespace Tina::Asset {
namespace {

inline constexpr Core::u32 ChannelsPerPixel = 4;

[[nodiscard]] Core::Status checkTexture(Detail::TextureCheckpoint* checkpoint, std::string_view phase)
{
    return checkpoint && *checkpoint ? (*checkpoint)(phase) : Core::success();
}

// Every possible RGBA8 colour byte has one exact sRGB decode. Evaluate the GPU
// sampler's curve once per byte value, keeping the filtered output in float.
[[nodiscard]] const std::array<float, 256>& srgbDecodeTable() noexcept
{
    static const auto table = [] {
        std::array<float, 256> values{};
        for (Core::usize i = 0; i < values.size(); ++i)
        {
            const float value = static_cast<float>(i) / 255.0F;
            values[i] = value <= 0.04045F ? value / 12.92F
                                          : std::pow((value + 0.055F) / 1.055F, 2.4F);
        }
        return values;
    }();
    return table;
}

[[nodiscard]] Core::u8 linearToSrgbByte(float linear) noexcept
{
    const float clamped = linear < 0.0F ? 0.0F : (linear > 1.0F ? 1.0F : linear);
    const float encoded = clamped <= 0.0031308F
                              ? clamped * 12.92F
                              : 1.055F * std::pow(clamped, 1.0F / 2.4F) - 0.055F;
    return static_cast<Core::u8>(encoded * 255.0F + 0.5F);
}

[[nodiscard]] Core::u8 unitToByte(float value) noexcept
{
    const float clamped = value < 0.0F ? 0.0F : (value > 1.0F ? 1.0F : value);
    return static_cast<Core::u8>(clamped * 255.0F + 0.5F);
}

[[nodiscard]] Core::u16 nextMipExtent(Core::u16 extent) noexcept
{
    return extent > 1U ? static_cast<Core::u16>(extent / 2U) : static_cast<Core::u16>(1);
}

// Source pixels a destination pixel covers along one axis. Halving an odd extent floors,
// which would leave the trailing row or column contributing to no destination pixel at
// all and drop that edge content from every smaller level. The last destination pixel
// takes a third tap instead.
struct AxisWindow final {
    Core::u32 start = 0;
    Core::u32 count = 0;
};

[[nodiscard]] AxisWindow axisWindow(Core::u32 destinationIndex, Core::u16 sourceExtent,
                                    Core::u16 destinationExtent) noexcept
{
    if (sourceExtent == destinationExtent)
    {
        return AxisWindow{.start = destinationIndex, .count = 1};
    }
    const Core::u32 start = destinationIndex * 2U;
    const bool isLast = destinationIndex + 1U == static_cast<Core::u32>(destinationExtent);
    const bool sourceIsOdd = (sourceExtent % 2U) != 0U;
    return AxisWindow{.start = start, .count = (isLast && sourceIsOdd) ? 3U : 2U};
}

// Callers reserve enough space before appending. An in-place chain borrows
// earlier levels from output, so appending must keep their addresses stable.
[[nodiscard]] Core::Status appendDownsampledRgba8(
    std::span<const std::byte> source, Core::u16 sourceWidth, Core::u16 sourceHeight,
    std::vector<std::byte>& output, Core::u16 destinationWidth, Core::u16 destinationHeight,
    bool isSrgb, Detail::TextureCheckpoint* checkpoint)
{
    const float* const srgb = isSrgb ? srgbDecodeTable().data() : nullptr;
    const auto rowBytes = static_cast<Core::usize>(destinationWidth) * ChannelsPerPixel;
    for (Core::u32 y = 0; y < destinationHeight; ++y)
    {
        if (auto status = checkTexture(checkpoint, "textureMipRow"); !status) return status;
        // Initialize only the row we are about to write, after the cancellation check.
        output.resize(output.size() + rowBytes);
        const auto destination = std::span{output}.last(rowBytes);
        const AxisWindow rows = axisWindow(y, sourceHeight, destinationHeight);
        for (Core::u32 x = 0; x < destinationWidth; ++x)
        {
            const AxisWindow columns = axisWindow(x, sourceWidth, destinationWidth);

            float alphaSum = 0.0F;
            float weightedRed = 0.0F;
            float weightedGreen = 0.0F;
            float weightedBlue = 0.0F;
            Core::u32 sampleCount = 0;

            for (Core::u32 row = 0; row < rows.count; ++row)
            {
                const Core::u32 sourceY = rows.start + row;
                for (Core::u32 column = 0; column < columns.count; ++column)
                {
                    const Core::u32 sourceX = columns.start + column;
                    const Tina::Core::usize offset =
                        (static_cast<Tina::Core::usize>(sourceY) * sourceWidth + sourceX) *
                        ChannelsPerPixel;

                    const auto red = static_cast<Core::u8>(source[offset]);
                    const auto green = static_cast<Core::u8>(source[offset + 1U]);
                    const auto blue = static_cast<Core::u8>(source[offset + 2U]);
                    const auto alphaByte = static_cast<Core::u8>(source[offset + 3U]);

                    // Alpha is linear even in an sRGB texture: it is coverage, not colour,
                    // so running it through the transfer function would bend blending.
                    const float alpha = static_cast<float>(alphaByte) / 255.0F;
                    const float linearRed = isSrgb ? srgb[red] : static_cast<float>(red) / 255.0F;
                    const float linearGreen = isSrgb ? srgb[green] : static_cast<float>(green) / 255.0F;
                    const float linearBlue = isSrgb ? srgb[blue] : static_cast<float>(blue) / 255.0F;

                    alphaSum += alpha;
                    weightedRed += linearRed * alpha;
                    weightedGreen += linearGreen * alpha;
                    weightedBlue += linearBlue * alpha;
                    ++sampleCount;
                }
            }

            const Core::usize destinationOffset = x * ChannelsPerPixel;
            const float averageAlpha =
                sampleCount == 0 ? 0.0F : alphaSum / static_cast<float>(sampleCount);

            if (alphaSum <= 0.0F)
            {
                // Every covered pixel is fully transparent, so there is no colour to carry.
                // Dividing by the zero alpha would produce a NaN that encodes as noise.
                destination[destinationOffset] = std::byte{0};
                destination[destinationOffset + 1U] = std::byte{0};
                destination[destinationOffset + 2U] = std::byte{0};
                destination[destinationOffset + 3U] = std::byte{0};
                continue;
            }

            const float linearRed = weightedRed / alphaSum;
            const float linearGreen = weightedGreen / alphaSum;
            const float linearBlue = weightedBlue / alphaSum;

            destination[destinationOffset] =
                static_cast<std::byte>(isSrgb ? linearToSrgbByte(linearRed) : unitToByte(linearRed));
            destination[destinationOffset + 1U] = static_cast<std::byte>(
                isSrgb ? linearToSrgbByte(linearGreen) : unitToByte(linearGreen));
            destination[destinationOffset + 2U] = static_cast<std::byte>(
                isSrgb ? linearToSrgbByte(linearBlue) : unitToByte(linearBlue));
            destination[destinationOffset + 3U] = static_cast<std::byte>(unitToByte(averageAlpha));
        }
    }
    return Core::success();
}

} // namespace

std::span<const AssetFormat::Texture2DLevelDesc> Texture2DMipChainRgba8::fillLevelDescs(
    std::array<AssetFormat::Texture2DLevelDesc, AssetFormat::Texture2DWire::MaxLevelCount>& storage)
    const noexcept
{
    const std::span<const std::byte> owned{bytes};
    for (Core::u8 index = 0; index < levelCount; ++index)
    {
        const Level& level = levels[index];
        storage[index] = AssetFormat::Texture2DLevelDesc{
            .width = level.width,
            .height = level.height,
            .bytes = owned.subspan(level.byteOffset, level.byteSize),
        };
    }
    return std::span<const AssetFormat::Texture2DLevelDesc>{storage}.first(levelCount);
}

Core::Result<Texture2DMipChainRgba8>
buildTexture2DMipChainRgba8(Core::u16 width, Core::u16 height,
                            std::span<const std::byte> rgba8BasePixels,
                            AssetFormat::Texture2DColorSpace colorSpace)
{
    Texture2DMipChainRgba8 chain{};
    Detail::TextureLevels levels{};
    auto count = Detail::buildRgba8MipLevels({width, height, rgba8BasePixels}, colorSpace,
                                            Detail::MipBaseStorage::Copy, chain.bytes, levels, nullptr);
    if (!count) return Core::failure(std::move(count.error()));

    // The public chain owns even the base. Keep offsets so it can be moved or copied.
    chain.levelCount = *count;
    for (Core::u8 index = 0; index < chain.levelCount; ++index)
    {
        const auto& level = levels[index];
        chain.levels[index] = {level.width, level.height,
            static_cast<Core::u32>(level.bytes.data() - chain.bytes.data()),
            static_cast<Core::u32>(level.bytes.size())};
    }
    return chain;
}

namespace {

struct MipLayout final {
    Core::u8 count;
    Core::usize tailBytes;
};

[[nodiscard]] Core::usize byteSize(const AssetFormat::Texture2DLevelDesc& level) noexcept
{
    return static_cast<Core::usize>(level.width) * level.height * ChannelsPerPixel;
}

[[nodiscard]] Core::Result<MipLayout> describeMipChain(
    AssetFormat::Texture2DLevelDesc base, AssetFormat::Texture2DColorSpace colorSpace,
    Detail::TextureLevels& levels)
{
    const auto [width, height, rgba8BasePixels] = base;
    if (width == 0 || height == 0 || width > AssetFormat::Texture2DWire::MaxDimension ||
        height > AssetFormat::Texture2DWire::MaxDimension)
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                             "texture mip chain base extent is out of range");
    }
    if (colorSpace != AssetFormat::Texture2DColorSpace::Linear &&
        colorSpace != AssetFormat::Texture2DColorSpace::Srgb)
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                             "texture mip chain colour space is unknown");
    }

    if (rgba8BasePixels.size() != byteSize(base))
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                             "texture mip chain base pixels do not match the base extent");
    }

    const Core::u8 levelCount = AssetFormat::texture2DFullMipLevelCount(width, height);
    if (levelCount == 0 || levelCount > AssetFormat::Texture2DWire::MaxLevelCount)
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                             "texture mip chain level count is out of range");
    }

    levels[0] = base;
    Core::usize tailBytes = 0;
    for (Core::u8 index = 1; index < levelCount; ++index)
    {
        const auto& previous = levels[index - 1U];
        auto& level = levels[index];
        level = {nextMipExtent(previous.width), nextMipExtent(previous.height), {}};
        tailBytes += byteSize(level);
    }
    return MipLayout{levelCount, tailBytes};
}

[[nodiscard]] Core::Status generateMipTail(std::span<AssetFormat::Texture2DLevelDesc> levels,
                                           std::vector<std::byte>& output,
                                           AssetFormat::Texture2DColorSpace colorSpace,
                                           Detail::TextureCheckpoint* checkpoint)
{
    const bool isSrgb = colorSpace == AssetFormat::Texture2DColorSpace::Srgb;
    for (Core::usize index = 1; index < levels.size(); ++index)
    {
        const auto& previous = levels[index - 1U];
        auto& level = levels[index];
        if (auto status = appendDownsampledRgba8(previous.bytes, previous.width, previous.height,
                                                 output, level.width, level.height, isSrgb, checkpoint); !status)
        {
            return status;
        }
        level.bytes = std::span{output}.last(byteSize(level));
    }
    return Core::success();
}

} // namespace

Core::Result<Core::u8> Detail::buildRgba8MipLevels(
    AssetFormat::Texture2DLevelDesc base, AssetFormat::Texture2DColorSpace colorSpace,
    MipBaseStorage baseStorage, std::vector<std::byte>& storage, TextureLevels& levels,
    TextureCheckpoint* checkpoint)
{
    auto layout = describeMipChain(base, colorSpace, levels);
    if (!layout) return Core::failure(std::move(layout.error()));
    const auto baseBytes = baseStorage == MipBaseStorage::Copy ? base.bytes.size() : 0U;
    if (auto status = checkTexture(checkpoint, "textureAllocate"); !status)
        return Core::failure(std::move(status.error()));
    try
    {
        storage.clear();
        storage.reserve(baseBytes + layout->tailBytes);
    } catch (const std::bad_alloc&)
    {
        return Core::failure(AssetErrorCode::AllocationFailed,
                             "texture mip chain allocation failed");
    }

    if (auto status = checkTexture(checkpoint, "textureBase"); !status)
        return Core::failure(std::move(status.error()));
    if (baseStorage == MipBaseStorage::Copy)
    {
        storage.insert(storage.end(), base.bytes.begin(), base.bytes.end());
        levels[0].bytes = storage;
    }
    if (auto status = generateMipTail(std::span{levels}.first(layout->count), storage,
                                      colorSpace, checkpoint); !status)
    {
        return Core::failure(std::move(status.error()));
    }
    return layout->count;
}

Core::Result<Core::u8> Detail::describeRgba8MipLevels(
    AssetFormat::Texture2DLevelDesc base, AssetFormat::Texture2DColorSpace colorSpace, TextureLevels& levels)
{
    auto layout = describeMipChain(base, colorSpace, levels);
    if (!layout) return Core::failure(std::move(layout.error()));
    return layout->count;
}

Core::Status Detail::buildNextRgba8MipLevel(
    AssetFormat::Texture2DLevelDesc source, Core::u16 width, Core::u16 height,
    AssetFormat::Texture2DColorSpace colorSpace, std::vector<std::byte>& output, TextureCheckpoint* checkpoint)
{
    if (auto status = checkTexture(checkpoint, "textureAllocate"); !status) return status;
    try
    {
        output.clear();
        output.reserve(byteSize({width, height, {}}));
        return appendDownsampledRgba8(source.bytes, source.width, source.height, output,
                                     width, height, colorSpace == AssetFormat::Texture2DColorSpace::Srgb,
                                     checkpoint);
    }
    catch (const std::bad_alloc&)
    {
        return Core::failure(AssetErrorCode::AllocationFailed,
                             "next texture mip level allocation failed");
    }
}

Core::Result<std::vector<std::byte>> Detail::writeRgba8TexturePayload(
    AssetFormat::Texture2DLevelDesc base, AssetFormat::Texture2DColorSpace colorSpace,
    AssetFormat::Texture2DSamplerDesc sampler, TextureCheckpoint* checkpoint, Rgba8Alpha alpha)
{
    TextureLevels levels{base};
    MipLayout layout{1, 0};
    if (sampler.mipFilter != AssetFormat::Texture2DMipFilterMode::None)
    {
        auto described = describeMipChain(base, colorSpace, levels);
        if (!described) return Core::failure(std::move(described.error()));
        layout = *described;
        if (layout.count == 1) sampler.mipFilter = AssetFormat::Texture2DMipFilterMode::None;
    }

    if (auto status = checkTexture(checkpoint, "textureReserve"); !status)
        return Core::failure(std::move(status.error()));
    const auto chain = std::span{levels}.first(layout.count);
    auto payload = AssetFormat::Detail::beginTexture2DPayload({
        .pixelFormat = AssetFormat::Texture2DPixelFormat::Rgba8Unorm,
        .colorSpace = colorSpace,
        .sampler = sampler,
        .levels = chain,
    }, AssetFormat::Detail::TextureLevelSource::GenerateMipTail);
    if (!payload) return payload;

    // The writer reserved the final capacity including all generated rows.
    // A cancelled import drops the unpublished payload.
    constexpr Core::usize chunkBytes = 1024U * 1024U;
    static_assert(chunkBytes % ChannelsPerPixel == 0);
    const auto baseOffset = payload->size();
    auto remaining = base.bytes;
    while (!remaining.empty())
    {
        if (auto status = checkTexture(checkpoint, "textureBase"); !status)
            return Core::failure(std::move(status.error()).withContext("writeRgba8TexturePayload", "copyBaseLevel"));
        const auto chunk = remaining.first((std::min)(remaining.size(), chunkBytes));
        payload->insert(payload->end(), chunk.begin(), chunk.end());
        if (alpha == Rgba8Alpha::Opaque)
        {
            if (auto status = checkTexture(checkpoint, "textureAlpha"); !status)
                return Core::failure(std::move(status.error()));
            const auto bytes = chunk.size();
            auto* const appended = payload->data() + (payload->size() - bytes);
            for (Core::usize i = 3; i < bytes; i += ChannelsPerPixel)
                appended[i] = std::byte{0xFF};
        }
        remaining = remaining.subspan(chunk.size());
    }
    if (auto status = checkTexture(checkpoint, "textureBaseComplete"); !status)
        return Core::failure(std::move(status.error()).withContext("writeRgba8TexturePayload", "copyBaseLevel"));
    if (layout.tailBytes == 0) return payload;

    // The first filter pass must see the same coverage as the emitted base level.
    chain.front().bytes = std::span{*payload}.subspan(baseOffset, base.bytes.size());
    if (auto status = generateMipTail(chain, *payload, colorSpace, checkpoint); !status)
    {
        return Core::failure(std::move(status.error()).withContext("writeRgba8TexturePayload", "buildMipChain"));
    }
    if (auto status = checkTexture(checkpoint, "textureComplete"); !status)
        return Core::failure(std::move(status.error()));
    return payload;
}

Core::Result<std::vector<std::byte>>
writeMippedTexture2DPayloadBytesRgba8(Core::u16 width, Core::u16 height,
                                      std::span<const std::byte> rgba8BasePixels,
                                      AssetFormat::Texture2DColorSpace colorSpace)
{
    return Detail::writeRgba8TexturePayload({width, height, rgba8BasePixels}, colorSpace, {}, nullptr);
}

} // namespace Tina::Asset
