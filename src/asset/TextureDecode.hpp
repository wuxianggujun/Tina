#pragma once

#include <tina/core/base/MoveOnlyFunction.hpp>
#include <tina/core/error/Result.hpp>

#include <cstddef>
#include <memory>
#include <span>
#include <string_view>

namespace Tina::Asset::Detail {

using TexturePixels = std::unique_ptr<std::byte[], void (*)(void*)>;
using TextureDecodeStop = Core::MoveOnlyFunction<bool(std::string_view)>;

// The caller has already checked the header and pixel budget. The synchronous
// stop predicate runs inside the decoder and must not allocate or throw.
[[nodiscard]] Core::Result<TexturePixels> decodeTextureRgba8(
    std::span<const std::byte> encoded, int width, int height, TextureDecodeStop stop);

} // namespace Tina::Asset::Detail
