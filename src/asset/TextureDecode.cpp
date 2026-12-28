#include "TextureDecode.hpp"

#include <tina/asset/AssetErrors.hpp>

#include <limits>
#include <utility>

namespace {

// stb's inflater and pixel converters have no user-data parameter. Bind only
// for the duration of one synchronous call, restoring any enclosing decode.
struct DecodeScope final {
    static inline thread_local DecodeScope* current = nullptr;
    Tina::Asset::Detail::TextureDecodeStop& stop;
    std::string_view cancelledAt;
    DecodeScope* previous;

    explicit DecodeScope(Tina::Asset::Detail::TextureDecodeStop& predicate) noexcept
        : stop(predicate), previous(std::exchange(current, this)) {}
    ~DecodeScope() { current = previous; }
    DecodeScope(const DecodeScope&) = delete;
    DecodeScope& operator=(const DecodeScope&) = delete;

    static bool cancelled(const char* phase) noexcept
    {
        auto* scope = current;
        if (!scope || !scope->stop) return false;
        if (!scope->cancelledAt.empty()) return true;
        if (!scope->stop(phase)) return false;
        scope->cancelledAt = phase;
        return true;
    }
};

} // namespace

#define STB_IMAGE_IMPLEMENTATION
#define STBI_CANCELLED(phase) DecodeScope::cancelled(phase)
#include "stb_image.h"

namespace Tina::Asset::Detail {

Core::Result<TexturePixels> decodeTextureRgba8(
    std::span<const std::byte> encoded, int width, int height, TextureDecodeStop stop)
{
    if (encoded.empty() || encoded.size() > static_cast<std::size_t>((std::numeric_limits<int>::max)()))
        return Core::failure(AssetErrorCode::InvalidCatalogConfig, "invalid image byte count");

    int actualWidth = 0, actualHeight = 0, components = 0;
    TexturePixels pixels{nullptr, &stbi_image_free};
    std::string_view cancelledAt;
    {
        DecodeScope scope{stop};
        if (!DecodeScope::cancelled("begin")) {
            pixels.reset(reinterpret_cast<std::byte*>(stbi_load_from_memory(
                reinterpret_cast<const stbi_uc*>(encoded.data()), static_cast<int>(encoded.size()),
                &actualWidth, &actualHeight, &components, STBI_rgb_alpha)));
            DecodeScope::cancelled("finish");
        }
        cancelledAt = scope.cancelledAt;
    }
    if (!cancelledAt.empty()) {
        auto error = Core::failure(AssetErrorCode::SourceImportCancelled, "texture decode cancelled");
        return Core::failure(std::move(error.error()).withContext("decodeTextureRgba8", cancelledAt));
    }
    if (!pixels || width != actualWidth || height != actualHeight)
        return Core::failure(AssetErrorCode::InvalidCatalogConfig, "image decode failed");
    return pixels;
}

} // namespace Tina::Asset::Detail
