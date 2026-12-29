#include <tina/asset/AssetErrors.hpp>
#include <tina/core/base/Types.hpp>
#include <tina/asset/AssetSystem.hpp>
#include <tina/asset/CatalogPackage.hpp>
#include <tina/asset/CatalogPackageValidation.hpp>
#include <tina/asset/CatalogSnapshot.hpp>
#include <tina/asset_format/AnimationClip3DPayload.hpp>
#include <tina/asset_format/AssetFormat.hpp>
#include <tina/asset_format/AssetFormatErrors.hpp>
#include <tina/asset_format/AudioClipPayload.hpp>
#include <tina/asset_format/LocalizationTablePayload.hpp>
#include <tina/asset_format/ShaderPayload.hpp>
#include <tina/asset_format/SkinnedMeshPayload.hpp>
#include <tina/asset_format/StaticMeshPayload.hpp>
#include <tina/asset_format/TileMapChunkPayload.hpp>
#include <tina/core/hash/ContentHashDigest.hpp>

#include "../../src/asset/CatalogPackageValidator.hpp"
#include "support/Utf8Path.hpp"
#include "support/CatalogPackageTestSupport.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <memory_resource>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Tina::Asset {
namespace {

using Bytes = std::vector<std::byte>;

class TrackingMemoryResource final : public std::pmr::memory_resource {
  public:
    [[nodiscard]] Tina::Core::usize outstandingAllocations() const noexcept
    {
        return m_outstandingAllocations;
    }

  private:
    void* do_allocate(Tina::Core::usize bytes, Tina::Core::usize alignment) override
    {
        void* pointer = std::pmr::new_delete_resource()->allocate(bytes, alignment);
        ++m_outstandingAllocations;
        return pointer;
    }

    void do_deallocate(void* pointer, Tina::Core::usize bytes, Tina::Core::usize alignment) override
    {
        std::pmr::new_delete_resource()->deallocate(pointer, bytes, alignment);
        --m_outstandingAllocations;
    }

    [[nodiscard]] bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override
    {
        return this == &other;
    }

    Tina::Core::usize m_outstandingAllocations = 0;
};

void putU8(Bytes& bytes, Core::usize offset, Core::u8 value)
{
    bytes.at(offset) = static_cast<std::byte>(value);
}
void putU16(Bytes& bytes, Core::usize offset, Core::u16 value)
{
    putU8(bytes, offset, static_cast<Core::u8>(value & 0xFFU));
    putU8(bytes, offset + 1U, static_cast<Core::u8>((value >> 8U) & 0xFFU));
}
void putU32(Bytes& bytes, Core::usize offset, Core::u32 value)
{
    for (Core::usize index = 0; index < 4U; ++index)
    {
        putU8(bytes, offset + index, static_cast<Core::u8>((value >> (index * 8U)) & 0xFFU));
    }
}
void putU64(Bytes& bytes, Core::usize offset, Core::u64 value)
{
    for (Core::usize index = 0; index < 8U; ++index)
    {
        putU8(bytes, offset + index, static_cast<Core::u8>((value >> (index * 8U)) & 0xFFU));
    }
}
template <Core::usize Size> void putFixed(Bytes& bytes, Core::usize offset, const std::array<std::byte, Size>& value)
{
    std::copy(value.begin(), value.end(), bytes.begin() + static_cast<Tina::Core::isize>(offset));
}

Core::AssetId::Bytes idBytes(Core::u8 seed)
{
    Core::AssetId::Bytes bytes{};
    bytes[0] = static_cast<std::byte>(seed);
    bytes[15] = static_cast<std::byte>(seed ^ 0x5AU);
    return bytes;
}

Core::u64 alignUp(Core::u64 value, Core::u32 alignment)
{
    return (value + alignment - 1U) & ~(static_cast<Core::u64>(alignment) - 1U);
}

Bytes makeCookedSprite(Core::u8 assetSeed)
{
    constexpr std::array<std::byte, 4> Payload{std::byte{0x10}, std::byte{0x20}, std::byte{0x30}, std::byte{0x40}};
    constexpr Core::u32 PayloadAlignment = 16U;
    const auto payloadOffset = alignUp(AssetFormat::Wire::CookedAssetHeaderBytes, PayloadAlignment);
    const auto fileBytes = payloadOffset + Payload.size();
    Bytes bytes(static_cast<Core::usize>(fileBytes), std::byte{0});

    putFixed(bytes, 0U, AssetFormat::Wire::CookedAssetMagic);
    putU16(bytes, 8U, AssetFormat::Wire::SchemaMajor);
    putU16(bytes, 10U, AssetFormat::Wire::SchemaMinor);
    putU32(bytes, 12U, AssetFormat::Wire::CookedAssetHeaderBytes);
    putU16(bytes, 16U, static_cast<Core::u16>(AssetFormat::AssetKind::Sprite));
    putU16(bytes, 18U, 1U);
    putU16(bytes, 20U, static_cast<Core::u16>(AssetFormat::TargetPlatform::WindowsX64));
    putU8(bytes, 22U, static_cast<Core::u8>(AssetFormat::EndianTag::Little));
    putU8(bytes, 23U, static_cast<Core::u8>(AssetFormat::HashAlgorithm::Xxh3_128V1));
    putFixed(bytes, 32U, idBytes(assetSeed));
    putU64(bytes, 64U, AssetFormat::Wire::CookedAssetHeaderBytes);
    putU32(bytes, 72U, 0U);
    putU32(bytes, 76U, AssetFormat::Wire::DependencyEntryBytes);
    putU64(bytes, 80U, payloadOffset);
    putU64(bytes, 88U, Payload.size());
    putU32(bytes, 96U, PayloadAlignment);
    putU64(bytes, 104U, fileBytes);
    putFixed(bytes, static_cast<Core::usize>(payloadOffset), Payload);

    const auto digest = Core::digestContentHashV1(Payload);
    EXPECT_TRUE(digest.has_value());
    putFixed(bytes, 48U, digest->bytes());
    return bytes;
}

Bytes makeSingleSpriteManifest(Core::u8 assetSeed, Core::u64 cookedFileBytes, Core::ContentHash contentHash)
{
    Bytes bytes(AssetFormat::Wire::CookedManifestHeaderBytes + AssetFormat::Wire::ManifestEntryBytes, std::byte{0});
    putFixed(bytes, 0U, AssetFormat::Wire::CookedManifestMagic);
    putU16(bytes, 8U, AssetFormat::Wire::SchemaMajor);
    putU16(bytes, 10U, AssetFormat::Wire::SchemaMinor);
    putU32(bytes, 12U, AssetFormat::Wire::CookedManifestHeaderBytes);
    putU16(bytes, 16U, static_cast<Core::u16>(AssetFormat::TargetPlatform::WindowsX64));
    putU8(bytes, 18U, static_cast<Core::u8>(AssetFormat::EndianTag::Little));
    putU8(bytes, 19U, static_cast<Core::u8>(AssetFormat::HashAlgorithm::Xxh3_128V1));
    putU32(bytes, 24U, 1U);
    putU32(bytes, 28U, AssetFormat::Wire::ManifestEntryBytes);
    putU32(bytes, 32U, 0U);
    putU32(bytes, 36U, AssetFormat::Wire::DependencyEntryBytes);
    putU64(bytes, 40U, AssetFormat::Wire::CookedManifestHeaderBytes);
    putU64(bytes, 48U, AssetFormat::Wire::CookedManifestHeaderBytes + AssetFormat::Wire::ManifestEntryBytes);
    putU64(bytes, 56U, bytes.size());

    const auto offset = AssetFormat::Wire::CookedManifestHeaderBytes;
    putFixed(bytes, offset, idBytes(assetSeed));
    putFixed(bytes, offset + 16U, contentHash.bytes());
    putU16(bytes, offset + 32U, static_cast<Core::u16>(AssetFormat::AssetKind::Sprite));
    putU16(bytes, offset + 34U, 1U);
    putU32(bytes, offset + 40U, 0U);
    putU32(bytes, offset + 44U, 0U);
    putU64(bytes, offset + 48U, cookedFileBytes);
    return bytes;
}

Core::Result<CatalogSnapshot> makeSingleSpriteCatalog(const std::filesystem::path& root,
                                                      std::span<const std::byte> cooked, Core::u8 assetSeed, Core::u64 cookedFileBytes,
                                                      Core::ContentHash contentHash,
                                                      std::pmr::memory_resource& resource)
{
    const auto manifestBytes = makeSingleSpriteManifest(assetSeed, cookedFileBytes, contentHash);
    std::vector<CatalogPackageObjectBlob> objects;
    if (!cooked.empty()) objects.push_back({AssetFormat::AssetKind::Sprite, *Core::AssetId::fromBytes(idBytes(assetSeed)), cooked});
    auto published = TestSupport::writePackage(root, manifestBytes, objects);
    if (!published) return Core::failure(std::move(published.error()));
    return openCatalogPackage(TestSupport::toUtf8(root), CatalogPackageOpenConfig{
        .manifest = {.catalog = {.memoryResource = &resource}}, .objectValidation = Tina::Asset::CatalogObjectValidation::OnDemand});
}

[[nodiscard]] std::string toUtf8(const std::filesystem::path& path)
{
    const auto u8 = path.u8string();
    return std::string(u8.begin(), u8.end());
}

void resetDirectory(const std::filesystem::path& path)
{
    std::filesystem::remove_all(path);
    std::filesystem::create_directories(path);
}

TEST(CatalogPackageValidationTests, AcceptsCompletePackage)
{
    TrackingMemoryResource resource;
    constexpr Core::u8 Seed = 0x21U;
    constexpr std::array<std::byte, 4> Payload{std::byte{0x10}, std::byte{0x20}, std::byte{0x30}, std::byte{0x40}};
    const auto digest = Core::digestContentHashV1(Payload);
    ASSERT_TRUE(digest.has_value());

    const auto cooked = makeCookedSprite(Seed);
    const auto catalogRoot = std::filesystem::temp_directory_path() / "tina_package_valid";
    resetDirectory(catalogRoot);

    auto catalog = makeSingleSpriteCatalog(catalogRoot, cooked, Seed, cooked.size(), *digest, resource);
    ASSERT_TRUE(catalog.has_value());

    CatalogPackageValidationConfig config{
        .file = CookedAssetFileLoadConfig{.memoryResource = &resource},
        .verifyContent = true,
    };
    const auto status = validateCatalogPackage(*catalog, config);
    ASSERT_TRUE(status.has_value()) << status.error().message;

    catalog = CatalogSnapshot{};
    std::error_code errorCode;
    std::filesystem::remove_all(catalogRoot, errorCode);
    EXPECT_EQ(resource.outstandingAllocations(), 0U);
}

TEST(CatalogPackageValidationTests, RejectsMissingObjectFile)
{
    TrackingMemoryResource resource;
    constexpr Core::u8 Seed = 0x22U;
    constexpr std::array<std::byte, 4> Payload{std::byte{0x10}, std::byte{0x20}, std::byte{0x30}, std::byte{0x40}};
    const auto digest = Core::digestContentHashV1(Payload);
    ASSERT_TRUE(digest.has_value());

    const auto cooked = makeCookedSprite(Seed);
    const auto catalogRoot = std::filesystem::temp_directory_path() / "tina_package_missing";
    resetDirectory(catalogRoot);
    // Publish a manifest with the object intentionally absent from the package.

    auto catalog = makeSingleSpriteCatalog(catalogRoot, {}, Seed, cooked.size(), *digest, resource);
    ASSERT_TRUE(catalog.has_value());

    CatalogPackageValidationConfig config{.verifyContent = false};
    const auto status = validateCatalogPackage(*catalog, config);
    ASSERT_FALSE(status.has_value());
    EXPECT_EQ(status.error().code, Core::CoreErrorCode::NotFound);
    const auto expectedAssetId = Core::AssetId::fromBytes(idBytes(Seed))->canonicalText();
    const auto assetContext = std::find_if(status.error().context.begin(), status.error().context.end(),
                                           [](const Core::ErrorContext& context) {
                                               return context.operation == "assetId";
                                           });
    ASSERT_NE(assetContext, status.error().context.end());
    EXPECT_EQ(assetContext->detail, std::string(expectedAssetId.data(), expectedAssetId.size()));

    catalog = CatalogSnapshot{};
    std::error_code errorCode;
    std::filesystem::remove_all(catalogRoot, errorCode);
    EXPECT_EQ(resource.outstandingAllocations(), 0U);
}

TEST(CatalogPackageValidationTests, RejectsSizeMismatchWithoutContentVerify)
{
    TrackingMemoryResource resource;
    constexpr Core::u8 Seed = 0x23U;
    constexpr std::array<std::byte, 4> Payload{std::byte{0x10}, std::byte{0x20}, std::byte{0x30}, std::byte{0x40}};
    const auto digest = Core::digestContentHashV1(Payload);
    ASSERT_TRUE(digest.has_value());

    const auto cooked = makeCookedSprite(Seed);
    const auto catalogRoot = std::filesystem::temp_directory_path() / "tina_package_size";
    resetDirectory(catalogRoot);

    // Lie about size in catalog entry.
    auto catalog = makeSingleSpriteCatalog(catalogRoot, cooked, Seed, cooked.size() + 8U, *digest, resource);
    ASSERT_TRUE(catalog.has_value());

    CatalogPackageValidationConfig config{.verifyContent = false};
    const auto status = validateCatalogPackage(*catalog, config);
    ASSERT_FALSE(status.has_value());
    EXPECT_EQ(status.error().code, AssetErrorCode::CatalogEntryMismatch);

    catalog = CatalogSnapshot{};
    std::error_code errorCode;
    std::filesystem::remove_all(catalogRoot, errorCode);
    EXPECT_EQ(resource.outstandingAllocations(), 0U);
}

TEST(CatalogPackageValidationTests, CancelledImportSkipsPayloadAndRequiresCompleteTypedRetry)
{
    TrackingMemoryResource memory;
    const auto id = TestSupport::assetId(1U);
    auto texture = AssetFormat::writeCookedTexture2DAssetRgba8(id, 1, 1, TestSupport::defaultPayload());
    ASSERT_TRUE(texture);
    const auto package = TestSupport::writeCookedPackage("tina_cancelled_import_validation",
        {{.assetId = id, .assetKind = AssetFormat::AssetKind::Texture2D, .cookedBytes = std::move(*texture)}});
    const auto root = toUtf8(package.root);
    {
        auto catalog = openCatalogPackage(root, {.manifest = {.catalog = {.memoryResource = &memory}}});
        ASSERT_TRUE(catalog);
        const auto before = catalog->packageReader().statistics();
        CatalogPackageValidationConfig config{.file = {.memoryResource = &memory}, .verifyTypedPayload = true};
        Core::CancellationSignal signal;
        signal.requestCancellation();
        auto cancelled = Detail::CatalogPackageValidator::validate(*catalog, config,
            Detail::importValidationCheckpoint(Core::CancellationToken{signal}));
        ASSERT_FALSE(cancelled);
        EXPECT_EQ(cancelled.error().code, AssetErrorCode::SourceImportCancelled);
        EXPECT_EQ(catalog->packageReader().statistics().payloadValidationPasses, before.payloadValidationPasses);

        auto system = AssetSystem::Create({.memoryResource = &memory, .requireTypedPayloads = true});
        ASSERT_TRUE(system);
        auto rejected = system->bindCatalog(root, std::move(*catalog));
        ASSERT_FALSE(rejected);
        EXPECT_EQ(rejected.error().code, AssetErrorCode::InvalidCatalogConfig);
        ASSERT_TRUE(*catalog);
        Core::CancellationSignal retry;
        ASSERT_TRUE(Detail::CatalogPackageValidator::validate(*catalog, config,
            Detail::importValidationCheckpoint(Core::CancellationToken{retry})));
        EXPECT_EQ(catalog->packageReader().statistics().payloadValidationPasses, before.payloadValidationPasses + 1U);
        ASSERT_TRUE(system->bindCatalog(root, std::move(*catalog)));
    }
    TestSupport::removePackage(package);
    EXPECT_EQ(memory.outstandingAllocations(), 0U);
}

TEST(CatalogPackageValidationTests, InterruptingEitherDigestRequiresCompleteRetryOnSameMapping)
{
    TrackingMemoryResource memory;
    const auto id = TestSupport::assetId(1U);
    const Bytes pixels(1024U * 768U * 4U, std::byte{0x35});
    auto texture = AssetFormat::writeCookedTexture2DAssetRgba8(id, 1024, 768, pixels);
    ASSERT_TRUE(texture);
    const auto package = TestSupport::writeCookedPackage("tina_cancelled_single_object",
        {{.assetId = id, .assetKind = AssetFormat::AssetKind::Texture2D, .cookedBytes = std::move(*texture)}});
    const auto root = toUtf8(package.root);
    {
        auto catalog = openCatalogPackage(root, {.manifest = {.catalog = {.memoryResource = &memory}}});
        ASSERT_TRUE(catalog);
        const auto before = catalog->packageReader().statistics();
        auto system = AssetSystem::Create({.memoryResource = &memory, .requireTypedPayloads = true});
        ASSERT_TRUE(system);
        CatalogPackageValidationConfig config{
            .file = {.verifyContentHash = false, .memoryResource = &memory}, .verifyTypedPayload = true};
        for (const std::string_view stopAt : {"packageHash", "cookedHash"})
        {
            SCOPED_TRACE(stopAt);
            Core::CancellationSignal signal;
            auto check = Detail::importValidationCheckpoint(Core::CancellationToken{signal});
            Core::usize chunks = 0;
            auto interrupted = Detail::CatalogPackageValidator::validate(*catalog, config,
                [&](std::string_view phase) {
                    if (phase == stopAt && ++chunks == 2) signal.requestCancellation();
                    return check(phase);
                });
            ASSERT_FALSE(interrupted);
            EXPECT_EQ(interrupted.error().code, AssetErrorCode::SourceImportCancelled);
            ASSERT_FALSE(interrupted.error().context.empty());
            EXPECT_EQ(interrupted.error().context.front().detail, stopAt);
            const auto stats = catalog->packageReader().statistics();
            EXPECT_EQ(stats.payloadValidationPasses, before.payloadValidationPasses + (stopAt == "cookedHash" ? 1U : 0U));
            EXPECT_EQ(stats.payloadValidationFailures, 0U);
            EXPECT_FALSE(system->bindCatalog(root, std::move(*catalog)));
            ASSERT_TRUE(*catalog);
        }
        Core::CancellationSignal retry;
        ASSERT_TRUE(Detail::CatalogPackageValidator::validate(*catalog, config,
            Detail::importValidationCheckpoint(Core::CancellationToken{retry})));
        const auto after = catalog->packageReader().statistics();
        EXPECT_EQ(after.payloadValidationPasses, before.payloadValidationPasses + 1U);
        EXPECT_EQ(after.payloadValidationCacheHits, before.payloadValidationCacheHits + 1U);
        ASSERT_TRUE(system->bindCatalog(root, std::move(*catalog)));
    }
    TestSupport::removePackage(package);
    EXPECT_EQ(memory.outstandingAllocations(), 0U);
}

TEST(CatalogPackageValidationTests, InterruptedPcmScanRequiresFullTypedRetryOnSameMapping)
{
    TrackingMemoryResource memory;
    const auto id = TestSupport::assetId(1U);
    const std::vector<float> samples(2U * Core::Detail::HashChunkBytes / sizeof(float) + 1U, 0.25F);
    auto clip = AssetFormat::writeCookedAudioClipAsset(id, {
        .frameCount = static_cast<Core::u32>(samples.size()), .interleavedPcm = samples});
    ASSERT_TRUE(clip);
    const auto package = TestSupport::writeCookedPackage("tina_cancelled_catalog_pcm",
        {{.assetId = id, .assetKind = AssetFormat::AssetKind::AudioClip, .cookedBytes = std::move(*clip)}});
    const auto root = toUtf8(package.root);
    {
        auto catalog = openCatalogPackage(root, {.manifest = {.catalog = {.memoryResource = &memory}}});
        ASSERT_TRUE(catalog);
        const auto before = catalog->packageReader().statistics();
        CatalogPackageValidationConfig config{.file = {.memoryResource = &memory}, .verifyTypedPayload = true};
        Core::CancellationSignal signal;
        auto check = Detail::importValidationCheckpoint(Core::CancellationToken{signal});
        Core::usize chunks = 0;
        auto stopped = Detail::CatalogPackageValidator::validate(*catalog, config, [&](std::string_view phase) {
            if (phase == "pcm" && ++chunks == 2) signal.requestCancellation();
            return check(phase);
        });
        ASSERT_FALSE(stopped);
        EXPECT_EQ(stopped.error().code, AssetErrorCode::SourceImportCancelled);
        ASSERT_FALSE(stopped.error().context.empty());
        EXPECT_EQ(stopped.error().context.front().detail, "pcm");
        EXPECT_EQ(stopped.error().context.back().detail, "typedAudioClip");
        EXPECT_EQ(chunks, 2U);
        auto system = AssetSystem::Create({.memoryResource = &memory, .requireTypedPayloads = true});
        ASSERT_TRUE(system);
        EXPECT_FALSE(system->bindCatalog(root, std::move(*catalog)));
        ASSERT_TRUE(*catalog);

        Core::usize hashChunks = 0;
        chunks = 0;
        ASSERT_TRUE(Detail::CatalogPackageValidator::validate(*catalog, config, [&](std::string_view phase) {
            if (phase == "cookedHash") ++hashChunks;
            if (phase == "pcm") ++chunks;
            return Core::success();
        }));
        EXPECT_EQ(hashChunks, 3U);
        EXPECT_EQ(chunks, 3U);
        const auto after = catalog->packageReader().statistics();
        EXPECT_EQ(after.payloadValidationPasses, before.payloadValidationPasses + 1U);
        EXPECT_EQ(after.payloadValidationCacheHits, before.payloadValidationCacheHits + 1U);
        EXPECT_EQ(after.payloadValidationFailures, before.payloadValidationFailures);
        EXPECT_TRUE(system->bindCatalog(root, std::move(*catalog)));
    }
    TestSupport::removePackage(package);
    EXPECT_EQ(memory.outstandingAllocations(), 0U);
}

TEST(CatalogPackageValidationTests, CancelledAudioOpenStopsBeforeInvalidTailAndRetryRejectsIt)
{
    TrackingMemoryResource memory;
    const auto id = TestSupport::assetId(1U);
    const std::vector<float> samples(Core::Detail::HashChunkBytes / sizeof(float) + 1U, 0.25F);
    auto payload = AssetFormat::writeAudioClipPayloadBytes({
        .frameCount = static_cast<Core::u32>(samples.size()), .interleavedPcm = samples});
    ASSERT_TRUE(payload);
    // Include the final NaN in both digests so only the PCM scan can reject it.
    putU32(*payload, payload->size() - sizeof(float), 0x7FC0'0000U);
    auto clip = AssetFormat::writeCookedAssetBytes({.assetKind = AssetFormat::AssetKind::AudioClip,
        .assetTypeVersion = AssetFormat::AudioClipWire::SchemaVersion, .assetId = id, .payload = *payload});
    ASSERT_TRUE(clip);
    const auto package = TestSupport::writeCookedPackage("tina_cancelled_audio_open",
        {{.assetId = id, .assetKind = AssetFormat::AssetKind::AudioClip, .cookedBytes = std::move(*clip)}});
    const auto root = toUtf8(package.root);
    CatalogPackageOpenConfig config{.manifest = {.catalog = {.memoryResource = &memory}},
        .objectValidation = CatalogObjectValidation::OnOpen, .validation = {.verifyTypedPayload = true}};
    Core::CancellationSignal signal;
    auto check = Detail::importValidationCheckpoint(Core::CancellationToken{signal});
    Core::usize chunks = 0;
    auto stopped = Detail::CatalogPackageValidator::open(root, config, [&](std::string_view phase) {
        if (phase == "pcm" && ++chunks == 2) signal.requestCancellation();
        return check(phase);
    });
    ASSERT_FALSE(stopped);
    EXPECT_EQ(stopped.error().code, AssetErrorCode::SourceImportCancelled);
    auto retry = Detail::CatalogPackageValidator::open(root, config, Detail::importValidationCheckpoint({}));
    ASSERT_FALSE(retry);
    EXPECT_EQ(retry.error().code, AssetFormat::AssetFormatErrorCode::InvalidLayout);
    EXPECT_TRUE(std::ranges::any_of(retry.error().context, [](const auto& context) {
        return context.operation == "validateCatalogPackage" && context.detail == "typedAudioClip";
    }));
    TestSupport::removePackage(package);
    EXPECT_EQ(memory.outstandingAllocations(), 0U);
}

// Leave one vertex and the end of the last triangle in the second blocks.
constexpr Core::u32 MeshVertexCount = Core::Detail::HashChunkBytes / AssetFormat::StaticMeshWire::BytesPerVertex + 1U;
constexpr Core::u32 MeshIndexCount = (Core::Detail::HashChunkBytes / sizeof(Core::u32) / 3U + 1U) * 3U;

enum class MeshFault { None, NonFinite, Handedness, Joint, Weight, Index };

struct MeshScan final {
    std::string_view phase;
    Core::usize blocks;
    MeshFault fault;
};

constexpr MeshScan VertexScan{"meshVertices", 2U, MeshFault::NonFinite};
constexpr MeshScan TangentScan{"meshTangents", 2U, MeshFault::Handedness};
constexpr auto InfluenceBlocks = (MeshVertexCount + 4095U) / 4096U;
constexpr MeshScan WeightScan{"meshInfluences", InfluenceBlocks, MeshFault::Weight};
constexpr MeshScan JointScan{"meshInfluences", InfluenceBlocks, MeshFault::Joint};
constexpr MeshScan IndexScan{"meshIndices", 2U, MeshFault::Index};
constexpr std::array StaticScans{VertexScan, TangentScan, IndexScan};
constexpr std::array SkinnedScans{VertexScan, TangentScan, WeightScan, IndexScan};

Core::Result<Bytes> makeMultiBlockMesh(Core::AssetId id, AssetFormat::AssetKind kind, MeshFault fault = MeshFault::None)
{
    constexpr auto stride = AssetFormat::StaticMeshWire::FloatsPerVertex;
    std::vector<float> vertices(MeshVertexCount * stride);
    for (Core::usize offset = 0; offset < vertices.size(); offset += stride)
    {
        vertices[offset + 6U] = 1.0F;
        vertices[offset + 9U] = 1.0F;
    }
    std::vector<Core::u32> indices(MeshIndexCount);
    indices.back() = MeshVertexCount - 1U;
    const std::array submeshes{AssetFormat::StaticMeshSubmeshDesc{.indexCount = MeshIndexCount}};
    const bool skinned = kind == AssetFormat::AssetKind::SkinnedMesh;
    constexpr auto slots = AssetFormat::SkinnedMeshWire::InfluencesPerVertex;
    constexpr auto entries = MeshVertexCount * slots;
    auto makePayload = [&] {
        if (!skinned) return AssetFormat::writeStaticMeshPayloadBytes({
            .submeshes = submeshes, .vertices = vertices, .indices = indices});

        const std::array<AssetFormat::SkinnedMeshJointDesc, 2> joints{};
        const std::array<float, 32> inverseBind{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1,
                                               1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        std::vector<Core::u16> jointIndices(entries), weights(entries);
        for (Core::usize i = 0; i < entries; i += slots) weights[i] = AssetFormat::SkinnedMeshWire::WeightScale;
        // Only the last vertex uses both joints. Offsetting just one array must fail validation.
        jointIndices[entries - slots + 1U] = 1U;
        weights[entries - slots] = 40000U;
        weights[entries - slots + 1U] = 25535U;
        return AssetFormat::writeSkinnedMeshPayloadBytes({.joints = joints, .inverseBindMatrices = inverseBind,
            .submeshes = submeshes, .vertices = vertices, .jointIndices = jointIndices,
            .jointWeights = weights, .indices = indices});
    };
    auto payload = makePayload();
    if (!payload) return Core::failure(std::move(payload.error()));

    // Corrupt the typed data before computing either digest.
    const auto indexStart = payload->size() - indices.size() * sizeof(Core::u32);
    const auto influenceBytes = skinned ? entries * sizeof(Core::u16) : 0U;
    const auto vertexEnd = indexStart - 2U * influenceBytes;
    if (fault == MeshFault::NonFinite) putU32(*payload, vertexEnd - sizeof(float), 0x7FC0'0000U);
    if (fault == MeshFault::Handedness) putU32(*payload, vertexEnd - 3U * sizeof(float), 0U);
    if (fault == MeshFault::Joint) putU16(*payload, indexStart - influenceBytes - sizeof(Core::u16), 2U);
    if (fault == MeshFault::Weight) putU16(*payload, indexStart - sizeof(Core::u16), 1U);
    if (fault == MeshFault::Index) putU32(*payload, payload->size() - sizeof(Core::u32), MeshVertexCount);
    const auto version = skinned ? AssetFormat::SkinnedMeshWire::SchemaVersion : AssetFormat::StaticMeshWire::SchemaVersion;
    return AssetFormat::writeCookedAssetBytes({.assetKind = kind, .assetTypeVersion = version,
                                               .assetId = id, .payload = *payload});
}

void expectInterruptedMeshRetry(AssetFormat::AssetKind kind, std::span<const MeshScan> stages)
{
    TrackingMemoryResource memory;
    const auto id = TestSupport::assetId(1U);
    const bool skinned = kind == AssetFormat::AssetKind::SkinnedMesh;
    auto mesh = makeMultiBlockMesh(id, kind);
    ASSERT_TRUE(mesh);
    const auto package = TestSupport::writeCookedPackage(
        skinned ? "tina_cancelled_catalog_skin" : "tina_cancelled_catalog_mesh",
        {{.assetId = id, .assetKind = kind, .cookedBytes = std::move(*mesh)}});
    const auto root = toUtf8(package.root);
    {
        auto catalog = openCatalogPackage(root, {.manifest = {.catalog = {.memoryResource = &memory}}});
        ASSERT_TRUE(catalog);
        const auto before = catalog->packageReader().statistics();
        auto system = AssetSystem::Create({.memoryResource = &memory, .requireTypedPayloads = true});
        ASSERT_TRUE(system);
        CatalogPackageValidationConfig config{.file = {.memoryResource = &memory}, .verifyTypedPayload = true};
        std::vector<std::string> expected(3U, "cookedHash");
        for (const auto& stage : stages)
        {
            SCOPED_TRACE(stage.phase);
            expected.insert(expected.end(), stage.blocks, std::string(stage.phase));
            Core::CancellationSignal signal;
            auto check = Detail::importValidationCheckpoint(Core::CancellationToken{signal});
            Core::usize chunks = 0;
            auto stopped = Detail::CatalogPackageValidator::validate(*catalog, config, [&](std::string_view phase) {
                if (phase == stage.phase && ++chunks == 2U) signal.requestCancellation();
                return check(phase);
            });
            ASSERT_FALSE(stopped);
            EXPECT_EQ(stopped.error().code, AssetErrorCode::SourceImportCancelled);
            ASSERT_FALSE(stopped.error().context.empty());
            EXPECT_EQ(stopped.error().context.front().detail, stage.phase);
            EXPECT_EQ(stopped.error().context.back().detail, skinned ? "typedSkinnedMesh" : "typedStaticMesh");
            EXPECT_FALSE(system->bindCatalog(root, std::move(*catalog)));
            ASSERT_TRUE(*catalog);
        }

        std::vector<std::string> scans;
        ASSERT_TRUE(Detail::CatalogPackageValidator::validate(*catalog, config, [&](std::string_view phase) {
            if (phase == "cookedHash" || phase.starts_with("mesh")) scans.emplace_back(phase);
            return Core::success();
        }));
        EXPECT_EQ(scans, expected);
        const auto after = catalog->packageReader().statistics();
        EXPECT_EQ(after.payloadValidationPasses, before.payloadValidationPasses + 1U);
        EXPECT_EQ(after.payloadValidationCacheHits, before.payloadValidationCacheHits + stages.size());
        EXPECT_EQ(after.payloadValidationFailures, before.payloadValidationFailures);
        EXPECT_TRUE(system->bindCatalog(root, std::move(*catalog)));
    }
    TestSupport::removePackage(package);
    EXPECT_EQ(memory.outstandingAllocations(), 0U);
}

TEST(CatalogPackageValidationTests, InterruptedStaticMeshScansRequireFullTypedRetryOnSameMapping)
{
    expectInterruptedMeshRetry(AssetFormat::AssetKind::StaticMesh, StaticScans);
}

TEST(CatalogPackageValidationTests, InterruptedSkinnedMeshScansRequireFullTypedRetryOnSameMapping)
{
    expectInterruptedMeshRetry(AssetFormat::AssetKind::SkinnedMesh, SkinnedScans);
}

void expectCancelledMeshOpen(AssetFormat::AssetKind kind, std::span<const MeshScan> cases)
{
    TrackingMemoryResource memory;
    const auto id = TestSupport::assetId(1U);
    const bool skinned = kind == AssetFormat::AssetKind::SkinnedMesh;
    CatalogPackageOpenConfig config{.manifest = {.catalog = {.memoryResource = &memory}},
        .objectValidation = CatalogObjectValidation::OnOpen, .validation = {.verifyTypedPayload = true}};
    for (const auto& stage : cases)
    {
        SCOPED_TRACE(stage.phase);
        SCOPED_TRACE(static_cast<int>(stage.fault));
        auto mesh = makeMultiBlockMesh(id, kind, stage.fault);
        ASSERT_TRUE(mesh);
        const auto package = TestSupport::writeCookedPackage(
            skinned ? "tina_cancelled_skin_open" : "tina_cancelled_mesh_open",
            {{.assetId = id, .assetKind = kind, .cookedBytes = std::move(*mesh)}});
        const auto root = toUtf8(package.root);
        Core::CancellationSignal signal;
        auto check = Detail::importValidationCheckpoint(Core::CancellationToken{signal});
        Core::usize chunks = 0;
        auto stopped = Detail::CatalogPackageValidator::open(root, config, [&](std::string_view phase) {
            if (phase == stage.phase && ++chunks == stage.blocks) signal.requestCancellation();
            return check(phase);
        });
        ASSERT_FALSE(stopped);
        EXPECT_EQ(stopped.error().code, AssetErrorCode::SourceImportCancelled);
        ASSERT_FALSE(stopped.error().context.empty());
        EXPECT_EQ(stopped.error().context.front().detail, stage.phase);
        chunks = 0;
        auto retry = Detail::CatalogPackageValidator::open(root, config, [&](std::string_view phase) {
            if (phase == stage.phase) ++chunks;
            return Core::success();
        });
        ASSERT_FALSE(retry);
        EXPECT_EQ(chunks, stage.blocks);
        EXPECT_EQ(retry.error().code, AssetFormat::AssetFormatErrorCode::InvalidLayout);
        if (stage.fault == MeshFault::Joint)
        {
            EXPECT_EQ(retry.error().message, "skinned mesh joint index out of range");
        }
        if (stage.fault == MeshFault::Weight)
        {
            EXPECT_EQ(retry.error().message, "skinned mesh vertex weights must sum to 65535");
        }
        EXPECT_TRUE(std::ranges::any_of(retry.error().context, [skinned](const auto& context) {
            return context.operation == "validateCatalogPackage" &&
                   context.detail == (skinned ? "typedSkinnedMesh" : "typedStaticMesh");
        }));
        TestSupport::removePackage(package);
        EXPECT_EQ(memory.outstandingAllocations(), 0U);
    }
}

TEST(CatalogPackageValidationTests, CancelledStaticMeshOpenStopsBeforeInvalidTailsAndRetryRejectsThem)
{
    expectCancelledMeshOpen(AssetFormat::AssetKind::StaticMesh, StaticScans);
}

TEST(CatalogPackageValidationTests, CancelledSkinnedMeshOpenStopsBeforeInvalidTailsAndRetryRejectsThem)
{
    constexpr std::array cases{VertexScan, TangentScan, JointScan, WeightScan, IndexScan};
    expectCancelledMeshOpen(AssetFormat::AssetKind::SkinnedMesh, cases);
}

enum class AnimationFault { None, Event, Order, KeyRange, ValueRange, KeyCount, Time, Quaternion };

Core::Result<Bytes> makeAnimationClip(Core::AssetId id, AnimationFault fault = AnimationFault::None)
{
    namespace Wire = AssetFormat::AnimationClip3DWire;
    constexpr std::array times{0.0F, 1.0F};
    constexpr std::array values{0.0F, 1.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 1.0F};
    const std::array tracks{
        AssetFormat::AnimationTrackDesc{.jointIndex = 0, .channel = AssetFormat::AnimationChannel::Rotation,
                                        .times = times, .values = values},
        AssetFormat::AnimationTrackDesc{.jointIndex = 1, .channel = AssetFormat::AnimationChannel::Rotation,
                                        .times = times, .values = values}};
    std::vector<AssetFormat::AnimationEvent3D> events(1025U);
    for (Core::u32 i = 0; i < events.size(); ++i) events[i] = {0.5F, i + 1U};
    auto payload = AssetFormat::writeAnimationClip3DPayloadBytes({.jointCount = 2, .durationSeconds = 1.0F,
        .tracks = tracks, .skeletonSignature = TestSupport::defaultPayloadHash(), .events = events});
    if (!payload) return Core::failure(std::move(payload.error()));

    // Keep both digests valid. Only the second event block or second track contains the error.
    constexpr auto lastTrack = Wire::HeaderBytes + Wire::TrackBytes;
    constexpr auto timesEnd = lastTrack + Wire::TrackBytes + 2U * times.size() * sizeof(float);
    const auto valuesEnd = payload->size() - events.size() * Wire::EventBytes;
    if (fault == AnimationFault::Event) putU32(*payload, payload->size() - sizeof(Core::u32), 0U);
    if (fault == AnimationFault::Order) putU16(*payload, lastTrack, 0U);
    if (fault == AnimationFault::KeyCount) putU16(*payload, lastTrack + 4U, 3U);
    if (fault == AnimationFault::KeyRange) putU32(*payload, lastTrack + 8U, 0U);
    if (fault == AnimationFault::ValueRange) putU32(*payload, lastTrack + 12U, 0U);
    if (fault == AnimationFault::Time) putU32(*payload, timesEnd - sizeof(float), 0U);
    if (fault == AnimationFault::Quaternion) putU32(*payload, valuesEnd - sizeof(float), 0U);
    return AssetFormat::writeCookedAssetBytes({.assetKind = AssetFormat::AssetKind::AnimationClip3D,
        .assetTypeVersion = Wire::SchemaVersion, .assetId = id, .payload = *payload});
}

TEST(CatalogPackageValidationTests, InterruptedAnimationScansRequireFullTypedRetryOnSameMapping)
{
    TrackingMemoryResource memory;
    const auto id = TestSupport::assetId(1U);
    auto clip = makeAnimationClip(id);
    ASSERT_TRUE(clip);
    const auto package = TestSupport::writeCookedPackage("tina_cancelled_catalog_animation",
        {{.assetId = id, .assetKind = AssetFormat::AssetKind::AnimationClip3D, .cookedBytes = std::move(*clip)}});
    const auto root = toUtf8(package.root);
    {
        auto catalog = openCatalogPackage(root, {.manifest = {.catalog = {.memoryResource = &memory}}});
        ASSERT_TRUE(catalog);
        const auto before = catalog->packageReader().statistics();
        auto system = AssetSystem::Create({.memoryResource = &memory, .requireTypedPayloads = true});
        ASSERT_TRUE(system);
        CatalogPackageValidationConfig config{.file = {.memoryResource = &memory}, .verifyTypedPayload = true};
        for (std::string_view stage : {"animationEvents", "animationTrack"})
        {
            SCOPED_TRACE(stage);
            Core::CancellationSignal signal;
            auto check = Detail::importValidationCheckpoint(Core::CancellationToken{signal});
            Core::usize blocks = 0;
            auto stopped = Detail::CatalogPackageValidator::validate(*catalog, config, [&](std::string_view phase) {
                if (phase == stage && ++blocks == 2U) signal.requestCancellation();
                return check(phase);
            });
            ASSERT_FALSE(stopped);
            EXPECT_EQ(stopped.error().code, AssetErrorCode::SourceImportCancelled);
            ASSERT_FALSE(stopped.error().context.empty());
            EXPECT_EQ(stopped.error().context.front().detail, stage);
            EXPECT_EQ(stopped.error().context.back().detail, "typedAnimationClip3D");
            EXPECT_FALSE(system->bindCatalog(root, std::move(*catalog)));
            ASSERT_TRUE(*catalog);
        }

        std::vector<std::string> scans;
        ASSERT_TRUE(Detail::CatalogPackageValidator::validate(*catalog, config, [&](std::string_view phase) {
            if (phase == "cookedHash" || phase.starts_with("animation")) scans.emplace_back(phase);
            return Core::success();
        }));
        const std::vector<std::string> expected{"cookedHash", "animationEvents", "animationEvents",
                                                 "animationTrack", "animationTrack"};
        EXPECT_EQ(scans, expected);
        const auto after = catalog->packageReader().statistics();
        EXPECT_EQ(after.payloadValidationPasses, before.payloadValidationPasses + 1U);
        EXPECT_EQ(after.payloadValidationCacheHits, before.payloadValidationCacheHits + 2U);
        EXPECT_EQ(after.payloadValidationFailures, before.payloadValidationFailures);
        EXPECT_TRUE(system->bindCatalog(root, std::move(*catalog)));
    }
    TestSupport::removePackage(package);
    EXPECT_EQ(memory.outstandingAllocations(), 0U);
}

TEST(CatalogPackageValidationTests, CancelledAnimationOpenStopsBeforeInvalidTailsAndRetryRejectsThem)
{
    TrackingMemoryResource memory;
    const auto id = TestSupport::assetId(1U);
    CatalogPackageOpenConfig config{.manifest = {.catalog = {.memoryResource = &memory}},
        .objectValidation = CatalogObjectValidation::OnOpen, .validation = {.verifyTypedPayload = true}};
    for (const auto fault : {AnimationFault::Event, AnimationFault::Order, AnimationFault::KeyRange,
                             AnimationFault::ValueRange, AnimationFault::KeyCount, AnimationFault::Time,
                             AnimationFault::Quaternion})
    {
        SCOPED_TRACE(static_cast<int>(fault));
        auto clip = makeAnimationClip(id, fault);
        ASSERT_TRUE(clip);
        const auto package = TestSupport::writeCookedPackage("tina_cancelled_animation_open",
            {{.assetId = id, .assetKind = AssetFormat::AssetKind::AnimationClip3D, .cookedBytes = std::move(*clip)}});
        const auto root = toUtf8(package.root);
        const std::string_view stage = fault == AnimationFault::Event ? "animationEvents" : "animationTrack";
        Core::CancellationSignal signal;
        auto check = Detail::importValidationCheckpoint(Core::CancellationToken{signal});
        Core::usize blocks = 0;
        auto stopped = Detail::CatalogPackageValidator::open(root, config, [&](std::string_view phase) {
            if (phase == stage && ++blocks == 2U) signal.requestCancellation();
            return check(phase);
        });
        ASSERT_FALSE(stopped);
        EXPECT_EQ(stopped.error().code, AssetErrorCode::SourceImportCancelled);
        ASSERT_FALSE(stopped.error().context.empty());
        EXPECT_EQ(stopped.error().context.front().detail, stage);
        blocks = 0;
        auto retry = Detail::CatalogPackageValidator::open(root, config, [&](std::string_view phase) {
            if (phase == stage) ++blocks;
            return Core::success();
        });
        ASSERT_FALSE(retry);
        EXPECT_EQ(blocks, 2U);
        EXPECT_EQ(retry.error().code, AssetFormat::AssetFormatErrorCode::InvalidLayout);
        EXPECT_TRUE(std::ranges::any_of(retry.error().context, [](const auto& context) {
            return context.operation == "validateCatalogPackage" && context.detail == "typedAnimationClip3D";
        }));
        TestSupport::removePackage(package);
        EXPECT_EQ(memory.outstandingAllocations(), 0U);
    }
}

TEST(CatalogPackageValidationTests, CancelledEmptyBaselineDoesNotUpgradeContentValidation)
{
    TrackingMemoryResource memory;
    const auto package = TestSupport::writeCookedPackage("tina_cancelled_empty_validation", {});
    const auto root = toUtf8(package.root);
    {
        auto system = AssetSystem::Create({.memoryResource = &memory});
        ASSERT_TRUE(system);
        ASSERT_TRUE(system->openAndBindCatalog(root));
        auto catalog = openCatalogPackage(root, {.manifest = {.catalog = {.memoryResource = &memory}}});
        ASSERT_TRUE(catalog);
        ASSERT_EQ(catalog->entryCount(), 0U);
        CatalogPackageValidationConfig config{.file = {.memoryResource = &memory}};
        Core::CancellationSignal signal;
        signal.requestCancellation();
        auto cancelled = Detail::CatalogPackageValidator::validate(*catalog, config,
            Detail::importValidationCheckpoint(Core::CancellationToken{signal}));
        ASSERT_FALSE(cancelled);
        EXPECT_EQ(cancelled.error().code, AssetErrorCode::SourceImportCancelled);
        auto rejected = system->reloadPreparedCatalog(root, std::move(*catalog));
        ASSERT_FALSE(rejected);
        EXPECT_EQ(rejected.error().code, AssetErrorCode::InvalidCatalogConfig);
        ASSERT_TRUE(*catalog);
        ASSERT_TRUE(validateCatalogPackage(*catalog, config));
        ASSERT_TRUE(system->reloadPreparedCatalog(root, std::move(*catalog)));
    }
    TestSupport::removePackage(package);
    EXPECT_EQ(memory.outstandingAllocations(), 0U);
}

TEST(CatalogPackageValidationTests, MetadataOnlyAcceptsButFullValidationRejectsSameSizeCorruption)
{
    TrackingMemoryResource resource;
    constexpr Core::u8 Seed = 0x24U;
    constexpr std::array<std::byte, 4> Payload{std::byte{0x10}, std::byte{0x20}, std::byte{0x30}, std::byte{0x40}};
    const auto digest = Core::digestContentHashV1(Payload);
    ASSERT_TRUE(digest.has_value());

    auto cooked = makeCookedSprite(Seed);
    cooked.back() ^= std::byte{0x01};
    const auto catalogRoot = std::filesystem::temp_directory_path() / "tina_package_content";
    resetDirectory(catalogRoot);

    auto catalog = makeSingleSpriteCatalog(catalogRoot, cooked, Seed, cooked.size(), *digest, resource);
    ASSERT_TRUE(catalog.has_value());

    const auto metadataOnly = validateCatalogPackage(*catalog, CatalogPackageValidationConfig{.verifyContent = false});
    ASSERT_TRUE(metadataOnly.has_value()) << metadataOnly.error().message;

    CatalogPackageValidationConfig fullValidation{
        .file = CookedAssetFileLoadConfig{.verifyContentHash = false, .memoryResource = &resource},
        .verifyContent = true,
    };
    const auto full = validateCatalogPackage(*catalog, fullValidation);
    ASSERT_FALSE(full.has_value());
    EXPECT_EQ(full.error().code, AssetFormat::AssetFormatErrorCode::ContentHashMismatch);

    catalog = CatalogSnapshot{};
    std::error_code errorCode;
    std::filesystem::remove_all(catalogRoot, errorCode);
    EXPECT_EQ(resource.outstandingAllocations(), 0U);
}

TEST(CatalogPackageValidationTests, TypedValidationRejectsMalformedShaderAndLocalizationWithValidHashes)
{
    TrackingMemoryResource resource;
    for (const auto kind : {AssetFormat::AssetKind::Shader, AssetFormat::AssetKind::LocalizationTable})
    {
        const bool shader = kind == AssetFormat::AssetKind::Shader;
        const auto id = TestSupport::assetId(31U);
        const auto payload = TestSupport::defaultPayload();
        auto cooked = AssetFormat::writeCookedAssetBytes({
            .assetKind = kind,
            .assetTypeVersion = shader ? AssetFormat::ShaderWire::SchemaVersion
                                       : AssetFormat::LocalizationTableWire::SchemaVersion,
            .assetId = id, .payload = payload,
        });
        ASSERT_TRUE(cooked);
        const auto package = TestSupport::writeCookedPackage(
            shader ? "tina_bad_shader_typed" : "tina_bad_localization_typed",
            {{.assetId = id, .assetKind = kind, .cookedBytes = std::move(*cooked)}});
        auto catalog = openCatalogPackage(toUtf8(package.root), {
            .manifest = {.catalog = {.memoryResource = &resource}},
            .objectValidation = CatalogObjectValidation::OnDemand,
        });
        ASSERT_TRUE(catalog);
        CatalogPackageValidationConfig config{.file = {.memoryResource = &resource}};
        ASSERT_TRUE(validateCatalogPackage(*catalog, config));
        config.verifyTypedPayload = true;
        auto status = validateCatalogPackage(*catalog, config);
        ASSERT_FALSE(status);
        const auto phase = shader ? "typedShader" : "typedLocalizationTable";
        EXPECT_TRUE(std::ranges::any_of(status.error().context, [phase](const auto& context) {
            return context.operation == "validateCatalogPackage" && context.detail == phase;
        }));
        TestSupport::removePackage(package);
    }
}

TEST(CatalogPackageValidationTests, TypedValidationRejectsSelfConsistentMalformedTileMapChunk)
{
    TrackingMemoryResource resource;
    constexpr Core::u8 ChunkSeed = 0x26U;
    constexpr Core::u8 ParentSeed = 0x27U;
    const auto chunkAssetId = Core::AssetId::fromBytes(idBytes(ChunkSeed));
    const auto parentAssetId = Core::AssetId::fromBytes(idBytes(ParentSeed));
    ASSERT_TRUE(chunkAssetId.has_value());
    ASSERT_TRUE(parentAssetId.has_value());

    constexpr std::array<Core::u16, 1> Cells{1U};
    auto payload = AssetFormat::writeTileMapChunkPayloadBytes(AssetFormat::TileMapChunkPayloadDesc{
        .parentTileMapId = *parentAssetId,
        .layerId = 10U,
        .chunkX = 0U,
        .chunkY = 0U,
        .widthCells = 1U,
        .heightCells = 1U,
        .cells = Cells,
    });
    ASSERT_TRUE(payload.has_value()) << (payload ? "" : payload.error().message);
    ASSERT_EQ(payload->size(), AssetFormat::TileMapChunkWire::HeaderBytes + sizeof(Core::u16));

    // Keep the generic cooked file valid while violating the typed chunk schema.
    // Offset 44 is the reserved u32 in TileMapChunk payload v1.
    putU32(*payload, 44U, 1U);
    const auto digest = Core::digestContentHashV1(*payload);
    ASSERT_TRUE(digest.has_value());

    auto cooked = AssetFormat::writeCookedAssetBytes(AssetFormat::CookedAssetWriteDesc{
        .assetKind = AssetFormat::AssetKind::TileMapChunk,
        .assetTypeVersion = AssetFormat::TileMapChunkWire::SchemaVersion,
        .targetPlatform = AssetFormat::TargetPlatform::WindowsX64,
        .assetId = *chunkAssetId,
        .payload = *payload,
    });
    ASSERT_TRUE(cooked.has_value()) << (cooked ? "" : cooked.error().message);

    const std::array<AssetFormat::CookedManifestWriteEntry, 1> entries{{
        AssetFormat::CookedManifestWriteEntry{
            .assetId = *chunkAssetId,
            .contentHash = *digest,
            .assetKind = AssetFormat::AssetKind::TileMapChunk,
            .assetTypeVersion = AssetFormat::TileMapChunkWire::SchemaVersion,
            .cookedFileBytes = cooked->size(),
        },
    }};
    auto manifestBytes = AssetFormat::writeCookedManifestBytes(
        AssetFormat::CookedManifestWriteDesc{.entries = entries});
    ASSERT_TRUE(manifestBytes.has_value()) << (manifestBytes ? "" : manifestBytes.error().message);
    const auto catalogRoot = std::filesystem::temp_directory_path() / "tina_package_typed_tilemap_chunk";
    resetDirectory(catalogRoot);
    const std::array objects{CatalogPackageObjectBlob{AssetFormat::AssetKind::TileMapChunk, *chunkAssetId, *cooked}};
    ASSERT_TRUE(TestSupport::writePackage(catalogRoot, *manifestBytes, objects));
    auto catalog = openCatalogPackage(toUtf8(catalogRoot), CatalogPackageOpenConfig{
        .manifest = {.catalog = {.memoryResource = &resource}}, .objectValidation = Tina::Asset::CatalogObjectValidation::OnDemand});
    ASSERT_TRUE(catalog.has_value()) << (catalog ? "" : catalog.error().message);

    CatalogPackageValidationConfig config{
        .file = CookedAssetFileLoadConfig{.memoryResource = &resource},
        .verifyContent = true,
        .verifyTypedPayload = false,
    };
    const auto raw = validateCatalogPackage(*catalog, config);
    ASSERT_TRUE(raw.has_value()) << (raw ? "" : raw.error().message);

    config.verifyTypedPayload = true;
    const auto typed = validateCatalogPackage(*catalog, config);
    ASSERT_FALSE(typed.has_value());
    EXPECT_EQ(typed.error().code, AssetFormat::AssetFormatErrorCode::UnsupportedValue);
    const auto phaseContext = std::find_if(typed.error().context.begin(), typed.error().context.end(),
                                           [](const Core::ErrorContext& context) {
                                               return context.operation == "validateCatalogPackage";
                                           });
    ASSERT_NE(phaseContext, typed.error().context.end());
    EXPECT_EQ(phaseContext->detail, "typedTileMapChunk");

    {
        auto system = AssetSystem::Create(AssetSystemConfig{
            .initialAssetReserve = 4,
            .memoryResource = &resource,
            .requireTypedPayloads = true,
        });
        ASSERT_TRUE(system.has_value()) << (system ? "" : system.error().message);
        const auto bound = system->openAndBindCatalog(toUtf8(catalogRoot));
        ASSERT_FALSE(bound.has_value());
        EXPECT_EQ(bound.error().code, AssetFormat::AssetFormatErrorCode::UnsupportedValue);
        const auto requiredTypedContext =
            std::find_if(bound.error().context.begin(), bound.error().context.end(),
                         [](const Core::ErrorContext& context) {
                             return context.operation == "validateCatalogPackage";
                         });
        ASSERT_NE(requiredTypedContext, bound.error().context.end());
        EXPECT_EQ(requiredTypedContext->detail, "typedTileMapChunk");
    }

    catalog = CatalogSnapshot{};
    std::error_code errorCode;
    std::filesystem::remove_all(catalogRoot, errorCode);
    EXPECT_EQ(resource.outstandingAllocations(), 0U);
}

TEST(CatalogPackageValidationTests, RejectsInvalidUtf8CatalogRootBeforeFilesystemAccess)
{
    TrackingMemoryResource resource;
    const std::string invalidUtf8Root{static_cast<char>(0xC3), '('};
    const auto status = openCatalogPackage(invalidUtf8Root, CatalogPackageOpenConfig{
        .manifest = {.catalog = {.memoryResource = &resource}}});
    ASSERT_FALSE(status.has_value());
    EXPECT_EQ(status.error().code, AssetErrorCode::InvalidCatalogConfig);

    EXPECT_EQ(resource.outstandingAllocations(), 0U);
}

} // namespace
} // namespace Tina::Asset
