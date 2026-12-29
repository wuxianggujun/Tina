#pragma once
#include <tina/asset/CatalogCook.hpp>
#include <tina/core/base/MoveOnlyFunction.hpp>
#include <functional>

namespace Tina::Asset::Detail {
using BitmapFontCookStop = Core::MoveOnlyFunction<bool(std::string_view phase)>;

// Source JSON and PNG reading belongs to the cooker. The callback performs the
// recipe's existing path containment, snapshot capture and dependency tracking.
// The stop predicate is also polled inside the PNG decoder and must not throw.
[[nodiscard]] Core::Result<std::vector<CatalogCookAssetSpec>> cookBitmapFontSource(
    Core::AssetId fontId, std::span<const std::byte> source,
    const std::function<Core::Result<std::vector<std::byte>>(std::string_view)>& readPage,
    BitmapFontCookStop stop);
}
