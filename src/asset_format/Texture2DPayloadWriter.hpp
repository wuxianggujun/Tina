#pragma once

#include <tina/asset_format/Texture2DPayload.hpp>

namespace Tina::AssetFormat::Detail {

enum class TextureLevelSource { Supplied, GenerateMipTail, GenerateAllLevels };

// Validate the complete layout and reserve the entire payload, but write only
// its header and level table. Generated levels have extents and empty spans.
// The caller must append the level bytes in order before publishing the vector.
[[nodiscard]] Core::Result<std::vector<std::byte>> beginTexture2DPayload(
    const Texture2DPayloadDesc& desc, TextureLevelSource source);

} // namespace Tina::AssetFormat::Detail
