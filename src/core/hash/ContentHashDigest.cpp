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
    usize byteCount, usize chunkBytes,
    MoveOnlyFunction<Result<std::span<const std::byte>>(usize)> readExact)
{
    if (byteCount == 0)
    {
        return digestContentHashV1({});
    }
    if (chunkBytes == 0 || !readExact)
    {
        return failure(CoreErrorCode::InvalidArgument, "content hash stream needs a chunk size and reader");
    }

    const bool singleChunk = byteCount <= chunkBytes;
    XXH3_state_t state{};
    if (!singleChunk && XXH3_128bits_reset(&state) != XXH_OK)
    {
        return failure(CoreErrorCode::Internal, "content hash stream initialization failed");
    }
    while (byteCount != 0)
    {
        const auto count = (std::min)(byteCount, chunkBytes);
        auto chunk = readExact(count);
        if (!chunk)
        {
            return failure(std::move(chunk.error()));
        }
        if (chunk->size() != count)
        {
            return failure(CoreErrorCode::InvalidArgument, "content hash reader returned an unexpected byte count");
        }
        if (singleChunk)
        {
            return digestContentHashV1(*chunk);
        }
        if (XXH3_128bits_update(&state, chunk->data(), count) != XXH_OK)
        {
            return failure(CoreErrorCode::Internal, "content hash stream update failed");
        }
        byteCount -= count;
    }
    return encodeXxh3_128LittleEndian(XXH3_128bits_digest(&state));
}

} // namespace Tina::Core
