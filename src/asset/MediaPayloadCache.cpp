#include "MediaPayloadCache.hpp"

#include "SourceImportCook.hpp"
#include "core/io/AtomicWrite.hpp"
#include "core/io/PackageFileAccess.hpp"
#include "core/io/PathUtil.hpp"

#include <algorithm>
#include <utility>

namespace Tina::Asset::Detail {
namespace {

[[nodiscard]] Core::Result<std::vector<std::byte>> copyPayload(
    std::span<const std::byte> bytes, Core::Detail::HashCheckpoint& checkpoint)
{
    if (auto status = checkpoint("reserve"); !status) return Core::failure(std::move(status.error()));
    std::vector<std::byte> payload;
    payload.reserve(bytes.size());
    while (!bytes.empty())
    {
        if (auto status = checkpoint("copy"); !status) return Core::failure(std::move(status.error()));
        const auto count = (std::min)(bytes.size(), Core::Detail::HashChunkBytes);
        payload.insert(payload.end(), bytes.data(), bytes.data() + count);
        bytes = bytes.subspan(count);
    }
    if (auto status = checkpoint("copied"); !status) return Core::failure(std::move(status.error()));
    return payload;
}

} // namespace

Core::Detail::HashCheckpoint mediaCacheCheckpoint(Core::CancellationToken cancellation)
{
    return [cancellation](std::string_view phase) -> Core::Status {
        if (auto stopped = checkStopped(cancellation); !stopped)
            return Core::failure(std::move(stopped.error()).withContext("mediaPayloadCache", phase));
        return Core::success();
    };
}

MediaPayloadCache::MediaPayloadCache(std::string_view root, const Core::ContentHash& sourceHash,
                                     AssetFormat::TargetPlatform platform, const SourceImportUnitContract& contract)
{
    if (root.empty()) return;
    key_ = std::to_string(static_cast<Core::u32>(contract.importerKind)) + "-" +
           std::to_string(contract.importerVersion) + "-" +
           std::to_string(static_cast<Core::u16>(platform)) + "-";
    constexpr char hex[] = "0123456789abcdef";
    for (const auto& hash : {sourceHash, contract.settingsHash})
    {
        for (const auto b : hash.bytes())
        {
            const auto n = static_cast<Core::u8>(b);
            key_ += hex[n >> 4U];
            key_ += hex[n & 15U];
        }
    }
    path_ = Core::Detail::pathToUtf8(Core::Detail::pathFromUtf8Bytes(root) / (key_ + ".pck"));
}

Core::Result<std::vector<std::byte>> MediaPayloadCache::obtain(
    Validate validate, Cook cook, Core::Detail::HashCheckpoint checkpoint) const
{
    if (auto status = checkpoint("lookup"); !status) return Core::failure(std::move(status.error()));
    if (path_.empty()) return cook();

    // Drop the mapping before recooking or replacing a damaged entry.
    if (auto reader = Core::PackageReader::Open(path_, {.maxMetadataBytes = 4096}))
    {
        auto file = Core::Detail::PackageFileAccess::viewFile(*reader, key_, 128ULL * 1024ULL * 1024ULL, &checkpoint);
        if (!file && file.error().code == AssetErrorCode::SourceImportCancelled)
            return Core::failure(std::move(file.error()));
        if (file)
        {
            if (auto status = checkpoint("validate"); !status) return Core::failure(std::move(status.error()));
            auto valid = validate(file->bytes(), checkpoint);
            if (!valid && valid.error().code == AssetErrorCode::SourceImportCancelled)
                return Core::failure(std::move(valid.error()));
            if (valid && *valid) return copyPayload(file->bytes(), checkpoint);
        }
    }

    if (auto status = checkpoint("cook"); !status) return Core::failure(std::move(status.error()));
    auto payload = cook();
    if (!payload) return payload;

    const Core::PackageWriteEntry entry{key_, *payload};
    auto written = Core::Detail::writePackageFile(path_, std::span{&entry, 1U}, {.createParents = false},
        [&checkpoint](std::string_view phase) { return checkpoint(phase); });
    if (!written && written.error().code == AssetErrorCode::SourceImportCancelled)
        return Core::failure(std::move(written.error()));
    // Cancellation can also race a failed IO operation or a completed atomic replacement.
    if (auto status = checkpoint("stored"); !status) return Core::failure(std::move(status.error()));
    return payload;
}

} // namespace Tina::Asset::Detail
