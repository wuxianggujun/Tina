#include <tina/asset/MediaCook.hpp>
#include <tina/core/base/Types.hpp>

#include <tina/asset/SourceImportCapture.hpp>
#include <tina/asset/SourceImportProbe.hpp>
#include <tina/asset_format/SpritePayload.hpp>
#include <tina/asset/AssetStore.hpp>
#include <tina/asset/AssetTypedViews.hpp>
#include <tina/asset/CatalogPackageLoad.hpp>
#include <tina/audio/AudioClipView.hpp>
#include <tina/audio/AudioDecode.hpp>
#include <tina/audio/AudioEngine.hpp>
#include <tina/audio/AudioErrors.hpp>
#include <tina/asset_format/AudioClipPayload.hpp>
#include <tina/asset_format/Texture2DPayload.hpp>
#include <tina/core/hash/ContentHashDigest.hpp>
#include <tina/core/io/PackageFile.hpp>
#include <tina/core/io/WriteFile.hpp>
#include "../../src/asset/GltfFileSnapshot.hpp"
#include "../../src/asset/MediaPayloadCache.hpp"
#include "../../src/asset/SourceImportCook.hpp"
#include "../../src/asset/TextureDecode.hpp"
#include "../../src/asset/TextureImport.hpp"
#include "../../src/asset_format/AudioClipVerification.hpp"
#include "support/AudioFixtures.hpp"
#include "support/ImageFixtures.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <iterator>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Tina::Asset {
namespace {

[[nodiscard]] std::string toUtf8(const std::filesystem::path& path)
{
    const auto value = path.u8string();
    return std::string(value.begin(), value.end());
}

using Tests::ImageFixtures::tinyPngBytes;

// Four-frame 8kHz mono PCM16 RIFF/WAVE file.
[[nodiscard]] std::vector<std::byte> tinyWavBytes()
{
    constexpr std::array<Tina::Core::i16, 4> samples{0, 16384, -16384, 32767};
    std::vector<unsigned char> bytes;
    const auto push32 = [&](Core::u32 value) {
        bytes.push_back(static_cast<unsigned char>(value & 0xFFU));
        bytes.push_back(static_cast<unsigned char>((value >> 8U) & 0xFFU));
        bytes.push_back(static_cast<unsigned char>((value >> 16U) & 0xFFU));
        bytes.push_back(static_cast<unsigned char>((value >> 24U) & 0xFFU));
    };
    const auto push16 = [&](Core::u16 value) {
        bytes.push_back(static_cast<unsigned char>(value & 0xFFU));
        bytes.push_back(static_cast<unsigned char>((value >> 8U) & 0xFFU));
    };
    const auto pushTag = [&](const char* tag) {
        bytes.insert(bytes.end(), tag, tag + 4);
    };
    const Core::u32 dataBytes = static_cast<Core::u32>(samples.size() * 2U);
    pushTag("RIFF");
    push32(36U + dataBytes);
    pushTag("WAVE");
    pushTag("fmt ");
    push32(16U);
    push16(1U);      // PCM
    push16(1U);      // mono
    push32(8000U);   // sample rate
    push32(16000U);  // byte rate
    push16(2U);      // block align
    push16(16U);     // bits per sample
    pushTag("data");
    push32(dataBytes);
    for (const Tina::Core::i16 sample : samples) {
        push16(static_cast<Core::u16>(sample));
    }
    std::vector<std::byte> out(bytes.size());
    std::memcpy(out.data(), bytes.data(), bytes.size());
    return out;
}

class MediaCookTests : public ::testing::Test {
  protected:
    void SetUp() override
    {
        root_ = std::filesystem::temp_directory_path() /
                ("tina_media_cook_" + std::to_string(::testing::UnitTest::GetInstance()
                                                          ->random_seed()));
        std::filesystem::remove_all(root_);
        std::filesystem::create_directories(root_ / "textures");
        std::filesystem::create_directories(root_ / "audio");
    }

    void TearDown() override
    {
        std::error_code cleanupError;
        std::filesystem::remove_all(root_, cleanupError);
    }

    [[nodiscard]] std::string writeSource(const std::filesystem::path& relative,
                                          std::span<const std::byte> bytes)
    {
        const auto path = root_ / relative;
        auto status = Core::writeFile(toUtf8(path), bytes);
        EXPECT_TRUE(status) << status.error().message;
        return toUtf8(path);
    }

    [[nodiscard]] SourceImportCaptureConfig captureConfig() const
    {
        return SourceImportCaptureConfig{.sourceRootUtf8 = rootUtf8_};
    }

    void cacheRootUtf8() { rootUtf8_ = toUtf8(root_); }

    std::filesystem::path root_{};
    std::string rootUtf8_{};
};

TEST_F(MediaCookTests, PngCooksOneTextureWithStableId)
{
    cacheRootUtf8();
    const auto png = tinyPngBytes();
    const auto path = writeSource("textures/albedo.png", png);

    auto first = cookTextureFileToCatalogSourceResult(
        path, AssetFormat::TargetPlatform::WindowsX64, captureConfig());
    ASSERT_TRUE(first) << first.error().message;
    auto second = cookTextureFileToCatalogSourceResult(
        path, AssetFormat::TargetPlatform::WindowsX64, captureConfig());
    ASSERT_TRUE(second) << second.error().message;

    ASSERT_EQ(first->request.assets.size(), 1U);
    const auto& texture = first->request.assets[0];
    EXPECT_EQ(texture.assetKind, AssetFormat::AssetKind::Texture2D);
    EXPECT_TRUE(texture.assetId);
    EXPECT_EQ(texture.assetId, second->request.assets[0].assetId);

    auto texturePayload = AssetFormat::parseTexture2DPayload(texture.payload);
    ASSERT_TRUE(texturePayload) << texturePayload.error().message;
    EXPECT_EQ(texturePayload->width, 2U);
    EXPECT_EQ(texturePayload->height, 2U);
    EXPECT_EQ(texturePayload->pixelFormat, AssetFormat::Texture2DPixelFormat::Rgba8Unorm);
    // An imported image carries a complete chain, so a minified sprite samples a real
    // level instead of aliasing against the base.
    EXPECT_EQ(texturePayload->colorSpace, AssetFormat::Texture2DColorSpace::Srgb);
    ASSERT_EQ(texturePayload->levelCount, AssetFormat::texture2DFullMipLevelCount(2, 2));
    ASSERT_EQ(texturePayload->levelCount, 2U);
    EXPECT_EQ(texturePayload->sampler.mipFilter, AssetFormat::Texture2DMipFilterMode::Linear);
    const auto levels = texturePayload->levels();
    EXPECT_EQ(levels.front().width, 2U);
    EXPECT_EQ(levels.front().height, 2U);
    EXPECT_EQ(levels.back().width, 1U);
    EXPECT_EQ(levels.back().height, 1U);
    EXPECT_EQ(levels.back().bytes.size(), 4U);
    ASSERT_EQ(texturePayload->basePixels().size(), 16U);
    EXPECT_EQ(std::to_integer<Core::u8>(texturePayload->basePixels()[0]), 255U);
    EXPECT_EQ(std::to_integer<Core::u8>(texturePayload->basePixels()[5]), 255U);

    ASSERT_EQ(first->sourceImports.units.size(), 1U);
    const auto& unit = first->sourceImports.units.front();
    EXPECT_EQ(unit.importerKind, SourceImporterKind::Texture);
    EXPECT_EQ(unit.importerVersion, 2U);
    ASSERT_EQ(unit.outputs.size(), 1U);
    ASSERT_EQ(first->sourceImports.sources.size(), 1U);
    EXPECT_EQ(first->sourceImports.sources.front().path, "textures/albedo.png");
}

TEST_F(MediaCookTests, AnisotropicSamplerSurvivesSourceCook)
{
    using namespace AssetFormat;
    cacheRootUtf8();
    const auto path = writeSource("textures/albedo.png", tinyPngBytes());
    constexpr auto platform = TargetPlatform::WindowsX64;
    const auto linear = cookTextureFileToCatalogSourceResult(path, platform, captureConfig());
    ASSERT_TRUE(linear) << linear.error().message;
    ASSERT_EQ(linear->request.assets.size(), 1U);
    ASSERT_EQ(linear->sourceImports.units.size(), 1U);

    for (bool mipmaps : {true, false}) {
        SCOPED_TRACE(mipmaps);
        const TextureImportSettings settings{.filter = Texture2DFilterMode::Anisotropic, .mipmaps = mipmaps};
        const auto cooked = cookTextureFileToCatalogSourceResult(path, platform, captureConfig(), {}, settings);
        ASSERT_TRUE(cooked) << cooked.error().message;
        ASSERT_EQ(cooked->request.assets.size(), 1U);
        ASSERT_EQ(cooked->sourceImports.units.size(), 1U);
        const auto& texture = cooked->request.assets.front();
        EXPECT_EQ(texture.assetId, linear->request.assets.front().assetId);
        EXPECT_NE(cooked->sourceImports.units.front().settingsHash, linear->sourceImports.units.front().settingsHash);
        const auto payload = parseTexture2DPayload(texture.payload);
        ASSERT_TRUE(payload) << payload.error().message;
        EXPECT_EQ(payload->sampler.minFilter, Texture2DFilterMode::Anisotropic);
        EXPECT_EQ(payload->sampler.magFilter, Texture2DFilterMode::Anisotropic);
        EXPECT_EQ(payload->sampler.mipFilter, mipmaps ? Texture2DMipFilterMode::Linear : Texture2DMipFilterMode::None);
        EXPECT_EQ(payload->levelCount, mipmaps ? 2U : 1U);
    }
}

// A per-position XOR digest overwrote byte 0 with the media tag, so equal-length
// locators differing only in their first character produced one AssetId. Two such
// images in a single batch were then rejected as "output has multiple owners".
TEST_F(MediaCookTests, GridCellsHaveStableIdentitiesAndSamplerSettings)
{
    cacheRootUtf8();
    const auto path = writeSource("textures/sheet.png", tinyPngBytes());
    constexpr auto platform = AssetFormat::TargetPlatform::WindowsX64;
    TextureImportSettings settings{.filter = AssetFormat::Texture2DFilterMode::Point,
        .wrap = AssetFormat::Texture2DWrapMode::Mirror, .mipmaps = false,
        .compression = TextureImportCompression::Automatic, .columns = 2, .rows = 2};
    auto cooked = cookTextureFileToCatalogSourceResult(path, platform, captureConfig(), {}, settings);
    ASSERT_TRUE(cooked) << cooked.error().message;
    const auto& images = cooked->request.assets;
    ASSERT_EQ(images.size(), 5U);
    auto texture = AssetFormat::parseTexture2DPayload(images[0].payload);
    ASSERT_TRUE(texture);
    EXPECT_EQ(texture->levelCount, 1);
    EXPECT_EQ(texture->sampler.minFilter, settings.filter);
    EXPECT_EQ(texture->sampler.wrapV, settings.wrap);
    ASSERT_TRUE(cookCatalogPackage(cooked->request));
    for (Core::u32 i = 0; i < 4; ++i) {
        const auto& cell = images[i+1];
        ASSERT_EQ(cell.dependencies.size(), 1U);
        EXPECT_EQ(cell.dependencies.front().assetId, images.front().assetId);
        auto region = AssetFormat::parseSpritePayload(cell.payload);
        ASSERT_TRUE(region);
        EXPECT_EQ(region->u0, static_cast<float>(i % 2U) * 0.5F);
        EXPECT_EQ(region->v0, static_cast<float>(i / 2U) * 0.5F);
        EXPECT_EQ(region->u1 - region->u0, 0.5F);
    }
    const auto renamed = writeSource("textures/new.png", tinyPngBytes());
    settings.columns = 1;
    auto second = cookTextureFileToCatalogSourceResult(renamed, platform, captureConfig(), images[0].assetId, settings);
    ASSERT_TRUE(second) << second.error().message;
    ASSERT_EQ(second->request.assets.size(), 3U);
    EXPECT_EQ(images[3].assetId, second->request.assets[2].assetId);
    settings.columns = 3;
    EXPECT_FALSE(cookTextureFileToCatalogSourceResult(path, platform, captureConfig(), {}, settings));
    settings.columns = 2;
    settings.mipmaps = true;
    EXPECT_FALSE(currentTextureSourceImportContract("textures/sheet.png", {}, settings));
}

TEST(MediaSheetCookTests, ChecksCancellationBeforeAllocationBetweenCellsAndAfterLastCell)
{
    const auto texture = deriveTextureMediaAssetId("textures/sheet.png");
    ASSERT_TRUE(texture);
    constexpr TextureImportSettings settings{.mipmaps = false, .columns = 32, .rows = 32};
    constexpr Core::usize cellCount = static_cast<Core::usize>(settings.columns) * settings.rows;
    static_assert(cellCount == TextureImportSettings::MaxCells);

    for (const auto stopAt : {Core::usize{0}, Core::usize{17}, cellCount}) {
        SCOPED_TRACE(stopAt);
        CatalogCookRequest request{};
        request.assets.push_back({.assetKind = AssetFormat::AssetKind::Texture2D, .assetId = *texture});
        const auto originalCapacity = request.assets.capacity();
        Core::CancellationSignal signal;
        Detail::TextureCheckpoint checkpoint = [&](std::string_view phase) {
            const auto cellsWritten = request.assets.size() - 1;
            if ((stopAt == 0 && phase == "sheetReserve") ||
                (stopAt > 0 && stopAt < cellCount && phase == "sheetCell" && cellsWritten == stopAt) ||
                (stopAt == cellCount && phase == "sheetComplete")) {
                signal.requestCancellation();
            }
            return Detail::checkStopped(Core::CancellationToken{signal});
        };

        auto status = Detail::appendSheetCells(request, *texture, settings, checkpoint);
        ASSERT_FALSE(status);
        EXPECT_EQ(status.error().code, AssetErrorCode::SourceImportCancelled);
        EXPECT_EQ(request.assets.size(), stopAt + 1U);
        EXPECT_EQ(request.assets.front().assetId, *texture);
        if (stopAt == 0) EXPECT_EQ(request.assets.capacity(), originalCapacity);
    }
}

TEST_F(MediaCookTests, Bc1CacheIsSeparateFromBc3AndRetainsTextureIdentity)
{
    cacheRootUtf8();
    const auto path = writeSource("textures/opaque.jpg", std::as_bytes(std::span{Tests::ImageFixtures::ProgressiveJpeg}));
    ASSERT_TRUE(std::filesystem::create_directory(root_ / "derived"));
    const auto cachePath = toUtf8(root_ / "derived");
    auto config = captureConfig();
    config.derivedCacheRootUtf8 = cachePath;
    TextureImportSettings settings{.compression = TextureImportCompression::Bc1};
    auto cook = [&] { return cookTextureFileToCatalogSourceResult(path, AssetFormat::TargetPlatform::WindowsX64,
                                                                  config, {}, settings); };
    auto first = cook();
    ASSERT_TRUE(first) << first.error().message;
    const auto& original = first->request.assets.front();
    auto view = AssetFormat::parseTexture2DPayload(original.payload);
    ASSERT_TRUE(view);
    EXPECT_EQ(view->pixelFormat, AssetFormat::Texture2DPixelFormat::Bc1Rgba);
    ASSERT_TRUE(cookCatalogPackage(first->request));
    const auto cacheFile = std::filesystem::directory_iterator(root_ / "derived")->path();
    const auto stamp = std::filesystem::last_write_time(cacheFile) - std::chrono::hours(1);
    std::filesystem::last_write_time(cacheFile, stamp);

    settings.compression = TextureImportCompression::Bc3;
    auto bc3 = cook();
    ASSERT_TRUE(bc3) << bc3.error().message;
    EXPECT_EQ(bc3->request.assets.front().assetId, original.assetId);
    EXPECT_NE(bc3->request.assets.front().payload, original.payload);
    auto bc3View = AssetFormat::parseTexture2DPayload(bc3->request.assets.front().payload);
    ASSERT_TRUE(bc3View);
    EXPECT_EQ(bc3View->pixelFormat, AssetFormat::Texture2DPixelFormat::Bc3Rgba);
    EXPECT_EQ(bc3View->basePixels().size(), view->basePixels().size() * 2U);
    EXPECT_NE(bc3->sourceImports.units.front().settingsHash, first->sourceImports.units.front().settingsHash);

    settings.compression = TextureImportCompression::Bc1;
    auto hit = cook();
    ASSERT_TRUE(hit) << hit.error().message;
    EXPECT_EQ(hit->request.assets.front().payload, original.payload);
    EXPECT_EQ(std::filesystem::last_write_time(cacheFile), stamp);
}

TEST_F(MediaCookTests, Bc1RejectsPngWithAlphaWithoutPublishingDerivedCache)
{
    cacheRootUtf8();
    const auto path = writeSource("textures/alpha.png", tinyPngBytes());
    const auto cachePath = toUtf8(root_ / "derived");
    auto config = captureConfig();
    config.derivedCacheRootUtf8 = cachePath;
    const TextureImportSettings settings{.compression = TextureImportCompression::Bc1};
    auto result = cookTextureFileToCatalogSourceResult(path, AssetFormat::TargetPlatform::WindowsX64,
                                                       config, {}, settings);
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error().code, AssetErrorCode::InvalidCatalogConfig);
    EXPECT_NE(result.error().message.find("fully opaque"), std::string_view::npos);
    EXPECT_FALSE(std::filesystem::exists(root_ / "derived"));
}

TEST_F(MediaCookTests, CachedBc3CoversPartialBlocksAndRecoversFromDamagedPackage)
{
    cacheRootUtf8();
    auto path = writeSource("textures/edge.png", tinyPngBytes());
    const auto directory = root_ / "derived";
    ASSERT_TRUE(std::filesystem::create_directory(directory));
    const auto cachePath = toUtf8(directory);
    auto config = captureConfig();
    config.derivedCacheRootUtf8 = cachePath;
    TextureImportSettings settings{.compression = TextureImportCompression::Bc3};
    auto cook = [&] { return cookTextureFileToCatalogSourceResult(path, AssetFormat::TargetPlatform::WindowsX64,
                                                                  config, {}, settings); };
    auto first = cook();
    ASSERT_TRUE(first) << first.error().message;
    const auto& original = first->request.assets.front().payload;
    auto view = AssetFormat::parseTexture2DPayload(original);
    ASSERT_TRUE(view);
    EXPECT_EQ(view->pixelFormat, AssetFormat::Texture2DPixelFormat::Bc3Rgba);
    ASSERT_EQ(view->levelCount, 2U);
    EXPECT_EQ(view->levels()[0].bytes.size(), 16U);
    EXPECT_EQ(view->levels()[1].bytes.size(), 16U);
    ASSERT_FALSE(std::filesystem::is_empty(directory));
    const auto file = std::filesystem::directory_iterator(directory)->path();
    const auto oldTime = std::filesystem::last_write_time(file) - std::chrono::hours(1);
    std::filesystem::last_write_time(file, oldTime);
    const auto stamp = std::filesystem::last_write_time(file);
    auto hit = cook();
    ASSERT_TRUE(hit);
    EXPECT_EQ(hit->request.assets.front().payload, original);
    EXPECT_EQ(std::filesystem::last_write_time(file), stamp);
    ASSERT_TRUE(Core::writeFile(toUtf8(file), tinyPngBytes()));
    auto repaired = cook();
    ASSERT_TRUE(repaired);
    EXPECT_EQ(repaired->request.assets.front().payload, original);
    EXPECT_TRUE(Core::PackageReader::Open(toUtf8(file)));
    settings.filter = AssetFormat::Texture2DFilterMode::Point;
    auto changed = cook();
    ASSERT_TRUE(changed);
    EXPECT_NE(changed->sourceImports.units.front().settingsHash, first->sourceImports.units.front().settingsHash);
    EXPECT_NE(changed->request.assets.front().payload, original);
}

TEST_F(MediaCookTests, InterruptedCacheHitNeverRecooksAndRetryChecksTheLastPcmSample)
{
    const auto directory = root_ / "derived";
    ASSERT_TRUE(std::filesystem::create_directory(directory));
    const auto contract = currentAudioSourceImportContract("audio/clip.wav");
    ASSERT_TRUE(contract);
    std::vector<float> samples(2U * Core::Detail::HashChunkBytes / sizeof(float) + 1U, 0.25F);
    samples.back() = -0.75F;
    const auto payload = AssetFormat::writeAudioClipPayloadBytes({
        .frameCount = static_cast<Core::u32>(samples.size()), .interleavedPcm = samples});
    ASSERT_TRUE(payload);
    const auto hash = Core::digestContentHashV1(*payload);
    ASSERT_TRUE(hash);
    const Detail::MediaPayloadCache cache{toUtf8(directory), *hash, AssetFormat::TargetPlatform::WindowsX64, *contract};
    auto validate = [](auto bytes, auto& checkpoint) -> Core::Result<bool> {
        auto view = AssetFormat::Detail::parseAudioClipPayload(bytes, &checkpoint);
        if (!view) return Core::failure(std::move(view.error()));
        return view->storage == AssetFormat::AudioClipStorage::MemoryPcm;
    };
    int cooks = 0;
    auto cook = [&] { ++cooks; return *payload; };
    ASSERT_TRUE(cache.obtain(validate, cook, Detail::mediaCacheCheckpoint({})));
    ASSERT_FALSE(std::filesystem::is_empty(directory));
    const auto file = std::filesystem::directory_iterator(directory)->path();
    const auto stamp = std::filesystem::last_write_time(file);
    for (const std::string_view stopAt : {"packageHash", "pcm", "copy"})
    {
        SCOPED_TRACE(stopAt);
        Core::CancellationSignal signal;
        auto check = Detail::mediaCacheCheckpoint(Core::CancellationToken{signal});
        int chunks = 0;
        auto stopped = cache.obtain(validate, cook, [&](std::string_view phase) {
            if (phase == stopAt && ++chunks == 2) signal.requestCancellation();
            return check(phase);
        });
        ASSERT_FALSE(stopped);
        EXPECT_EQ(stopped.error().code, AssetErrorCode::SourceImportCancelled);
        ASSERT_FALSE(stopped.error().context.empty());
        EXPECT_EQ(stopped.error().context.front().operation, "mediaPayloadCache");
        EXPECT_EQ(stopped.error().context.front().detail, stopAt);
        EXPECT_EQ(cooks, 1);
        EXPECT_EQ(std::filesystem::last_write_time(file), stamp);
    }
    auto hit = cache.obtain(validate, cook, Detail::mediaCacheCheckpoint({}));
    ASSERT_TRUE(hit);
    EXPECT_EQ(*hit, *payload);
    EXPECT_EQ(cooks, 1);

    // A matching package digest cannot excuse a non-finite sample in the final partial chunk.
    const float invalid = std::numeric_limits<float>::quiet_NaN();
    std::memcpy(hit->data() + hit->size() - sizeof(float), &invalid, sizeof(float));
    const auto key = toUtf8(file.stem());
    const Core::PackageWriteEntry entry{key, *hit};
    ASSERT_TRUE(Core::writePackageFile(toUtf8(file), std::span{&entry, 1U}));
    auto repaired = cache.obtain(validate, cook, Detail::mediaCacheCheckpoint({}));
    ASSERT_TRUE(repaired);
    EXPECT_EQ(*repaired, *payload);
    EXPECT_EQ(cooks, 2);
}

TEST_F(MediaCookTests, InterruptedCacheWriteLeavesPriorEntryIntactAndOrdinaryIoFailureIsOptional)
{
    const auto directory = root_ / "derived";
    const auto contract = currentTextureSourceImportContract("textures/large.png");
    ASSERT_TRUE(contract);
    const std::vector<std::byte> bytes(2U * Core::Detail::HashChunkBytes + 13U, std::byte{0x36});
    const auto hash = Core::digestContentHashV1(bytes);
    ASSERT_TRUE(hash);
    const Detail::MediaPayloadCache cache{toUtf8(directory), *hash, AssetFormat::TargetPlatform::WindowsX64, *contract};
    auto miss = [](auto, auto&) { return false; };
    auto cook = [&] { return bytes; };
    auto noDirectory = cache.obtain(miss, cook, Detail::mediaCacheCheckpoint({}));
    ASSERT_TRUE(noDirectory);
    EXPECT_EQ(*noDirectory, bytes);
    ASSERT_TRUE(std::filesystem::create_directory(directory));
    ASSERT_TRUE(cache.obtain(miss, cook, Detail::mediaCacheCheckpoint({})));
    ASSERT_FALSE(std::filesystem::is_empty(directory));
    const auto file = std::filesystem::directory_iterator(directory)->path();
    const auto stamp = std::filesystem::last_write_time(file);
    auto replacement = bytes;
    replacement.back() = std::byte{0x75};
    for (const std::string_view stopAt : {"hash", "write", "replace"})
    {
        SCOPED_TRACE(stopAt);
        Core::CancellationSignal signal;
        auto check = Detail::mediaCacheCheckpoint(Core::CancellationToken{signal});
        int chunks = 0;
        // The first write is metadata. Stop after writing the first payload chunk.
        const int stopOn = stopAt == "write" ? 3 : stopAt == "hash" ? 2 : 1;
        auto stopped = cache.obtain(miss, [&] { return replacement; }, [&](std::string_view phase) {
            if (phase == stopAt && ++chunks == stopOn) signal.requestCancellation();
            return check(phase);
        });
        ASSERT_FALSE(stopped);
        EXPECT_EQ(stopped.error().code, AssetErrorCode::SourceImportCancelled);
        ASSERT_FALSE(stopped.error().context.empty());
        EXPECT_EQ(stopped.error().context.front().detail, stopAt);
        EXPECT_EQ(std::filesystem::last_write_time(file), stamp);
        EXPECT_EQ(std::ranges::distance(std::filesystem::directory_iterator(directory)), 1);
        auto kept = cache.obtain([](auto, auto&) { return true; }, [&] { return replacement; },
                                 Detail::mediaCacheCheckpoint({}));
        ASSERT_TRUE(kept);
        EXPECT_EQ(*kept, bytes);
    }
    ASSERT_TRUE(cache.obtain(miss, [&] { return replacement; }, Detail::mediaCacheCheckpoint({})));
    auto retry = cache.obtain([](auto, auto&) { return true; }, cook, Detail::mediaCacheCheckpoint({}));
    ASSERT_TRUE(retry);
    EXPECT_EQ(*retry, replacement);
}

TEST_F(MediaCookTests, MediaSnapshotRetainsAllChunksAndRecordsTheExactWholeFileDigest)
{
    cacheRootUtf8();
    constexpr Core::usize chunk = 1024U * 1024U;
    std::vector<std::byte> bytes(2U * chunk + 37U);
    for (Core::usize i = 0; i < bytes.size(); ++i)
        bytes[i] = static_cast<std::byte>((i + i / chunk * 19U) & 0xFFU);
    const auto root = GltfDetail::snapshotContainmentPath(std::filesystem::canonical(root_));
    const auto file = root_ / "audio/source.bin";
    for (const auto size : {chunk - 1U, chunk, chunk + 1U, bytes.size()})
    {
        SCOPED_TRACE(size);
        const auto input = std::span{bytes}.first(size);
        const auto path = writeSource("audio/source.bin", input);
        auto digest = Core::digestContentHashV1(input);
        ASSERT_TRUE(digest);
        Core::Detail::HashCheckpoint checkpoint;
        auto snapshot = GltfDetail::readCapturedFileSnapshot(
            file, root, size, GltfDetail::CapturedFileKind::Primary, checkpoint);
        ASSERT_TRUE(snapshot) << snapshot.error().message;
        EXPECT_TRUE(std::ranges::equal(snapshot->bytes, input));
        EXPECT_EQ(snapshot->contentHash, *digest);

        SourceImportCandidate candidate;
        auto index = Detail::captureWholeFileSnapshot(candidate, captureConfig(), path, *snapshot);
        ASSERT_TRUE(index);
        ASSERT_EQ(candidate.sources.size(), 1U);
        EXPECT_EQ(candidate.sources.front().fileBytes, size);
        EXPECT_EQ(candidate.sources.front().contentHash, *digest);
        EXPECT_EQ(candidate.sources.front().readExtent, AssetFormat::SourceImportReadExtent::WholeFile);
        auto duplicate = captureSourceImportBytes(candidate, captureConfig(), path,
                                                 AssetFormat::SourceImportReadExtent::WholeFile, input);
        ASSERT_TRUE(duplicate);
        EXPECT_EQ(*duplicate, *index);
    }
}

TEST_F(MediaCookTests, CancelledAudioCookStopsBeforeOpeningAMissingSource)
{
    cacheRootUtf8();
    const auto path = toUtf8(root_ / "audio/missing.wav");
    Core::CancellationSignal stop;
    stop.requestCancellation();
    auto cancelled = Detail::cookAudioSource(path, AssetFormat::TargetPlatform::WindowsX64,
        captureConfig(), {}, AssetFormat::AudioClipStorage::MemoryPcm, Core::CancellationToken{stop});
    ASSERT_FALSE(cancelled);
    EXPECT_EQ(cancelled.error().code, AssetErrorCode::SourceImportCancelled);
    auto retry = cookAudioFileToCatalogSourceResult(path, AssetFormat::TargetPlatform::WindowsX64, captureConfig());
    ASSERT_FALSE(retry);
    EXPECT_EQ(retry.error().code, AssetErrorCode::CatalogFileLoadFailed);
}

TEST_F(MediaCookTests, CancelledTextureCookSkipsColdAndWarmCacheAndCanRetry)
{
    cacheRootUtf8();
    const auto path = writeSource("textures/cancel.png", tinyPngBytes());
    const auto directory = root_ / "derived";
    ASSERT_TRUE(std::filesystem::create_directory(directory));
    const auto cache = toUtf8(directory);
    auto config = captureConfig();
    config.derivedCacheRootUtf8 = cache;
    constexpr auto platform = AssetFormat::TargetPlatform::WindowsX64;
    constexpr TextureImportSettings settings{.compression = TextureImportCompression::Bc3};
    Core::CancellationSignal stop;
    stop.requestCancellation();
    const auto cancel = [&] {
        auto result = Detail::cookTextureSource(path, platform, config, {}, settings, Core::CancellationToken{stop});
        ASSERT_FALSE(result);
        EXPECT_EQ(result.error().code, AssetErrorCode::SourceImportCancelled);
    };
    cancel();
    EXPECT_TRUE(std::filesystem::is_empty(directory));

    Core::CancellationSignal active;
    auto retry = Detail::cookTextureSource(path, platform, config, {}, settings, Core::CancellationToken{active});
    ASSERT_TRUE(retry) << retry.error().message;
    ASSERT_EQ(retry->request.assets.size(), 1U);
    ASSERT_FALSE(std::filesystem::is_empty(directory));
    const auto file = std::filesystem::directory_iterator(directory)->path();
    std::filesystem::last_write_time(file, std::filesystem::last_write_time(file) - std::chrono::hours(1));
    const auto stamp = std::filesystem::last_write_time(file);
    cancel();
    auto hit = cookTextureFileToCatalogSourceResult(path, platform, config, {}, settings);
    ASSERT_TRUE(hit) << hit.error().message;
    ASSERT_EQ(hit->request.assets.size(), 1U);
    EXPECT_EQ(std::filesystem::last_write_time(file), stamp);
    EXPECT_EQ(hit->request.assets.front().assetId, retry->request.assets.front().assetId);
    EXPECT_EQ(hit->request.assets.front().payload, retry->request.assets.front().payload);
}

TEST_F(MediaCookTests, TextureDecodeStopsInsidePngAndProgressiveJpegAndCanRetry)
{
    const auto png = std::as_bytes(std::span{Tests::ImageFixtures::TinyPng});
    const auto jpeg = std::as_bytes(std::span{Tests::ImageFixtures::ProgressiveJpeg});
    const auto interrupt = [](std::span<const std::byte> bytes, int width, int height,
                              std::string_view target, int at) {
        SCOPED_TRACE(target);
        int visits = 0;
        auto result = Detail::decodeTextureRgba8(bytes, width, height, [&](std::string_view phase) noexcept {
            return phase == target && ++visits == at;
        });
        ASSERT_FALSE(result);
        EXPECT_EQ(visits, at);
        EXPECT_EQ(result.error().code, AssetErrorCode::SourceImportCancelled);
        ASSERT_FALSE(result.error().context.empty());
        EXPECT_EQ(result.error().context.front().operation, "decodeTextureRgba8");
        EXPECT_EQ(result.error().context.front().detail, target);
    };
    interrupt(png, 2, 2, "pngChunk", 2);
    interrupt(png, 2, 2, "pngInflate", 1);
    interrupt(png, 2, 2, "pngFilter", 2);
    interrupt(jpeg, 8, 16, "jpegScan", 2);
    interrupt(jpeg, 8, 16, "jpegIdct", 2);
    interrupt(jpeg, 8, 16, "jpegResample", 16);
    interrupt(jpeg, 8, 16, "finish", 1);

    const auto retry = Detail::decodeTextureRgba8(jpeg, 8, 16, {});
    ASSERT_TRUE(retry) << retry.error().message;
    for (int i = 0; i < 8 * 16 * 4; ++i)
        EXPECT_EQ((*retry)[i], i % 4 == 3 ? std::byte{255} : std::byte{128});
    const auto color = Detail::decodeTextureRgba8(png, 2, 2, {});
    ASSERT_TRUE(color) << color.error().message;
    EXPECT_EQ((*color)[0], std::byte{255});
    EXPECT_EQ((*color)[1], std::byte{0});
}

TEST_F(MediaCookTests, TextureDecodeStillRejectsTruncatedDataAndWrongDimensions)
{
    const auto png = std::as_bytes(std::span{Tests::ImageFixtures::TinyPng});
    const auto active = [](std::string_view) noexcept { return false; };
    auto truncated = Detail::decodeTextureRgba8(png.first(45), 2, 2, active);
    ASSERT_FALSE(truncated);
    EXPECT_EQ(truncated.error().code, AssetErrorCode::InvalidCatalogConfig);
    auto mismatch = Detail::decodeTextureRgba8(png, 1, 2, active);
    ASSERT_FALSE(mismatch);
    EXPECT_EQ(mismatch.error().code, AssetErrorCode::InvalidCatalogConfig);
}

TEST_F(MediaCookTests, Bc3KeepsExactSelectorsForConstantFieldsTiesAndClampedEdges)
{
    // Four adjacent blocks: transparent with hidden RGB, distinct reds that
    // round to one RGB565 value, opaque with tied axes and distances, then
    // mixed coverage. The final column and the second row must be repeated.
    constexpr Core::u8 pixels[2][15][4]{
        {{85,9,255,0}, {85,9,255,0}, {85,9,255,0}, {85,9,255,0},
         {255,0,0,255}, {254,1,2,170}, {253,0,3,85}, {30,255,0,0},
         {0,0,0,255}, {8,0,0,255}, {0,8,0,255}, {1,0,0,255},
         {255,255,255,0}, {255,0,0,255}, {0,255,0,80}},
        {{77,4,3,0}, {77,4,3,0}, {77,4,3,0}, {77,4,3,0},
         {30,255,0,0}, {254,1,2,85}, {255,0,0,170}, {253,0,3,255},
         {1,0,0,255}, {2,0,0,255}, {5,0,0,255}, {8,0,0,255},
         {0,0,255,192}, {192,0,30,19}, {98,170,125,148}}};
    constexpr Core::u8 expected[4][16]{
        {},
        {0xff,0x00,0x98,0x13,0x0f,0xf1,0x10,0x0f, 0x00,0xf8,0x00,0xf8,0x00,0x00,0x00,0x00},
        {0xff,0xff,0x00,0x00,0x00,0x00,0x00,0x00, 0x00,0x08,0x00,0x00,0x51,0x2d,0x2d,0x2d},
        {0xff,0x00,0x81,0xbd,0x93,0x3b,0xb9,0x93, 0x00,0xf8,0xe0,0x07,0x52,0xf2,0xf2,0xf2}};
    constexpr TextureImportSettings settings{.mipmaps = false, .compression = TextureImportCompression::Bc3};
    auto payload = Detail::encodeImportedTexture(15, 2, std::as_bytes(std::span{pixels}), settings, {});
    ASSERT_TRUE(payload) << payload.error().message;
    auto view = AssetFormat::parseTexture2DPayload(*payload);
    ASSERT_TRUE(view) << view.error().message;
    ASSERT_EQ(view->pixelFormat, AssetFormat::Texture2DPixelFormat::Bc3Rgba);
    const auto bytes = view->basePixels();
    ASSERT_EQ(bytes.size(), sizeof(expected));
    for (Core::usize block = 0; block < std::size(expected); ++block) {
        EXPECT_TRUE(std::ranges::equal(bytes.subspan(block * 16, 16), std::as_bytes(std::span{expected[block]})))
            << "block " << block;
    }
}

TEST_F(MediaCookTests, Bc3PreservesBlockOrderAcrossBatchesAndMipBoundaries)
{
    // The last column lands in a second batch and the last row in a second
    // block row. Check the base block bytes and the standard writer's layout.
    constexpr Core::u16 Width = 4097;
    constexpr Core::u16 Height = 5;
    const std::array<Core::u8, 4> colors[]{
        {255, 0, 0, 255}, {0, 255, 0, 255}, {255, 255, 255, 0}, {0, 0, 255, 255}};
    std::vector<std::array<Core::u8, 4>> pixels(Width * Height);
    for (Core::usize y = 0; y < Height; ++y)
        for (Core::usize x = 0; x < Width; ++x)
            pixels[y * Width + x] = colors[(y == Height - 1 ? 2U : 0U) + (x == Width - 1 ? 1U : 0U)];

    using namespace AssetFormat;
    const TextureImportSettings settings{.filter = Texture2DFilterMode::Point,
        .wrap = Texture2DWrapMode::Mirror, .compression = TextureImportCompression::Bc3};
    auto payload = Detail::encodeImportedTexture(Width, Height, std::as_bytes(std::span{pixels}), settings, {});
    ASSERT_TRUE(payload) << payload.error().message;
    auto view = parseTexture2DPayload(*payload);
    ASSERT_TRUE(view) << view.error().message;
    ASSERT_EQ(view->levelCount, texture2DFullMipLevelCount(Width, Height));

    constexpr Core::u8 expected[4][16]{
        {0xff,0xff,0,0,0,0,0,0, 0x00,0xf8,0x00,0xf8,0,0,0,0},
        {0xff,0xff,0,0,0,0,0,0, 0xe0,0x07,0xe0,0x07,0,0,0,0},
        {},
        {0xff,0xff,0,0,0,0,0,0, 0x1f,0x00,0x1f,0x00,0,0,0,0}};
    constexpr Core::usize BlocksPerRow = (Width + 3U) / 4U;
    const auto bytes = view->basePixels();
    ASSERT_EQ(bytes.size(), 2U * BlocksPerRow * 16U);
    for (Core::usize row = 0; row < 2; ++row)
        for (Core::usize col = 0; col < BlocksPerRow; ++col)
            EXPECT_TRUE(std::ranges::equal(bytes.subspan((row * BlocksPerRow + col) * 16U, 16U),
                std::as_bytes(std::span{expected[row * 2U + (col + 1U == BlocksPerRow ? 1U : 0U)]})))
                << "row " << row << ", block " << col;

    Detail::TextureLevels levels{};
    for (Core::usize i = 0; i < view->levelCount; ++i) {
        const auto& level = view->levels()[i];
        levels[i] = {level.width, level.height, level.bytes};
    }
    auto reference = writeTexture2DPayloadBytes({.pixelFormat = Texture2DPixelFormat::Bc3Rgba,
        .colorSpace = settings.colorSpace,
        .sampler = {settings.wrap, settings.wrap, settings.filter, settings.filter, Texture2DMipFilterMode::Point},
        .levels = std::span{levels}.first(view->levelCount)});
    ASSERT_TRUE(reference) << reference.error().message;
    EXPECT_EQ(*payload, *reference);
}

TEST_F(MediaCookTests, TextureEncoderStopsBeforeMipGenerationOrDirectBc3Compression)
{
    const std::array<std::byte, 4U * 4U * 4U> pixels{};
    Core::CancellationSignal stop;
    stop.requestCancellation();
    for (const bool mipmaps : {true, false}) {
        const TextureImportSettings settings{.mipmaps = mipmaps, .compression = TextureImportCompression::Bc3};
        auto result = Detail::encodeImportedTexture(4, 4, pixels, settings, Core::CancellationToken{stop});
        ASSERT_FALSE(result);
        EXPECT_EQ(result.error().code, AssetErrorCode::SourceImportCancelled);
        ASSERT_FALSE(result.error().context.empty());
        EXPECT_EQ(result.error().context.back().detail, mipmaps ? "buildMipChain" : "compressBc3");
    }

    const TextureImportSettings direct{.mipmaps = false, .compression = TextureImportCompression::Bc3};
    auto result = Detail::encodeImportedTexture(4, 4, {}, direct, Core::CancellationToken{stop});
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error().code, AssetErrorCode::SourceImportCancelled);
}

TEST_F(MediaCookTests, DistinctImagePathsNeverShareAnAssetId)
{
    cacheRootUtf8();
    const auto png = tinyPngBytes();
    const std::array locators{
        "a.png", "b.png",                        // differ only at index 0
        "textures/a.png", "textures/b.png",      // same, behind a directory
        "ab.png", "ba.png",                      // transposed characters
        "textures/albedo.png", "textures/albedq.png",
    };

    std::vector<Core::AssetId> seen;
    for (const std::string_view locator : locators) {
        const auto path = writeSource(locator, png);
        auto cooked = cookTextureFileToCatalogSourceResult(
            path, AssetFormat::TargetPlatform::WindowsX64, captureConfig());
        ASSERT_TRUE(cooked) << locator << ": " << cooked.error().message;
        ASSERT_EQ(cooked->request.assets.size(), 1U) << locator;
        const Core::AssetId assetId = cooked->request.assets.front().assetId;
        ASSERT_TRUE(assetId) << locator;
        EXPECT_EQ(std::find(seen.begin(), seen.end(), assetId), seen.end())
            << "AssetId collision for " << locator;
        seen.push_back(assetId);
    }
    EXPECT_EQ(seen.size(), locators.size());
}

// Cross-unit corpus: one importer's outputs must not collide with another's for the
// same locator. Media and glTF share one derivation function, and two role-tag
// values are reused across them -- TextureMedia and the glTF metallic-roughness
// texture are both 0x75, AudioMedia and the glTF animation clip are both 0x77.
// Since the tag is also the leading byte of the AssetId, those pairs are separated
// only by the remaining hash inputs (AssetKind for the 0x77 pair, channel for the
// 0x75 pair, where both sides are Texture2D). Media's own two tags differ, so
// texture-vs-audio was never the fragile case; the reuse against glTF is.
TEST_F(MediaCookTests, MediaIdsDoNotCollideWithGltfOutputsSharingTheirRoleTag)
{
    cacheRootUtf8();

    // Same locator, cooked as each media kind: distinct because the tags differ.
    const auto pngPath = writeSource("shared/name.png", tinyPngBytes());
    const auto wavPath = writeSource("shared/name.wav", tinyWavBytes());
    auto texture = cookTextureFileToCatalogSourceResult(
        pngPath, AssetFormat::TargetPlatform::WindowsX64, captureConfig());
    ASSERT_TRUE(texture) << texture.error().message;
    ASSERT_EQ(texture->request.assets.size(), 1U);
    auto audio = cookAudioFileToCatalogSourceResult(
        wavPath, AssetFormat::TargetPlatform::WindowsX64, captureConfig());
    ASSERT_TRUE(audio) << audio.error().message;
    ASSERT_EQ(audio->request.assets.size(), 1U);
    EXPECT_NE(texture->request.assets.front().assetId, audio->request.assets.front().assetId);

    // The identity must also survive being reached by the two public entry points on
    // a byte-for-byte identical locator, which the cook path cannot express because
    // the extension is part of the locator. The glTF side of the tag reuse is pinned
    // in GltfCookTests, which can reach that cooker; here the point is that the media
    // derivation is a pure function of (locator, kind) and never of call order.
    constexpr std::string_view locator = "shared/name";
    const auto mediaTexture = deriveTextureMediaAssetId(locator);
    const auto mediaAudio = deriveAudioMediaAssetId(locator);
    ASSERT_TRUE(mediaTexture) << mediaTexture.error().message;
    ASSERT_TRUE(mediaAudio) << mediaAudio.error().message;
    EXPECT_NE(*mediaTexture, *mediaAudio)
        << "one locator produced the same id for both media kinds";

    // Stable across repeated calls: a project reopened later must resolve the same
    // ids, so the derivation cannot depend on anything but its inputs.
    const auto textureAgain = deriveTextureMediaAssetId(locator);
    const auto audioAgain = deriveAudioMediaAssetId(locator);
    ASSERT_TRUE(textureAgain) << textureAgain.error().message;
    ASSERT_TRUE(audioAgain) << audioAgain.error().message;
    EXPECT_EQ(*mediaTexture, *textureAgain);
    EXPECT_EQ(*mediaAudio, *audioAgain);
}

// Long locators must stay distinct where they differ only past the point a fixed
// buffer would cut. A derivation that hashed a truncated prefix would return the
// same id for both, and the collision would surface only on deep project trees --
// the ones least likely to appear in a fixture.
//
// Exercised through the derivation entry point rather than by cooking real files:
// a locator long enough to be interesting exceeds Windows MAX_PATH for the fixture
// root, so a file-based version would only ever prove that the filesystem refused
// the path. Locator length is what the derivation consumes, and the source-import
// limit (MaxPathBytes) allows locators far longer than MAX_PATH permits on disk.
TEST_F(MediaCookTests, LongLocatorsDifferingOnlyNearTheEndStayDistinct)
{
    const std::string prefix = "textures/" + std::string(240, 'p') + "/asset_name_";
    const auto left = deriveTextureMediaAssetId(prefix + "a.png");
    const auto right = deriveTextureMediaAssetId(prefix + "b.png");
    ASSERT_TRUE(left) << left.error().message;
    ASSERT_TRUE(right) << right.error().message;
    EXPECT_NE(*left, *right)
        << "two long locators differing only near the end collided; the derivation "
           "is hashing a truncated prefix";

    // The same locator must also be stable, so the inequality above is a real
    // difference rather than the derivation returning something unrepeatable.
    const auto repeated = deriveTextureMediaAssetId(prefix + "a.png");
    ASSERT_TRUE(repeated) << repeated.error().message;
    EXPECT_EQ(*left, *repeated);
}

TEST_F(MediaCookTests, WavCooksAudioClipAndRejectsNonAudioBytes)
{
    cacheRootUtf8();
    const auto wav = tinyWavBytes();
    const auto path = writeSource("audio/step.wav", wav);

    auto cooked = cookAudioFileToCatalogSourceResult(
        path, AssetFormat::TargetPlatform::WindowsX64, captureConfig());
    ASSERT_TRUE(cooked) << cooked.error().message;
    ASSERT_EQ(cooked->request.assets.size(), 1U);
    const auto& clip = cooked->request.assets.front();
    EXPECT_EQ(clip.assetKind, AssetFormat::AssetKind::AudioClip);
    EXPECT_EQ(clip.assetTypeVersion, AssetFormat::AudioClipWire::SchemaVersion);
    auto payload = AssetFormat::parseAudioClipPayload(clip.payload);
    ASSERT_TRUE(payload) << payload.error().message;
    EXPECT_EQ(payload->storage, AssetFormat::AudioClipStorage::MemoryPcm);
    EXPECT_EQ(payload->channels, 1U);
    EXPECT_EQ(payload->sampleRate, 8000U);
    EXPECT_EQ(payload->frameCount, 4U);

    ASSERT_EQ(cooked->sourceImports.units.size(), 1U);
    EXPECT_EQ(cooked->sourceImports.units.front().importerKind, SourceImporterKind::Audio);
    EXPECT_EQ(cooked->sourceImports.units.front().importerVersion, 6U);

    const auto png = tinyPngBytes();
    const auto bogus = writeSource("audio/not_audio.wav", png);
    auto rejected = cookAudioFileToCatalogSourceResult(
        bogus, AssetFormat::TargetPlatform::WindowsX64, captureConfig());
    EXPECT_FALSE(rejected);
}

TEST_F(MediaCookTests, EveryAudioCodecUsesTheSameRecipeAndDirectCookerWithUtf8Paths)
{
    cacheRootUtf8();
    for (const auto* filename : Tests::AudioFixtureNames) {
        SCOPED_TRACE(filename);
        auto relative = std::filesystem::path{u8"audio/音乐_"};
        relative += filename;
        const auto encoded = Tests::readAudioFixture(filename);
        const auto path = writeSource(relative, encoded);
        auto direct = cookAudioFileToCatalogSourceResult(
            path, AssetFormat::TargetPlatform::WindowsX64, captureConfig());
        ASSERT_TRUE(direct) << direct.error().message;
        ASSERT_EQ(direct->request.assets.size(), 1U);
        auto pcm = Audio::decodeAudioMemory(encoded);
        ASSERT_TRUE(pcm) << pcm.error().message;
        auto reference = AssetFormat::writeAudioClipPayloadBytes({
            .channels = static_cast<Core::u16>(pcm->channels()), .sampleRate = pcm->sampleRate(),
            .frameCount = static_cast<Core::u32>(pcm->frameCount()), .interleavedPcm = pcm->interleavedPcm(),
        });
        ASSERT_TRUE(reference) << reference.error().message;
        EXPECT_EQ(direct->request.assets.front().payload, *reference);
        const auto recipe = "platform WindowsX64\naudioclip 12345678901234567890123456789012 file " +
                            toUtf8(relative) + "\n";
        const auto recipePath = writeSource("music.recipe", std::as_bytes(std::span{recipe.data(), recipe.size()}));
        auto fromRecipe = loadCatalogCookRecipeSourceFile(recipePath, captureConfig());
        ASSERT_TRUE(fromRecipe) << fromRecipe.error().message;
        ASSERT_EQ(fromRecipe->request.assets.size(), 1U);
        EXPECT_EQ(fromRecipe->request.assets[0].payload, direct->request.assets[0].payload);
        EXPECT_EQ(fromRecipe->sourceImports.units[0].importerVersion, 6U);
        EXPECT_EQ(direct->sourceImports.units[0].importerVersion, 6U);
        EXPECT_EQ(direct->sourceImports.sources[0].fileBytes, encoded.size());
        EXPECT_EQ(direct->sourceImports.sources[0].path, toUtf8(relative));
        auto payload = AssetFormat::parseAudioClipPayload(direct->request.assets[0].payload);
        ASSERT_TRUE(payload) << payload.error().message;
        EXPECT_EQ(payload->storage, AssetFormat::AudioClipStorage::MemoryPcm);
        EXPECT_EQ(payload->channels, 2U);
        EXPECT_EQ(payload->sampleRate, 48000U);
        EXPECT_EQ(payload->frameCount, 4800U);
    }
}

TEST_F(MediaCookTests, MemoryPcmRejectsANonFiniteTailWithoutCachingEarlierBlocksAndCanRetry)
{
    cacheRootUtf8();
    const auto directory = root_ / "derived";
    ASSERT_TRUE(std::filesystem::create_directory(directory));
    const auto cache = toUtf8(directory);
    auto config = captureConfig();
    config.derivedCacheRootUtf8 = cache;
    constexpr auto platform = AssetFormat::TargetPlatform::WindowsX64;
    std::vector<float> samples(4097, 0.25F);
    samples.back() = std::numeric_limits<float>::quiet_NaN();
    const auto path = writeSource("audio/tail.wav", Tests::makePcmWav(samples, 1, 32, true));
    auto failed = cookAudioFileToCatalogSourceResult(path, platform, config);
    ASSERT_FALSE(failed);
    EXPECT_EQ(failed.error().code, Audio::AudioErrorCode::DecodeFailed);
    EXPECT_TRUE(std::filesystem::is_empty(directory));

    samples.back() = -0.5F;
    ASSERT_EQ(writeSource("audio/tail.wav", Tests::makePcmWav(samples, 1, 32, true)), path);
    auto retry = cookAudioFileToCatalogSourceResult(path, platform, config);
    ASSERT_TRUE(retry) << retry.error().message;
    ASSERT_EQ(retry->request.assets.size(), 1U);
    auto view = AssetFormat::parseAudioClipPayload(retry->request.assets.front().payload);
    ASSERT_TRUE(view) << view.error().message;
    EXPECT_TRUE(std::ranges::equal(view->interleavedPcm, samples));
    EXPECT_FALSE(std::filesystem::is_empty(directory));
}

TEST_F(MediaCookTests, CancelledStreamCookLeavesCacheEmptyAndRecipeRetryMatchesDirect)
{
    cacheRootUtf8();
    const auto path = writeSource("audio/theme.wav", Tests::readAudioFixture("tone.wav"));
    constexpr std::string_view recipe = "platform WindowsX64\n"
        "audioclip 12345678901234567890123456789012 file audio/theme.wav stream\n";
    const auto recipePath = writeSource("theme.recipe", std::as_bytes(std::span{recipe}));
    const auto directory = root_ / "derived";
    ASSERT_TRUE(std::filesystem::create_directory(directory));
    const auto cache = toUtf8(directory);
    auto config = captureConfig();
    config.derivedCacheRootUtf8 = cache;
    constexpr auto platform = AssetFormat::TargetPlatform::WindowsX64;
    constexpr auto storage = AssetFormat::AudioClipStorage::EncodedStream;
    Core::CancellationSignal stop;
    stop.requestCancellation();
    const Core::CancellationToken token{stop};
    auto direct = Detail::cookAudioSource(path, platform, config, {}, storage, token);
    ASSERT_FALSE(direct);
    EXPECT_EQ(direct.error().code, AssetErrorCode::SourceImportCancelled);
    auto fromRecipe = Detail::loadCatalogCookRecipeFileInternal(recipePath, &config, token);
    ASSERT_FALSE(fromRecipe);
    EXPECT_EQ(fromRecipe.error().code, AssetErrorCode::SourceImportCancelled);
    EXPECT_TRUE(std::filesystem::is_empty(directory));

    auto retry = cookAudioFileToCatalogSourceResult(path, platform, config, {}, storage);
    ASSERT_TRUE(retry) << retry.error().message;
    ASSERT_FALSE(std::filesystem::is_empty(directory));
    auto recipeRetry = loadCatalogCookRecipeSourceFile(recipePath, config);
    ASSERT_TRUE(recipeRetry) << recipeRetry.error().message;
    ASSERT_EQ(retry->request.assets.size(), 1U);
    ASSERT_EQ(recipeRetry->request.assets.size(), 1U);
    EXPECT_EQ(retry->request.assets.front().payload, recipeRetry->request.assets.front().payload);
}

TEST_F(MediaCookTests, EncodedStreamCatalogIsMuchSmallerThanMemoryPcm)
{
    cacheRootUtf8();
    const auto encoded = Tests::readAudioFixture("tone-vorbis.ogg");
    const auto path = writeSource("audio/theme.ogg", encoded);
    auto memory = cookAudioFileToCatalogSourceResult(
        path, AssetFormat::TargetPlatform::WindowsX64, captureConfig());
    ASSERT_TRUE(memory) << memory.error().message;
    auto stream = cookAudioFileToCatalogSourceResult(
        path, AssetFormat::TargetPlatform::WindowsX64, captureConfig(), {},
        AssetFormat::AudioClipStorage::EncodedStream);
    ASSERT_TRUE(stream) << stream.error().message;
    const auto& memoryAsset = memory->request.assets.front();
    const auto& streamAsset = stream->request.assets.front();
    auto memoryView = AssetFormat::parseAudioClipPayload(memoryAsset.payload);
    auto streamView = AssetFormat::parseAudioClipPayload(streamAsset.payload);
    ASSERT_TRUE(memoryView) << memoryView.error().message;
    ASSERT_TRUE(streamView) << streamView.error().message;
    EXPECT_EQ(memoryView->storage, AssetFormat::AudioClipStorage::MemoryPcm);
    EXPECT_EQ(streamView->storage, AssetFormat::AudioClipStorage::EncodedStream);
    EXPECT_EQ(streamView->codec, AssetFormat::AudioClipCodec::Opus);
    EXPECT_EQ(streamView->sampleRate, 48000U);
    EXPECT_EQ(streamView->frameCount, memoryView->frameCount);
    EXPECT_GT(streamView->encoded.size(), 0U);
    EXPECT_EQ(streamAsset.payload.size(),
              AssetFormat::AudioClipWire::HeaderBytes + streamView->encoded.size());
    EXPECT_EQ(memoryAsset.payload.size(),
              AssetFormat::AudioClipWire::HeaderBytes + memoryView->interleavedPcm.size_bytes());
    EXPECT_FALSE(Audio::pcmClipViewFromAudioClipPayload(*streamView));
    auto opus = Audio::AudioDecoder::open(streamView->encoded);
    ASSERT_TRUE(opus) << opus.error().message;
    EXPECT_EQ(opus->channels(), streamView->channels);
}

TEST_F(MediaCookTests, DirectAndRecipeStreamsKeepTheResampledFrameCount)
{
    cacheRootUtf8();
    // 352 frames at 8 kHz yield 2112 frames at 48 kHz, leaving a 192-frame tail.
    const std::array<float, 352> pcm{};
    const auto path = writeSource("audio/short.wav", Tests::makePcmWav(pcm));
    constexpr std::string_view recipe = "platform WindowsX64\n"
        "audioclip 12345678901234567890123456789012 file audio/short.wav stream\n";
    const auto recipePath = writeSource("short.recipe", std::as_bytes(std::span{recipe}));
    auto direct = cookAudioFileToCatalogSourceResult(
        path, AssetFormat::TargetPlatform::WindowsX64, captureConfig(), {}, AssetFormat::AudioClipStorage::EncodedStream);
    ASSERT_TRUE(direct) << direct.error().message;
    auto fromRecipe = loadCatalogCookRecipeSourceFile(recipePath, captureConfig());
    ASSERT_TRUE(fromRecipe) << fromRecipe.error().message;
    ASSERT_EQ(direct->request.assets.size(), 1U);
    ASSERT_EQ(fromRecipe->request.assets.size(), 1U);
    const auto& payload = direct->request.assets.front().payload;
    EXPECT_EQ(fromRecipe->request.assets.front().payload, payload);
    auto clip = AssetFormat::parseAudioClipPayload(payload);
    ASSERT_TRUE(clip) << clip.error().message;
    EXPECT_EQ(clip->sampleRate, 48000U);
    EXPECT_EQ(clip->frameCount, 2112U);
    auto decoded = Audio::decodeAudioMemory(clip->encoded);
    ASSERT_TRUE(decoded) << decoded.error().message;
    EXPECT_EQ(decoded->frameCount(), clip->frameCount);
}

TEST_F(MediaCookTests, OggCatalogLeaseKeepsMusicAliveUntilNaturalStopCompletion)
{
    cacheRootUtf8();
    const auto source = writeSource("audio/music.ogg", Tests::readAudioFixture("tone-vorbis.ogg"));
    auto cooked = cookAudioFileToCatalogSourceResult(
        source, AssetFormat::TargetPlatform::WindowsX64, captureConfig());
    ASSERT_TRUE(cooked) << cooked.error().message;
    const auto catalogRoot = toUtf8(root_ / "cooked");
    ASSERT_TRUE(cookAndPublishCatalogPackage(catalogRoot, cooked->request));
    std::pmr::unsynchronized_pool_resource memory;
    auto package = loadCookedAssetsFromPackage(catalogRoot, {}, {
        .manifest = {.catalog = {.maxEntries = 8, .maxDependencies = 8,
                                 .maxDependenciesPerAsset = 8, .memoryResource = &memory}},
        .validation = {.file = {.memoryResource = &memory}, .verifyTypedPayload = true},
    }, {.file = {.memoryResource = &memory}});
    ASSERT_TRUE(package) << package.error().message;
    ASSERT_EQ(package->catalog.entryCount(), 1U);
    ASSERT_EQ(package->assets.size(), 1U);
    auto store = AssetStore::Create({.initialAssetReserve = 1, .memoryResource = &memory});
    ASSERT_TRUE(store);
    auto handle = store->publish(std::move(package->assets[0]));
    ASSERT_TRUE(handle);
    auto lease = store->acquire(*handle);
    ASSERT_TRUE(lease);
    auto clip = parseAudioClipFromCooked(*lease->get());
    ASSERT_TRUE(clip);
    auto pcm = Audio::pcmClipViewFromAudioClipPayload(*clip);
    ASSERT_TRUE(pcm);
    auto engine = Audio::AudioEngine::Create({.voiceCapacity = 1, .commandCapacity = 8, .completionCapacity = 8});
    ASSERT_TRUE(engine);
    auto voice = engine->playOneShotPcm(*pcm, Audio::AudioBusId::Music);
    ASSERT_TRUE(voice);
    ASSERT_TRUE(engine->pumpCompletions(8));
    ASSERT_TRUE(store->unload(*handle));
    EXPECT_EQ(store->state(*handle), AssetLogicalState::UnloadPending);
    ASSERT_NE(lease->get(), nullptr);
    std::vector<float> output(5000 * 2);
    engine->mixRealtime(output.data(), 5000, 2, 48000);
    EXPECT_TRUE(std::any_of(output.begin(), output.end(), [](float value) { return value != 0; }));
    std::array<Audio::AudioCompletionEvent, 8> events{};
    auto count = engine->pumpCompletions(events, 8);
    ASSERT_TRUE(count);
    ASSERT_EQ(*count, 1U);
    EXPECT_EQ(events[0].kind, Audio::AudioCompletionKind::Stopped);
    *lease = AssetLease{};
    EXPECT_EQ(store->activeCount(), 0U);
}

TEST_F(MediaCookTests, TruncatedOggDoesNotPublishAnAudioImport)
{
    cacheRootUtf8();
    auto encoded = Tests::readAudioFixture("tone-vorbis.ogg");
    encoded.pop_back();
    const auto path = writeSource("audio/truncated.ogg", encoded);
    EXPECT_FALSE(cookAudioFileToCatalogSourceResult(
        path, AssetFormat::TargetPlatform::WindowsX64, captureConfig()));
    EXPECT_FALSE(parseCatalogCookRecipe(
        "audioclip 12345678901234567890123456789012 file audio/truncated.ogg", rootUtf8_));
}

TEST_F(MediaCookTests, SourceOutsideRootFailsClosed)
{
    cacheRootUtf8();
    const auto png = tinyPngBytes();
    const auto outside =
        std::filesystem::temp_directory_path() / "tina_media_cook_outside.png";
    auto status = Core::writeFile(toUtf8(outside), png);
    ASSERT_TRUE(status) << status.error().message;

    auto rejected = cookTextureFileToCatalogSourceResult(
        toUtf8(outside), AssetFormat::TargetPlatform::WindowsX64, captureConfig());
    EXPECT_FALSE(rejected);

    std::error_code cleanupError;
    std::filesystem::remove(outside, cleanupError);
}

} // namespace
} // namespace Tina::Asset
