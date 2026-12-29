#include <tina/asset_format/AssetFormat.hpp>
#include <tina/core/base/Types.hpp>
#include <tina/asset_format/AssetFormatErrors.hpp>
#include <tina/core/hash/ContentHashDigest.hpp>

#include "CookedAssetVerification.hpp"
#include "CookedAssetWriter.hpp"

#include <algorithm>
#include <limits>
#include <utility>

namespace Tina::AssetFormat {
namespace {

using Core::u16;
using Core::u32;
using Core::u64;
using Core::u8;
using Core::usize;

[[nodiscard]] bool matchesMagic(std::span<const std::byte> bytes, const std::array<std::byte, 8>& magic) noexcept
{
    return bytes.size() >= magic.size() && std::equal(magic.begin(), magic.end(), bytes.begin());
}

[[nodiscard]] u8 readU8(std::span<const std::byte> bytes, usize offset) noexcept
{
    return std::to_integer<u8>(bytes[offset]);
}

[[nodiscard]] u16 readU16(std::span<const std::byte> bytes, usize offset) noexcept
{
    return static_cast<u16>(readU8(bytes, offset)) |
           static_cast<u16>(static_cast<u16>(readU8(bytes, offset + 1U)) << 8U);
}

[[nodiscard]] u32 readU32(std::span<const std::byte> bytes, usize offset) noexcept
{
    u32 value = 0;
    for (usize index = 0; index < 4U; ++index)
    {
        value |= static_cast<u32>(readU8(bytes, offset + index)) << (index * 8U);
    }
    return value;
}

[[nodiscard]] u64 readU64(std::span<const std::byte> bytes, usize offset) noexcept
{
    u64 value = 0;
    for (usize index = 0; index < 8U; ++index)
    {
        value |= static_cast<u64>(readU8(bytes, offset + index)) << (index * 8U);
    }
    return value;
}

template <typename Bytes> [[nodiscard]] Bytes readFixedBytes(std::span<const std::byte> bytes, usize offset) noexcept
{
    Bytes result{};
    std::copy_n(bytes.begin() + static_cast<Tina::Core::isize>(offset), result.size(), result.begin());
    return result;
}

[[nodiscard]] bool checkedAdd(u64 left, u64 right, u64& result) noexcept
{
    if (right > (std::numeric_limits<u64>::max)() - left)
    {
        return false;
    }
    result = left + right;
    return true;
}

[[nodiscard]] bool checkedMultiply(u64 left, u64 right, u64& result) noexcept
{
    if (left != 0 && right > (std::numeric_limits<u64>::max)() / left)
    {
        return false;
    }
    result = left * right;
    return true;
}

[[nodiscard]] bool checkedAlignUp(u64 value, u32 alignment, u64& result) noexcept
{
    const auto mask = static_cast<u64>(alignment - 1U);
    u64 expanded = 0;
    if (!checkedAdd(value, mask, expanded))
    {
        return false;
    }
    result = expanded & ~mask;
    return true;
}

[[nodiscard]] constexpr bool isPowerOfTwo(u32 value) noexcept
{
    return value != 0 && (value & (value - 1U)) == 0;
}

[[nodiscard]] constexpr bool isKnownAssetKind(AssetKind kind) noexcept
{
    return kind >= AssetKind::Texture2D && kind <= AssetKind::Prefab2D;
}

[[nodiscard]] constexpr bool isKnownTargetPlatform(TargetPlatform platform) noexcept
{
    return platform >= TargetPlatform::Any && platform <= TargetPlatform::LinuxX64;
}

[[nodiscard]] constexpr bool isKnownHashAlgorithm(HashAlgorithm algorithm) noexcept
{
    return algorithm == HashAlgorithm::Xxh3_128V1;
}

[[nodiscard]] constexpr bool isKnownDependencyFlags(DependencyFlags flags) noexcept
{
    constexpr auto Required = static_cast<u16>(DependencyFlags::Required);
    constexpr auto Deferred = static_cast<u16>(DependencyFlags::Deferred);
    const auto value = static_cast<u16>(flags);
    return (value & Required) != 0U && (value & ~(Required | Deferred)) == 0U;
}

[[nodiscard]] bool isZeroPadding(std::span<const std::byte> bytes, u64 begin, u64 end) noexcept
{
    for (u64 offset = begin; offset < end; ++offset)
    {
        if (bytes[static_cast<usize>(offset)] != std::byte{0})
        {
            return false;
        }
    }
    return true;
}

[[nodiscard]] std::optional<Core::AssetId> readAssetId(std::span<const std::byte> bytes, usize offset) noexcept
{
    return Core::AssetId::fromBytes(readFixedBytes<Core::AssetId::Bytes>(bytes, offset));
}

[[nodiscard]] std::optional<Core::ContentHash> readContentHash(std::span<const std::byte> bytes, usize offset) noexcept
{
    return Core::ContentHash::fromBytes(readFixedBytes<Core::ContentHash::Bytes>(bytes, offset));
}

[[nodiscard]] std::optional<AssetDependency> decodeDependency(std::span<const std::byte> bytes, usize offset) noexcept
{
    const auto assetId = readAssetId(bytes, offset);
    if (!assetId)
    {
        return std::nullopt;
    }
    return AssetDependency{
        .assetId = *assetId,
        .expectedKind = static_cast<AssetKind>(readU16(bytes, offset + 16U)),
        .flags = static_cast<DependencyFlags>(readU16(bytes, offset + 18U)),
    };
}

[[nodiscard]] std::optional<CookedManifestEntry> decodeManifestEntry(std::span<const std::byte> bytes,
                                                                     usize offset) noexcept
{
    const auto assetId = readAssetId(bytes, offset);
    const auto contentHash = readContentHash(bytes, offset + 16U);
    if (!assetId || !contentHash)
    {
        return std::nullopt;
    }
    return CookedManifestEntry{
        .assetId = *assetId,
        .contentHash = *contentHash,
        .assetKind = static_cast<AssetKind>(readU16(bytes, offset + 32U)),
        .assetTypeVersion = readU16(bytes, offset + 34U),
        .dependencyFirst = readU32(bytes, offset + 40U),
        .dependencyCount = readU32(bytes, offset + 44U),
        .cookedFileBytes = readU64(bytes, offset + 48U),
    };
}

[[nodiscard]] usize manifestEntryOffset(const CookedManifestHeader& header, u32 index) noexcept
{
    return static_cast<usize>(header.entriesOffset) + static_cast<usize>(index) * Wire::ManifestEntryBytes;
}

[[nodiscard]] usize manifestDependencyOffset(const CookedManifestHeader& header, u32 index) noexcept
{
    return static_cast<usize>(header.dependenciesOffset) + static_cast<usize>(index) * Wire::DependencyEntryBytes;
}

[[nodiscard]] std::optional<CookedManifestEntry>
findManifestEntry(std::span<const std::byte> bytes, const CookedManifestHeader& header, Core::AssetId assetId) noexcept
{
    u32 begin = 0;
    u32 end = header.entryCount;
    while (begin < end)
    {
        const auto middle = begin + (end - begin) / 2U;
        const auto candidate = decodeManifestEntry(bytes, manifestEntryOffset(header, middle));
        if (!candidate)
        {
            return std::nullopt;
        }
        if (candidate->assetId < assetId)
        {
            begin = middle + 1U;
        } else
        {
            end = middle;
        }
    }
    if (begin >= header.entryCount)
    {
        return std::nullopt;
    }
    const auto candidate = decodeManifestEntry(bytes, manifestEntryOffset(header, begin));
    if (!candidate || candidate->assetId != assetId)
    {
        return std::nullopt;
    }
    return candidate;
}

[[nodiscard]] bool validCookedLimits(const CookedAssetLimits& limits) noexcept
{
    return limits.maxFileBytes > 0 && limits.maxFileBytes <= Wire::MaxCookedFileBytes && limits.maxPayloadBytes > 0 &&
           limits.maxPayloadBytes <= Wire::MaxPayloadBytes && limits.maxDependencies <= Wire::MaxDependenciesPerAsset &&
           isPowerOfTwo(limits.maxPayloadAlignment) && limits.maxPayloadAlignment <= Wire::MaxPayloadAlignment;
}

[[nodiscard]] bool validManifestLimits(const CookedManifestLimits& limits) noexcept
{
    return limits.maxFileBytes > 0 && limits.maxFileBytes <= Wire::MaxManifestFileBytes &&
           limits.maxEntries <= Wire::MaxManifestEntries && limits.maxDependencies <= Wire::MaxManifestDependencies &&
           limits.maxDependenciesPerAsset <= Wire::MaxDependenciesPerAsset && limits.maxCookedAssetBytes > 0 &&
           limits.maxCookedAssetBytes <= Wire::MaxCookedFileBytes;
}

} // namespace

std::optional<AssetDependency> CookedAssetView::dependency(u32 index) const noexcept
{
    if (index >= m_header.dependencyCount)
    {
        return std::nullopt;
    }
    const auto offset =
        static_cast<usize>(m_header.dependencyOffset) + static_cast<usize>(index) * Wire::DependencyEntryBytes;
    return decodeDependency(m_bytes, offset);
}

std::span<const std::byte> CookedAssetView::payload() const noexcept
{
    if (m_bytes.empty())
    {
        return {};
    }
    return m_bytes.subspan(static_cast<usize>(m_header.payloadOffset), static_cast<usize>(m_header.payloadBytes));
}

std::optional<CookedManifestEntry> CookedManifestView::entry(u32 index) const noexcept
{
    if (index >= m_header.entryCount)
    {
        return std::nullopt;
    }
    return decodeManifestEntry(m_bytes, manifestEntryOffset(m_header, index));
}

std::optional<AssetDependency> CookedManifestView::dependency(u32 index) const noexcept
{
    if (index >= m_header.dependencyCount)
    {
        return std::nullopt;
    }
    return decodeDependency(m_bytes, manifestDependencyOffset(m_header, index));
}

std::optional<AssetDependency> CookedManifestView::dependencyForEntry(u32 entryIndex,
                                                                      u32 dependencyIndex) const noexcept
{
    const auto manifestEntry = entry(entryIndex);
    if (!manifestEntry || dependencyIndex >= manifestEntry->dependencyCount)
    {
        return std::nullopt;
    }
    return dependency(manifestEntry->dependencyFirst + dependencyIndex);
}

Core::Result<CookedAssetView> parseCookedAssetView(std::span<const std::byte> bytes, CookedAssetLimits limits)
{
    if (!validCookedLimits(limits))
    {
        return Core::failure(AssetFormatErrorCode::InvalidLimits, "invalid cooked asset limits");
    }
    if (bytes.size() < Wire::CookedAssetHeaderBytes)
    {
        return Core::failure(AssetFormatErrorCode::InvalidHeader, "cooked asset header is truncated");
    }
    if (bytes.size() > limits.maxFileBytes)
    {
        return Core::failure(AssetFormatErrorCode::SizeLimitExceeded, "cooked asset exceeds file limit");
    }
    if (!matchesMagic(bytes, Wire::CookedAssetMagic))
    {
        return Core::failure(AssetFormatErrorCode::InvalidMagic, "invalid cooked asset magic");
    }

    const auto schemaMajor = readU16(bytes, 8U);
    const auto schemaMinor = readU16(bytes, 10U);
    if (schemaMajor != Wire::SchemaMajor || schemaMinor != Wire::SchemaMinor)
    {
        return Core::failure(AssetFormatErrorCode::UnsupportedSchema, "unsupported cooked asset schema");
    }
    if (readU32(bytes, 12U) != Wire::CookedAssetHeaderBytes || readU32(bytes, 76U) != Wire::DependencyEntryBytes)
    {
        return Core::failure(AssetFormatErrorCode::InvalidHeader, "invalid cooked asset fixed field size");
    }

    CookedAssetHeader header{
        .schemaMajor = schemaMajor,
        .schemaMinor = schemaMinor,
        .assetKind = static_cast<AssetKind>(readU16(bytes, 16U)),
        .assetTypeVersion = readU16(bytes, 18U),
        .targetPlatform = static_cast<TargetPlatform>(readU16(bytes, 20U)),
        .hashAlgorithm = static_cast<HashAlgorithm>(readU8(bytes, 23U)),
        .assetId = {},
        .contentHash = {},
        .dependencyOffset = readU64(bytes, 64U),
        .dependencyCount = readU32(bytes, 72U),
        .payloadOffset = readU64(bytes, 80U),
        .payloadBytes = readU64(bytes, 88U),
        .payloadAlignment = readU32(bytes, 96U),
        .fileBytes = readU64(bytes, 104U),
    };

    if (readU8(bytes, 22U) != static_cast<u8>(EndianTag::Little) || !isKnownAssetKind(header.assetKind) ||
        !isKnownTargetPlatform(header.targetPlatform) || !isKnownHashAlgorithm(header.hashAlgorithm))
    {
        return Core::failure(AssetFormatErrorCode::UnsupportedValue, "unsupported cooked asset enum value");
    }
    if (header.assetTypeVersion == 0 || readU32(bytes, 24U) != 0 || readU32(bytes, 28U) != 0 ||
        readU32(bytes, 100U) != 0)
    {
        return Core::failure(AssetFormatErrorCode::InvalidHeader, "invalid cooked asset flags or reserved field");
    }

    const auto assetId = readAssetId(bytes, 32U);
    const auto contentHash = readContentHash(bytes, 48U);
    if (!assetId || !contentHash)
    {
        return Core::failure(AssetFormatErrorCode::InvalidIdentity, "cooked asset identity or hash is zero");
    }
    header.assetId = *assetId;
    header.contentHash = *contentHash;

    if (header.dependencyCount > limits.maxDependencies)
    {
        return Core::failure(AssetFormatErrorCode::SizeLimitExceeded, "cooked asset dependency limit exceeded");
    }
    if (!isPowerOfTwo(header.payloadAlignment) || header.payloadAlignment > limits.maxPayloadAlignment)
    {
        return Core::failure(AssetFormatErrorCode::InvalidLayout, "invalid cooked payload alignment");
    }
    if (header.payloadBytes == 0 || header.payloadBytes > limits.maxPayloadBytes)
    {
        return Core::failure(AssetFormatErrorCode::SizeLimitExceeded, "invalid cooked payload size");
    }

    u64 payloadEnd = 0;
    if (!checkedAdd(header.payloadOffset, header.payloadBytes, payloadEnd))
    {
        return Core::failure(AssetFormatErrorCode::ArithmeticOverflow, "cooked payload range overflow");
    }
    u64 dependencyBytes = 0;
    u64 dependencyEnd = 0;
    if (!checkedMultiply(header.dependencyCount, Wire::DependencyEntryBytes, dependencyBytes) ||
        !checkedAdd(header.dependencyOffset, dependencyBytes, dependencyEnd))
    {
        return Core::failure(AssetFormatErrorCode::ArithmeticOverflow, "cooked dependency range overflow");
    }
    u64 expectedPayloadOffset = 0;
    if (!checkedAlignUp(dependencyEnd, header.payloadAlignment, expectedPayloadOffset))
    {
        return Core::failure(AssetFormatErrorCode::ArithmeticOverflow, "cooked payload alignment overflow");
    }

    if (header.dependencyOffset != Wire::CookedAssetHeaderBytes || header.payloadOffset != expectedPayloadOffset ||
        header.fileBytes != bytes.size() || payloadEnd != header.fileBytes)
    {
        return Core::failure(AssetFormatErrorCode::InvalidLayout, "non-canonical cooked asset layout");
    }
    if (!isZeroPadding(bytes, dependencyEnd, header.payloadOffset))
    {
        return Core::failure(AssetFormatErrorCode::InvalidLayout, "cooked asset padding must be zero");
    }

    std::optional<Core::AssetId> previousDependency;
    for (u32 index = 0; index < header.dependencyCount; ++index)
    {
        const auto offset =
            static_cast<usize>(header.dependencyOffset) + static_cast<usize>(index) * Wire::DependencyEntryBytes;
        const auto dependency = decodeDependency(bytes, offset);
        if (!dependency)
        {
            return Core::failure(AssetFormatErrorCode::InvalidIdentity, "cooked dependency id is zero");
        }
        if (readU32(bytes, offset + 20U) != 0 || !isKnownAssetKind(dependency->expectedKind) ||
            !isKnownDependencyFlags(dependency->flags) || dependency->assetId == header.assetId ||
            (previousDependency && dependency->assetId <= *previousDependency))
        {
            return Core::failure(AssetFormatErrorCode::InvalidDependency, "invalid cooked dependency");
        }
        previousDependency = dependency->assetId;
    }

    return CookedAssetView(bytes, header);
}

Core::Result<CookedManifestView> parseCookedManifestView(std::span<const std::byte> bytes, CookedManifestLimits limits)
{
    if (!validManifestLimits(limits))
    {
        return Core::failure(AssetFormatErrorCode::InvalidLimits, "invalid cooked manifest limits");
    }
    if (bytes.size() < Wire::CookedManifestHeaderBytes)
    {
        return Core::failure(AssetFormatErrorCode::InvalidHeader, "cooked manifest header is truncated");
    }
    if (bytes.size() > limits.maxFileBytes)
    {
        return Core::failure(AssetFormatErrorCode::SizeLimitExceeded, "cooked manifest exceeds file limit");
    }
    if (!matchesMagic(bytes, Wire::CookedManifestMagic))
    {
        return Core::failure(AssetFormatErrorCode::InvalidMagic, "invalid cooked manifest magic");
    }

    const auto schemaMajor = readU16(bytes, 8U);
    const auto schemaMinor = readU16(bytes, 10U);
    if (schemaMajor != Wire::SchemaMajor || schemaMinor != Wire::SchemaMinor)
    {
        return Core::failure(AssetFormatErrorCode::UnsupportedSchema, "unsupported cooked manifest schema");
    }
    if (readU32(bytes, 12U) != Wire::CookedManifestHeaderBytes || readU32(bytes, 28U) != Wire::ManifestEntryBytes ||
        readU32(bytes, 36U) != Wire::DependencyEntryBytes)
    {
        return Core::failure(AssetFormatErrorCode::InvalidHeader, "invalid cooked manifest fixed field size");
    }

    CookedManifestHeader header{
        .schemaMajor = schemaMajor,
        .schemaMinor = schemaMinor,
        .targetPlatform = static_cast<TargetPlatform>(readU16(bytes, 16U)),
        .hashAlgorithm = static_cast<HashAlgorithm>(readU8(bytes, 19U)),
        .entryCount = readU32(bytes, 24U),
        .dependencyCount = readU32(bytes, 32U),
        .entriesOffset = readU64(bytes, 40U),
        .dependenciesOffset = readU64(bytes, 48U),
        .fileBytes = readU64(bytes, 56U),
    };

    if (readU8(bytes, 18U) != static_cast<u8>(EndianTag::Little) || !isKnownTargetPlatform(header.targetPlatform) ||
        !isKnownHashAlgorithm(header.hashAlgorithm))
    {
        return Core::failure(AssetFormatErrorCode::UnsupportedValue, "unsupported cooked manifest enum value");
    }
    if (readU32(bytes, 20U) != 0)
    {
        return Core::failure(AssetFormatErrorCode::InvalidHeader, "invalid cooked manifest flags");
    }
    if (header.entryCount > limits.maxEntries || header.dependencyCount > limits.maxDependencies)
    {
        return Core::failure(AssetFormatErrorCode::SizeLimitExceeded, "cooked manifest count limit exceeded");
    }

    u64 entryBytes = 0;
    u64 dependencyBytes = 0;
    u64 expectedDependenciesOffset = 0;
    u64 expectedFileBytes = 0;
    if (!checkedMultiply(header.entryCount, Wire::ManifestEntryBytes, entryBytes) ||
        !checkedMultiply(header.dependencyCount, Wire::DependencyEntryBytes, dependencyBytes) ||
        !checkedAdd(Wire::CookedManifestHeaderBytes, entryBytes, expectedDependenciesOffset) ||
        !checkedAdd(expectedDependenciesOffset, dependencyBytes, expectedFileBytes))
    {
        return Core::failure(AssetFormatErrorCode::ArithmeticOverflow, "cooked manifest layout overflow");
    }
    if (header.entriesOffset != Wire::CookedManifestHeaderBytes ||
        header.dependenciesOffset != expectedDependenciesOffset || header.fileBytes != expectedFileBytes ||
        header.fileBytes != bytes.size())
    {
        return Core::failure(AssetFormatErrorCode::InvalidLayout, "non-canonical cooked manifest layout");
    }

    std::optional<Core::AssetId> previousAssetId;
    u32 expectedDependencyFirst = 0;
    for (u32 index = 0; index < header.entryCount; ++index)
    {
        const auto offset = manifestEntryOffset(header, index);
        const auto manifestEntry = decodeManifestEntry(bytes, offset);
        if (!manifestEntry)
        {
            return Core::failure(AssetFormatErrorCode::InvalidIdentity, "manifest entry identity or hash is zero");
        }
        if (!isKnownAssetKind(manifestEntry->assetKind) || manifestEntry->assetTypeVersion == 0 ||
            readU32(bytes, offset + 36U) != 0)
        {
            return Core::failure(AssetFormatErrorCode::UnsupportedValue, "invalid manifest entry metadata");
        }
        if (manifestEntry->cookedFileBytes == 0 || manifestEntry->cookedFileBytes > limits.maxCookedAssetBytes ||
            manifestEntry->dependencyCount > limits.maxDependenciesPerAsset)
        {
            return Core::failure(AssetFormatErrorCode::SizeLimitExceeded, "manifest entry limit exceeded");
        }
        if (previousAssetId && manifestEntry->assetId <= *previousAssetId)
        {
            return Core::failure(AssetFormatErrorCode::InvalidIdentity, "manifest entries are not strictly sorted");
        }
        if (manifestEntry->dependencyFirst != expectedDependencyFirst ||
            manifestEntry->dependencyCount > header.dependencyCount - expectedDependencyFirst)
        {
            return Core::failure(AssetFormatErrorCode::InvalidDependency,
                                 "manifest dependency ranges are not contiguous");
        }
        expectedDependencyFirst += manifestEntry->dependencyCount;
        previousAssetId = manifestEntry->assetId;
    }
    if (expectedDependencyFirst != header.dependencyCount)
    {
        return Core::failure(AssetFormatErrorCode::InvalidDependency, "manifest dependency table is not fully covered");
    }

    for (u32 entryIndex = 0; entryIndex < header.entryCount; ++entryIndex)
    {
        const auto manifestEntry = *decodeManifestEntry(bytes, manifestEntryOffset(header, entryIndex));
        std::optional<Core::AssetId> previousDependency;
        for (u32 localIndex = 0; localIndex < manifestEntry.dependencyCount; ++localIndex)
        {
            const auto dependencyIndex = manifestEntry.dependencyFirst + localIndex;
            const auto offset = manifestDependencyOffset(header, dependencyIndex);
            const auto dependency = decodeDependency(bytes, offset);
            if (!dependency)
            {
                return Core::failure(AssetFormatErrorCode::InvalidIdentity, "manifest dependency id is zero");
            }
            if (readU32(bytes, offset + 20U) != 0 || !isKnownAssetKind(dependency->expectedKind) ||
                !isKnownDependencyFlags(dependency->flags) || dependency->assetId == manifestEntry.assetId ||
                (previousDependency && dependency->assetId <= *previousDependency))
            {
                return Core::failure(AssetFormatErrorCode::InvalidDependency, "invalid manifest dependency");
            }
            const auto targetEntry = findManifestEntry(bytes, header, dependency->assetId);
            if (!targetEntry)
            {
                return Core::failure(AssetFormatErrorCode::MissingDependency, "manifest dependency target is missing");
            }
            if (targetEntry->assetKind != dependency->expectedKind)
            {
                return Core::failure(AssetFormatErrorCode::DependencyTypeMismatch,
                                     "manifest dependency kind does not match target");
            }
            previousDependency = dependency->assetId;
        }
    }

    return CookedManifestView(bytes, header);
}

Core::Result<CookedArtifactPath> makeCookedArtifactPath(AssetKind assetKind, Core::AssetId assetId)
{
    if (!isKnownAssetKind(assetKind) || !assetId)
    {
        return Core::failure(AssetFormatErrorCode::InvalidIdentity, "artifact path requires valid kind and id");
    }

    constexpr char Digits[] = "0123456789abcdef";
    constexpr std::string_view Prefix = "objects/";
    constexpr std::string_view Extension = ".tasset";
    CookedArtifactPath path{};
    std::copy(Prefix.begin(), Prefix.end(), path.storage.begin());

    const auto kind = static_cast<u16>(assetKind);
    for (usize index = 0; index < 4U; ++index)
    {
        const auto shift = static_cast<unsigned int>((3U - index) * 4U);
        path.storage[8U + index] = Digits[(kind >> shift) & 0x0FU];
    }
    path.storage[12U] = '/';

    const auto idText = assetId.canonicalText();
    path.storage[13U] = idText[0];
    path.storage[14U] = idText[1];
    path.storage[15U] = '/';
    std::copy(idText.begin(), idText.end(), path.storage.begin() + 16);
    std::copy(Extension.begin(), Extension.end(), path.storage.begin() + 48);
    path.storage[CookedArtifactPath::CharacterCount] = '\0';
    return path;
}

Core::Status verifyCookedAssetContentHash(const CookedAssetView& asset)
{
    return Detail::verifyCookedAssetContentHash(asset, nullptr);
}

Core::Status Detail::verifyCookedAssetContentHash(const CookedAssetView& asset,
                                                  Core::Detail::HashCheckpoint* checkpoint)
{
    if (!asset)
    {
        return Core::failure(AssetFormatErrorCode::InvalidHeader, "cooked asset view is empty");
    }
    if (asset.header().hashAlgorithm != HashAlgorithm::Xxh3_128V1)
    {
        return Core::failure(AssetFormatErrorCode::UnsupportedValue, "unsupported cooked content hash algorithm");
    }

    auto digest = Core::Detail::digestContentHashCheckedV1(asset.payload(), checkpoint, "cookedHash");
    if (!digest)
    {
        return Core::failure(std::move(digest.error()));
    }
    if (*digest != asset.header().contentHash)
    {
        return Core::failure(AssetFormatErrorCode::ContentHashMismatch, "cooked payload content hash mismatch");
    }
    return Core::success();
}

namespace {

void writeU8(std::vector<std::byte>& bytes, usize offset, u8 value)
{
    bytes.at(offset) = static_cast<std::byte>(value);
}

void writeU16(std::vector<std::byte>& bytes, usize offset, u16 value)
{
    writeU8(bytes, offset, static_cast<u8>(value & 0xFFU));
    writeU8(bytes, offset + 1U, static_cast<u8>((value >> 8U) & 0xFFU));
}

void writeU32(std::vector<std::byte>& bytes, usize offset, u32 value)
{
    for (usize index = 0; index < 4U; ++index)
    {
        writeU8(bytes, offset + index, static_cast<u8>((value >> (index * 8U)) & 0xFFU));
    }
}

void writeU64(std::vector<std::byte>& bytes, usize offset, u64 value)
{
    for (usize index = 0; index < 8U; ++index)
    {
        writeU8(bytes, offset + index, static_cast<u8>((value >> (index * 8U)) & 0xFFU));
    }
}

template <usize Size>
void writeFixed(std::vector<std::byte>& bytes, usize offset, const std::array<std::byte, Size>& value)
{
    std::copy(value.begin(), value.end(), bytes.begin() + static_cast<Tina::Core::isize>(offset));
}

Core::Status validateWriteDependencies(Core::AssetId owner, std::span<const CookedAssetWriteDependency> dependencies)
{
    if (dependencies.size() > Wire::MaxDependenciesPerAsset)
    {
        return Core::failure(AssetFormatErrorCode::SizeLimitExceeded, "dependency count exceeds max");
    }
    for (usize index = 0; index < dependencies.size(); ++index)
    {
        const auto& dependency = dependencies[index];
        if (!dependency.assetId || !isKnownAssetKind(dependency.expectedKind) ||
            !isKnownDependencyFlags(dependency.flags))
        {
            return Core::failure(AssetFormatErrorCode::InvalidIdentity, "dependency requires valid id, kind, and flags");
        }
        if (dependency.assetId == owner || (index > 0 && dependency.assetId <= dependencies[index - 1U].assetId))
        {
            return Core::failure(AssetFormatErrorCode::InvalidDependency, "invalid dependency order or self-reference");
        }
    }
    return Core::success();
}

} // namespace

Core::Result<CookedAssetHeader> planCookedAsset(const CookedAssetWriteDesc& desc)
{
    if (!isKnownAssetKind(desc.assetKind) || !desc.assetId || desc.assetTypeVersion == 0 ||
        !isKnownTargetPlatform(desc.targetPlatform))
    {
        return Core::failure(AssetFormatErrorCode::InvalidIdentity, "cooked asset write requires valid identity fields");
    }
    if (desc.payloadAlignment == 0 || desc.payloadAlignment > Wire::MaxPayloadAlignment ||
        !isPowerOfTwo(desc.payloadAlignment))
    {
        return Core::failure(AssetFormatErrorCode::InvalidLayout, "payloadAlignment must be a power of two within limit");
    }
    if (auto validation = validateWriteDependencies(desc.assetId, desc.dependencies); !validation)
    {
        return Core::failure(std::move(validation.error()));
    }
    if (desc.payload.empty() || desc.payload.size() > Wire::MaxPayloadBytes)
    {
        return Core::failure(AssetFormatErrorCode::SizeLimitExceeded, "payload is empty or exceeds max");
    }

    const u64 dependencyEnd =
        Wire::CookedAssetHeaderBytes + static_cast<u64>(desc.dependencies.size()) * Wire::DependencyEntryBytes;
    u64 payloadOffset = 0;
    if (!checkedAlignUp(dependencyEnd, desc.payloadAlignment, payloadOffset))
    {
        return Core::failure(AssetFormatErrorCode::ArithmeticOverflow, "payload offset alignment overflow");
    }
    u64 fileBytes = 0;
    if (!checkedAdd(payloadOffset, static_cast<u64>(desc.payload.size()), fileBytes))
    {
        return Core::failure(AssetFormatErrorCode::ArithmeticOverflow, "file size overflow");
    }
    if (fileBytes > Wire::MaxCookedFileBytes)
    {
        return Core::failure(AssetFormatErrorCode::SizeLimitExceeded, "cooked file exceeds max");
    }

    Core::ContentHash contentHash = desc.contentHash;
    if (desc.computeContentHash)
    {
        auto digest = Core::digestContentHashV1(desc.payload);
        if (!digest)
        {
            return Core::failure(std::move(digest.error()));
        }
        contentHash = *digest;
    }
    if (!contentHash)
    {
        return Core::failure(AssetFormatErrorCode::InvalidIdentity, "content hash must be non-zero");
    }

    return CookedAssetHeader{
        .schemaMajor = Wire::SchemaMajor,
        .schemaMinor = Wire::SchemaMinor,
        .assetKind = desc.assetKind,
        .assetTypeVersion = desc.assetTypeVersion,
        .targetPlatform = desc.targetPlatform,
        .hashAlgorithm = HashAlgorithm::Xxh3_128V1,
        .assetId = desc.assetId,
        .contentHash = contentHash,
        .dependencyOffset = Wire::CookedAssetHeaderBytes,
        .dependencyCount = static_cast<u32>(desc.dependencies.size()),
        .payloadOffset = payloadOffset,
        .payloadBytes = static_cast<u64>(desc.payload.size()),
        .payloadAlignment = desc.payloadAlignment,
        .fileBytes = fileBytes,
    };
}

namespace {

enum class ObjectOutput { Prefix, Complete };

Core::Result<std::vector<std::byte>> writeObject(const CookedAssetWriteDesc& desc,
                                                CookedAssetHeader* writtenHeader, ObjectOutput output)
{
    auto planned = planCookedAsset(desc);
    if (!planned) return Core::failure(std::move(planned.error()));
    const auto& header = *planned;
    try
    {
        const auto size = output == ObjectOutput::Complete ? header.fileBytes : header.payloadOffset;
        std::vector<std::byte> bytes(static_cast<usize>(size), std::byte{0});
        writeFixed(bytes, 0U, Wire::CookedAssetMagic);
        writeU16(bytes, 8U, header.schemaMajor);
        writeU16(bytes, 10U, header.schemaMinor);
        writeU32(bytes, 12U, Wire::CookedAssetHeaderBytes);
        writeU16(bytes, 16U, static_cast<u16>(header.assetKind));
        writeU16(bytes, 18U, header.assetTypeVersion);
        writeU16(bytes, 20U, static_cast<u16>(header.targetPlatform));
        writeU8(bytes, 22U, static_cast<u8>(EndianTag::Little));
        writeU8(bytes, 23U, static_cast<u8>(header.hashAlgorithm));
        writeFixed(bytes, 32U, header.assetId.bytes());
        writeFixed(bytes, 48U, header.contentHash.bytes());
        writeU64(bytes, 64U, header.dependencyOffset);
        writeU32(bytes, 72U, header.dependencyCount);
        writeU32(bytes, 76U, Wire::DependencyEntryBytes);
        writeU64(bytes, 80U, header.payloadOffset);
        writeU64(bytes, 88U, header.payloadBytes);
        writeU32(bytes, 96U, header.payloadAlignment);
        writeU64(bytes, 104U, header.fileBytes);

        for (usize index = 0; index < desc.dependencies.size(); ++index)
        {
            const auto& dependency = desc.dependencies[index];
            const auto offset = Wire::CookedAssetHeaderBytes + index * Wire::DependencyEntryBytes;
            writeFixed(bytes, offset, dependency.assetId.bytes());
            writeU16(bytes, offset + 16U, static_cast<u16>(dependency.expectedKind));
            writeU16(bytes, offset + 18U, static_cast<u16>(dependency.flags));
        }

        if (output == ObjectOutput::Complete)
            std::copy(desc.payload.begin(), desc.payload.end(),
                      bytes.begin() + static_cast<Tina::Core::isize>(header.payloadOffset));
        if (writtenHeader) *writtenHeader = header;
        return bytes;
    } catch (const std::bad_alloc&)
    {
        return Core::failure(Core::CoreErrorCode::OutOfMemory, "cooked asset write allocation failed");
    }
}

} // namespace

Core::Result<std::vector<std::byte>> writeCookedAssetBytes(const CookedAssetWriteDesc& desc,
                                                           CookedAssetHeader* writtenHeader)
{
    return writeObject(desc, writtenHeader, ObjectOutput::Complete);
}

Core::Result<std::vector<std::byte>> Detail::writeCookedAssetPrefix(
    const CookedAssetWriteDesc& desc, CookedAssetHeader& writtenHeader)
{
    return writeObject(desc, &writtenHeader, ObjectOutput::Prefix);
}

Core::Result<std::vector<std::byte>> writeCookedManifestBytes(const CookedManifestWriteDesc& desc)
{
    if (!isKnownTargetPlatform(desc.targetPlatform))
    {
        return Core::failure(AssetFormatErrorCode::InvalidIdentity, "manifest requires target platform");
    }
    if (desc.entries.size() > Wire::MaxManifestEntries)
    {
        return Core::failure(AssetFormatErrorCode::SizeLimitExceeded, "manifest entry count exceeds max");
    }

    u32 dependencyCount = 0;
    for (usize index = 0; index < desc.entries.size(); ++index)
    {
        const auto& entry = desc.entries[index];
        if (!entry.assetId || !isKnownAssetKind(entry.assetKind) || !entry.contentHash || entry.assetTypeVersion == 0 ||
            entry.cookedFileBytes == 0 || entry.cookedFileBytes > Wire::MaxCookedFileBytes)
        {
            return Core::failure(AssetFormatErrorCode::InvalidIdentity, "manifest entry identity is invalid");
        }
        if (index > 0 && !(desc.entries[index - 1U].assetId < entry.assetId))
        {
            return Core::failure(AssetFormatErrorCode::InvalidLayout, "manifest entries must be strictly AssetId-sorted");
        }
        if (entry.dependencies.size() > Wire::MaxManifestDependencies - dependencyCount)
        {
            return Core::failure(AssetFormatErrorCode::SizeLimitExceeded, "manifest dependency count exceeds max");
        }
        if (auto validation = validateWriteDependencies(entry.assetId, entry.dependencies); !validation)
        {
            return Core::failure(std::move(validation.error()));
        }
        dependencyCount += static_cast<u32>(entry.dependencies.size());
    }

    const u64 dependencyOffset =
        Wire::CookedManifestHeaderBytes + static_cast<u64>(desc.entries.size()) * Wire::ManifestEntryBytes;
    u64 fileBytes = 0;
    if (!checkedAdd(dependencyOffset, static_cast<u64>(dependencyCount) * Wire::DependencyEntryBytes, fileBytes))
    {
        return Core::failure(AssetFormatErrorCode::ArithmeticOverflow, "manifest size overflow");
    }
    if (fileBytes > Wire::MaxManifestFileBytes)
    {
        return Core::failure(AssetFormatErrorCode::SizeLimitExceeded, "manifest file exceeds max");
    }

    try
    {
        std::vector<std::byte> bytes(static_cast<usize>(fileBytes), std::byte{0});
        writeFixed(bytes, 0U, Wire::CookedManifestMagic);
        writeU16(bytes, 8U, Wire::SchemaMajor);
        writeU16(bytes, 10U, Wire::SchemaMinor);
        writeU32(bytes, 12U, Wire::CookedManifestHeaderBytes);
        writeU16(bytes, 16U, static_cast<u16>(desc.targetPlatform));
        writeU8(bytes, 18U, static_cast<u8>(EndianTag::Little));
        writeU8(bytes, 19U, static_cast<u8>(HashAlgorithm::Xxh3_128V1));
        writeU32(bytes, 24U, static_cast<u32>(desc.entries.size()));
        writeU32(bytes, 28U, Wire::ManifestEntryBytes);
        writeU32(bytes, 32U, dependencyCount);
        writeU32(bytes, 36U, Wire::DependencyEntryBytes);
        writeU64(bytes, 40U, Wire::CookedManifestHeaderBytes);
        writeU64(bytes, 48U, dependencyOffset);
        writeU64(bytes, 56U, fileBytes);

        u32 dependencyFirst = 0;
        for (usize entryIndex = 0; entryIndex < desc.entries.size(); ++entryIndex)
        {
            const auto& entry = desc.entries[entryIndex];
            const auto offset = Wire::CookedManifestHeaderBytes + entryIndex * Wire::ManifestEntryBytes;
            writeFixed(bytes, offset, entry.assetId.bytes());
            writeFixed(bytes, offset + 16U, entry.contentHash.bytes());
            writeU16(bytes, offset + 32U, static_cast<u16>(entry.assetKind));
            writeU16(bytes, offset + 34U, entry.assetTypeVersion);
            writeU32(bytes, offset + 40U, dependencyFirst);
            writeU32(bytes, offset + 44U, static_cast<u32>(entry.dependencies.size()));
            writeU64(bytes, offset + 48U, entry.cookedFileBytes);

            for (usize localIndex = 0; localIndex < entry.dependencies.size(); ++localIndex)
            {
                const auto& dependency = entry.dependencies[localIndex];
                const auto dependencyIndex = dependencyFirst + static_cast<u32>(localIndex);
                const auto dependencyEntryOffset =
                    dependencyOffset + static_cast<u64>(dependencyIndex) * Wire::DependencyEntryBytes;
                writeFixed(bytes, static_cast<usize>(dependencyEntryOffset), dependency.assetId.bytes());
                writeU16(bytes, static_cast<usize>(dependencyEntryOffset + 16U),
                         static_cast<u16>(dependency.expectedKind));
                writeU16(bytes, static_cast<usize>(dependencyEntryOffset + 18U), static_cast<u16>(dependency.flags));
            }
            dependencyFirst += static_cast<u32>(entry.dependencies.size());
        }
        return bytes;
    } catch (const std::bad_alloc&)
    {
        return Core::failure(Core::CoreErrorCode::OutOfMemory, "manifest write allocation failed");
    }
}

} // namespace Tina::AssetFormat
