#include <tina/core/hash/ContentHashDigest.hpp>
#include <tina/core/base/Types.hpp>

#include "ContentHashStream.hpp"

#include <xxhash.h>

#include <algorithm>
#include <utility>

namespace Tina::Core {
namespace {

[[nodiscard]] Result<ContentHash> encodeXxh3_128LittleEndian(XXH128_hash_t digest)
{
    ContentHash::Bytes bytes{};
    for (Tina::Core::usize index = 0; index < 8U; ++index)
    {
        bytes[index] = static_cast<std::byte>((digest.low64 >> (index * 8U)) & 0xFFU);
        bytes[index + 8U] = static_cast<std::byte>((digest.high64 >> (index * 8U)) & 0xFFU);
    }
    auto contentHash = ContentHash::fromBytes(bytes);
    if (!contentHash)
    {
        return failure(CoreErrorCode::Internal, "content hash digest produced an invalid zero value");
    }
    return *contentHash;
}

} // namespace

Result<ContentHash> digestContentHash(std::span<const std::byte> bytes, ContentHashAlgorithm algorithm)
{
    if (algorithm != ContentHashAlgorithm::Xxh3_128V1)
    {
        return failure(CoreErrorCode::Unsupported, "unsupported content hash algorithm");
    }
    return digestContentHashV1(bytes);
}

Result<ContentHash> digestContentHashV1(std::span<const std::byte> bytes)
{
    // XXH3-128 v1: default seed 0, no secret. Empty input is legal and deterministic.
    return encodeXxh3_128LittleEndian(XXH3_128bits(bytes.data(), bytes.size()));
}

Result<ContentHash> Detail::digestContentHashStreamV1(
    usize byteCount, std::span<std::byte> scratch,
    MoveOnlyFunction<Status(std::span<std::byte>)> readExact)
{
    if (byteCount == 0)
    {
        return digestContentHashV1({});
    }
    if (scratch.empty() || !readExact)
    {
        return failure(CoreErrorCode::InvalidArgument, "content hash stream needs a buffer and reader");
    }
    if (byteCount <= scratch.size())
    {
        const auto bytes = scratch.first(byteCount);
        if (auto status = readExact(bytes); !status)
        {
            return failure(std::move(status.error()));
        }
        return digestContentHashV1(bytes);
    }

    XXH3_state_t state{};
    if (XXH3_128bits_reset(&state) != XXH_OK)
    {
        return failure(CoreErrorCode::Internal, "content hash stream initialization failed");
    }
    while (byteCount != 0)
    {
        const auto chunk = scratch.first((std::min)(byteCount, scratch.size()));
        if (auto status = readExact(chunk); !status)
        {
            return failure(std::move(status.error()));
        }
        if (XXH3_128bits_update(&state, chunk.data(), chunk.size()) != XXH_OK)
        {
            return failure(CoreErrorCode::Internal, "content hash stream update failed");
        }
        byteCount -= chunk.size();
    }
    return encodeXxh3_128LittleEndian(XXH3_128bits_digest(&state));
}

} // namespace Tina::Core
