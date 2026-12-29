#pragma once

#include "../core/hash/ContentHashStream.hpp"
#include <tina/asset_format/StaticMeshPayload.hpp>

namespace Tina::AssetFormat::Detail {

[[nodiscard]] Core::Result<StaticMeshPayloadView> parseStaticMeshPayload(
    std::span<const std::byte> payload, Core::Detail::HashCheckpoint* checkpoint);

} // namespace Tina::AssetFormat::Detail
