#pragma once

#include "../core/hash/ContentHashStream.hpp"

#include <tina/asset/SourceImportProbe.hpp>
#include <tina/core/base/CancellationSignal.hpp>

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Tina::Asset::Detail {

[[nodiscard]] Core::Detail::HashCheckpoint mediaCacheCheckpoint(Core::CancellationToken cancellation);

// Only derived payloads live here. Source identity and dependencies are rebuilt by the caller.
class MediaPayloadCache final {
  public:
    MediaPayloadCache(std::string_view root, const Core::ContentHash& sourceHash,
                      AssetFormat::TargetPlatform platform, const SourceImportUnitContract& contract);

    using Validate = Core::MoveOnlyFunction<Core::Result<bool>(std::span<const std::byte>,
                                                               Core::Detail::HashCheckpoint&)>;
    using Cook = Core::MoveOnlyFunction<Core::Result<std::vector<std::byte>>()>;

    // All callbacks are synchronous. Only cancellation may turn a cache failure into an import failure.
    [[nodiscard]] Core::Result<std::vector<std::byte>> obtain(Validate validate, Cook cook,
                                                             Core::Detail::HashCheckpoint checkpoint) const;

  private:
    std::string key_, path_;
};

} // namespace Tina::Asset::Detail
