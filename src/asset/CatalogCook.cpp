#include <tina/asset/CatalogCook.hpp>
#include <tina/core/base/Types.hpp>

#include "core/io/PathUtil.hpp"
#include "AudioCook.hpp"
#include "BitmapFontCook.hpp"
#include "CatalogPackagePublisher.hpp"
#include "CatalogPackageValidator.hpp"
#include "CookedAssetLoader.hpp"
#include "SourceImportCook.hpp"
#include <tina/asset_format/BitmapFontPayload.hpp>

#include <tina/asset/AssetErrors.hpp>
#include <tina/asset/CatalogPackage.hpp>
#include <tina/asset/CatalogPackagePublish.hpp>
#include <tina/asset/CookedAssetFile.hpp>
#include <tina/asset/SourceImportProbe.hpp>
#include <tina/asset/TextureMipChain.hpp>
#include <tina/asset_format/AssetFormatErrors.hpp>
#include <tina/asset_format/AudioClipPayload.hpp>
#include <tina/asset_format/EnvironmentMapPayload.hpp>
#include <tina/asset_format/Fx2DPayload.hpp>
#include <tina/asset_format/LocalizationTablePayload.hpp>
#include <tina/asset_format/MaterialPayload.hpp>
#include <tina/asset_format/NavigationGrid2DPayload.hpp>
#include <tina/asset_format/Prefab2DPayload.hpp>
#include <tina/asset_format/PrefabPayload.hpp>
#include <tina/asset_format/World2DSnapshot.hpp>
#include <tina/asset_format/ShaderPayload.hpp>
#include <tina/asset_format/SpriteAnimationClipPayload.hpp>
#include <tina/asset_format/SpritePayload.hpp>
#include <tina/asset_format/StaticMeshPayload.hpp>
#include <tina/asset_format/SkinnedMeshPayload.hpp>
#include <tina/asset_format/AnimationClip3DPayload.hpp>
#include <tina/asset_format/Texture2DPayload.hpp>
#include <tina/asset_format/TileMapChunkPayload.hpp>
#include <tina/asset_format/TileMapPayload.hpp>
#include <tina/asset_format/TilesetPayload.hpp>
#include <tina/core/io/ReadFile.hpp>
#include <tina/core/text/ParseFloat.hpp>
#include <tina/core/text/ParseInteger.hpp>
#include <tina/core/text/Utf8.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cwctype>
#include <deque>
#include <filesystem>
#include <limits>
#include <memory_resource>
#include <new>
#include <optional>
#include <string>
#include <system_error>
#include <utility>

namespace Tina::Asset {
namespace {

struct CookedPackage final {
    CatalogCookResult summary{};
    std::vector<CatalogPackageObjectBlob> objectViews{};
    std::vector<std::vector<std::byte>> objectStorage{};
};

struct CookAssetValidationView final {
    AssetFormat::AssetKind assetKind = AssetFormat::AssetKind::Invalid;
    Core::AssetId assetId{};
    Core::u16 assetTypeVersion = 0;
    std::span<const std::byte> payload{};
    std::span<const AssetFormat::CookedAssetWriteDependency> dependencies{};
};

[[nodiscard]] const CookAssetValidationView*
findCookAsset(std::span<const CookAssetValidationView> assets, Core::AssetId assetId) noexcept
{
    const auto found = std::lower_bound(
        assets.begin(), assets.end(), assetId,
        [](const CookAssetValidationView& candidate, Core::AssetId id) { return candidate.assetId < id; });
    return found != assets.end() && found->assetId == assetId ? &*found : nullptr;
}

[[nodiscard]] Core::Status validateBitmapFontCookAsset(const CookAssetValidationView& asset,
    std::span<const CookAssetValidationView> assets)
{
    if (asset.assetTypeVersion != AssetFormat::BitmapFontWire::SchemaVersion)
        return Core::failure(AssetErrorCode::InvalidCatalogConfig, "Unsupported bitmap font asset version");
    auto font = AssetFormat::parseBitmapFontPayload(asset.payload);
    if (!font) return Core::failure(font.error());
    if (asset.dependencies.size() != font->descriptor().pages.size())
        return Core::failure(AssetErrorCode::InvalidCatalogConfig, "Bitmap font page dependency count mismatch");
    Core::u64 totalBytes = 0;
    for (Core::usize index = 0; index < asset.dependencies.size(); ++index) {
        const auto& dependency = asset.dependencies[index];
        const auto* page = findCookAsset(assets, dependency.assetId);
        if (dependency.expectedKind != AssetFormat::AssetKind::Texture2D || dependency.flags != AssetFormat::DependencyFlags::Required ||
            page == nullptr || page->assetKind != AssetFormat::AssetKind::Texture2D || page->assetTypeVersion != AssetFormat::Texture2DWire::SchemaVersion)
            return Core::failure(AssetErrorCode::InvalidCatalogConfig, "Bitmap font page dependency is missing or not Texture2D");
        auto texture = AssetFormat::parseTexture2DPayload(page->payload);
        if (!texture) return Core::failure(texture.error());
        if (auto status = AssetFormat::validateBitmapFontTexturePage(font->descriptor().pages[index], *texture); !status) return status;
        totalBytes += texture->levelBytes;
        if (totalBytes > 64ULL * 1024ULL * 1024ULL)
            return Core::failure(AssetErrorCode::InvalidCatalogConfig, "Bitmap font page pixel budget exceeded");
    }
    return Core::success();
}

struct IncrementalCookEntry final {
    AssetFormat::AssetKind assetKind = AssetFormat::AssetKind::Invalid;
    Core::AssetId assetId{};
    Core::u16 assetTypeVersion = 0;
    Core::ContentHash contentHash{};
    std::span<const std::byte> payload{};
    std::span<const std::byte> objectBytes{};
    std::vector<AssetFormat::CookedAssetWriteDependency> dependencies{};
};

struct RecipeSourceCaptureContext final {
    SourceImportCandidate& candidate;
    const SourceImportCaptureConfig& config;
    Core::CancellationToken cancellation;
};

[[nodiscard]] Core::Status captureRecipeDependencyBytes(const RecipeSourceCaptureContext* capture,
                                                        std::string_view sourceUtf8Path,
                                                        std::span<const std::byte> consumedBytes)
{
    if (capture == nullptr)
    {
        return Core::success();
    }
    auto sourceIndex = captureSourceImportBytes(capture->candidate, capture->config,
                                                sourceUtf8Path,
                                                AssetFormat::SourceImportReadExtent::WholeFile,
                                                consumedBytes);
    if (!sourceIndex)
    {
        return Core::failure(std::move(sourceIndex.error()).withContext(
            "captureRecipeDependencyBytes", "capture"));
    }
    return Core::success();
}

[[nodiscard]] Core::Status validateRecipeSourcePath(const SourceImportCaptureConfig* config,
                                                    std::string_view sourceUtf8Path)
{
    if (config == nullptr)
    {
        return Core::success();
    }
    auto normalized = normalizeSourceImportPath(*config, sourceUtf8Path);
    if (!normalized)
    {
        return Core::failure(std::move(normalized.error()).withContext(
            "validateRecipeSourcePath", "normalize"));
    }
    return Core::success();
}

[[nodiscard]] Core::Error makeStageFilesystemError(std::string_view message,
                                                    const std::error_code& errorCode)
{
    Core::Error error{Core::CoreErrorCode::Io, message};
    if (errorCode == std::errc::no_such_file_or_directory)
    {
        error.code = Core::CoreErrorCode::NotFound;
    } else if (errorCode == std::errc::permission_denied)
    {
        error.code = Core::CoreErrorCode::PermissionDenied;
    } else if (errorCode == std::errc::file_exists)
    {
        error.code = Core::CoreErrorCode::AlreadyExists;
    }
    if (errorCode)
    {
        error.setNativeCode(static_cast<Core::i64>(errorCode.value()));
        error.addContext("native", errorCode.message());
    }
    return error;
}

[[nodiscard]] Core::Status createFreshStageRoot(std::string_view stagingRootUtf8)
{
    if (stagingRootUtf8.empty() || !Core::countStrictUtf8CodepointsWithoutNul(stagingRootUtf8))
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig, "staging root path is invalid");
    }

    try
    {
        const auto stagingRoot = Core::Detail::pathFromUtf8Bytes(stagingRootUtf8);
        const auto parent = stagingRoot.parent_path();
        std::error_code errorCode;
        if (!std::filesystem::exists(parent.empty() ? std::filesystem::path{"."} : parent, errorCode))
        {
            if (errorCode)
            {
                return Core::failure(makeStageFilesystemError("failed to query staging parent", errorCode));
            }
            return Core::failure(Core::CoreErrorCode::NotFound, "staging parent directory does not exist");
        }
        if (!std::filesystem::is_directory(parent.empty() ? std::filesystem::path{"."} : parent, errorCode))
        {
            if (errorCode)
            {
                return Core::failure(makeStageFilesystemError("failed to query staging parent", errorCode));
            }
            return Core::failure(Core::CoreErrorCode::InvalidArgument, "staging parent is not a directory");
        }
        if (std::filesystem::create_directory(stagingRoot, errorCode))
        {
            return Core::success();
        }
        if (errorCode)
        {
            return Core::failure(makeStageFilesystemError("failed to create staging root", errorCode));
        }
        return Core::failure(Core::CoreErrorCode::AlreadyExists, "staging root already exists");
    } catch (const std::bad_alloc&)
    {
        return Core::failure(Core::CoreErrorCode::OutOfMemory, "staging root path allocation failed");
    } catch (const std::filesystem::filesystem_error& exception)
    {
        return Core::failure(makeStageFilesystemError("staging root filesystem operation failed", exception.code()));
    }
}

[[nodiscard]] bool isKnownKindName(std::string_view name, AssetFormat::AssetKind& out) noexcept
{
    if (name == "Texture2D")
    {
        out = AssetFormat::AssetKind::Texture2D;
        return true;
    }
    if (name == "Shader")
    {
        out = AssetFormat::AssetKind::Shader;
        return true;
    }
    if (name == "Font")
    {
        out = AssetFormat::AssetKind::Font;
        return true;
    }
    if (name == "LocalizationTable")
    {
        out = AssetFormat::AssetKind::LocalizationTable;
        return true;
    }
    if (name == "Sprite")
    {
        out = AssetFormat::AssetKind::Sprite;
        return true;
    }
    if (name == "Tileset")
    {
        out = AssetFormat::AssetKind::Tileset;
        return true;
    }
    if (name == "TileMap")
    {
        out = AssetFormat::AssetKind::TileMap;
        return true;
    }
    if (name == "TileMapChunk")
    {
        out = AssetFormat::AssetKind::TileMapChunk;
        return true;
    }
    if (name == "StaticMesh")
    {
        out = AssetFormat::AssetKind::StaticMesh;
        return true;
    }
    if (name == "Material")
    {
        out = AssetFormat::AssetKind::Material;
        return true;
    }
    if (name == "Prefab")
    {
        out = AssetFormat::AssetKind::Prefab;
        return true;
    }
    if (name == "AudioClip")
    {
        out = AssetFormat::AssetKind::AudioClip;
        return true;
    }
    if (name == "SpriteAnimationClip")
    {
        out = AssetFormat::AssetKind::SpriteAnimationClip;
        return true;
    }
    if (name == "EnvironmentMap")
    {
        out = AssetFormat::AssetKind::EnvironmentMap;
        return true;
    }
    if (name == "NavigationGrid2D")
    {
        out = AssetFormat::AssetKind::NavigationGrid2D;
        return true;
    }
    if (name == "Fx2D")
    {
        out = AssetFormat::AssetKind::Fx2D;
        return true;
    }
    if (name == "SkinnedMesh")
    {
        out = AssetFormat::AssetKind::SkinnedMesh;
        return true;
    }
    if (name == "AnimationClip3D")
    {
        out = AssetFormat::AssetKind::AnimationClip3D;
        return true;
    }
    if (name == "Prefab2D")
    {
        out = AssetFormat::AssetKind::Prefab2D;
        return true;
    }
    return false;
}

[[nodiscard]] Core::u16 currentAssetTypeVersion(AssetFormat::AssetKind kind) noexcept
{
    switch (kind)
    {
    case AssetFormat::AssetKind::Texture2D:
        return AssetFormat::Texture2DWire::SchemaVersion;
    case AssetFormat::AssetKind::Shader:
        return AssetFormat::ShaderWire::SchemaVersion;
    case AssetFormat::AssetKind::Sprite:
        return AssetFormat::SpriteWire::SchemaVersion;
    case AssetFormat::AssetKind::Font:
        return AssetFormat::BitmapFontWire::SchemaVersion;
    case AssetFormat::AssetKind::SpriteAnimationClip:
        return AssetFormat::SpriteAnimationClipWire::SchemaVersion;
    case AssetFormat::AssetKind::Tileset:
        return AssetFormat::TilesetWire::SchemaVersion;
    case AssetFormat::AssetKind::TileMap:
        return AssetFormat::TileMapWire::SchemaVersion;
    case AssetFormat::AssetKind::TileMapChunk:
        return AssetFormat::TileMapChunkWire::SchemaVersion;
    case AssetFormat::AssetKind::StaticMesh:
        return AssetFormat::StaticMeshWire::SchemaVersion;
    case AssetFormat::AssetKind::Material:
        return AssetFormat::MaterialWire::SchemaVersion;
    case AssetFormat::AssetKind::Prefab:
        return AssetFormat::PrefabWire::SchemaVersion;
    case AssetFormat::AssetKind::AudioClip:
        return AssetFormat::AudioClipWire::SchemaVersion;
    case AssetFormat::AssetKind::EnvironmentMap:
        return AssetFormat::EnvironmentMapWire::SchemaVersion;
    case AssetFormat::AssetKind::NavigationGrid2D:
        return AssetFormat::NavigationGrid2DWire::SchemaVersion;
    case AssetFormat::AssetKind::Fx2D:
        return AssetFormat::Fx2DWire::SchemaVersion;
    case AssetFormat::AssetKind::SkinnedMesh:
        return AssetFormat::SkinnedMeshWire::SchemaVersion;
    case AssetFormat::AssetKind::AnimationClip3D:
        return AssetFormat::AnimationClip3DWire::SchemaVersion;
    case AssetFormat::AssetKind::LocalizationTable:
        return AssetFormat::LocalizationTableWire::SchemaVersion;
    case AssetFormat::AssetKind::Prefab2D:
        return AssetFormat::Prefab2DWire::SchemaVersion;
    default:
        return 1U;
    }
}

[[nodiscard]] bool isKnownPlatformName(std::string_view name, AssetFormat::TargetPlatform& out) noexcept
{
    if (name == "WindowsX64")
    {
        out = AssetFormat::TargetPlatform::WindowsX64;
        return true;
    }
    if (name == "LinuxX64")
    {
        out = AssetFormat::TargetPlatform::LinuxX64;
        return true;
    }
    if (name == "Any")
    {
        out = AssetFormat::TargetPlatform::Any;
        return true;
    }
    return false;
}

[[nodiscard]] std::string trim(std::string_view text)
{
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front())))
    {
        text.remove_prefix(1);
    }
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back())))
    {
        text.remove_suffix(1);
    }
    return std::string(text);
}

// Parsed `key=value` strings file, owning its bytes because LocalizationTableEntryDesc holds views.
// Entries are sorted by key hash here rather than by the author: the wire format requires strictly
// ascending hashes, and hash order has no relation to alphabetical order, so requiring the author to
// pre-sort would mean asking them to sort by a number they cannot see.
class LocalizationStringsFile final {
public:
    void add(std::string key, std::string text)
    {
        m_entries.push_back(Entry{.key = std::move(key), .text = std::move(text)});
    }

    // Sorts by key hash and reports the first duplicate. A duplicate hash is either the same key
    // authored twice or a genuine 64-bit collision between two distinct keys; both are rejected
    // here, because the alternative is one of the two strings silently shadowing the other at
    // runtime with no way for the author to notice.
    [[nodiscard]] Core::Status finalize()
    {
        std::sort(m_entries.begin(), m_entries.end(), [](const Entry& left, const Entry& right) {
            return AssetFormat::localizationKeyHash(left.key) <
                   AssetFormat::localizationKeyHash(right.key);
        });
        for (Core::usize index = 1; index < m_entries.size(); ++index)
        {
            if (AssetFormat::localizationKeyHash(m_entries[index].key) !=
                AssetFormat::localizationKeyHash(m_entries[index - 1U].key))
            {
                continue;
            }
            return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                 m_entries[index].key == m_entries[index - 1U].key
                                     ? "localization key is defined more than once"
                                     : "two localization keys collide under the 64-bit key hash");
        }
        return Core::success();
    }

    // Built on demand rather than cached in a member: LocalizationTableEntryDesc holds string_views
    // into the owned strings, and a short string lives inside its own std::string object under SSO.
    // A cached span would therefore dangle the moment this object is moved -- which it is, on every
    // return through Core::Result. The caller keeps the returned vector alive for the write call.
    [[nodiscard]] std::vector<AssetFormat::LocalizationTableEntryDesc> makeDescs() const
    {
        std::vector<AssetFormat::LocalizationTableEntryDesc> descs;
        descs.reserve(m_entries.size());
        for (const Entry& entry : m_entries)
        {
            descs.push_back(AssetFormat::LocalizationTableEntryDesc{
                .key = entry.key,
                .text = entry.text,
            });
        }
        return descs;
    }

private:
    struct Entry final {
        std::string key;
        std::string text;
    };

    std::vector<Entry> m_entries;
};

// One `key=value` per line; `#` starts a comment line and blank lines are skipped. The key is
// trimmed, the value is NOT: a trailing space in a localized string can be deliberate (a label that
// runs into a following value), and silently trimming it would be an unfixable authoring surprise.
// Escapes are limited to `\n`, `\t`, `\\` and `\=`, so a literal backslash always needs doubling.
[[nodiscard]] Core::Result<LocalizationStringsFile> parseLocalizationStringsFile(std::string_view text)
{
    LocalizationStringsFile file;
    Core::usize cursor = 0;
    while (cursor <= text.size())
    {
        const auto end = text.find('\n', cursor);
        auto lineView = text.substr(cursor, end == std::string_view::npos ? std::string_view::npos : end - cursor);
        cursor = end == std::string_view::npos ? text.size() + 1U : end + 1U;
        if (!lineView.empty() && lineView.back() == '\r')
        {
            lineView.remove_suffix(1);
        }
        // Only the key side is trimmed, so leading whitespace is allowed for indentation.
        while (!lineView.empty() && (lineView.front() == ' ' || lineView.front() == '\t'))
        {
            lineView.remove_prefix(1);
        }
        if (lineView.empty() || lineView.front() == '#')
        {
            continue;
        }
        // An unescaped '=' separates key from value. Scanning for the first one means a value may
        // contain '=' freely, which URLs and formatted strings do.
        Core::usize separator = std::string_view::npos;
        for (Core::usize index = 0; index < lineView.size(); ++index)
        {
            if (lineView[index] == '\\')
            {
                ++index;
                continue;
            }
            if (lineView[index] == '=')
            {
                separator = index;
                break;
            }
        }
        if (separator == std::string_view::npos)
        {
            return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                 "localization strings line must be key=value");
        }
        std::string_view keyView = lineView.substr(0, separator);
        while (!keyView.empty() && (keyView.back() == ' ' || keyView.back() == '\t'))
        {
            keyView.remove_suffix(1);
        }
        if (keyView.empty())
        {
            return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                 "localization strings line has an empty key");
        }
        const auto unescape = [](std::string_view source) -> Core::Result<std::string> {
            std::string out;
            out.reserve(source.size());
            for (Core::usize index = 0; index < source.size(); ++index)
            {
                if (source[index] != '\\')
                {
                    out.push_back(source[index]);
                    continue;
                }
                if (index + 1U >= source.size())
                {
                    return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                         "localization strings value ends with a dangling backslash");
                }
                switch (source[++index])
                {
                case 'n':
                    out.push_back('\n');
                    break;
                case 't':
                    out.push_back('\t');
                    break;
                case '\\':
                    out.push_back('\\');
                    break;
                case '=':
                    out.push_back('=');
                    break;
                default:
                    return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                         "localization strings value has an unsupported escape");
                }
            }
            return out;
        };
        auto key = unescape(keyView);
        if (!key)
        {
            return Core::failure(std::move(key.error()));
        }
        auto value = unescape(lineView.substr(separator + 1U));
        if (!value)
        {
            return Core::failure(std::move(value.error()));
        }
        file.add(std::move(*key), std::move(*value));
    }
    if (Core::Status status = file.finalize(); !status)
    {
        return Core::failure(std::move(status.error()));
    }
    return file;
}

[[nodiscard]] std::vector<std::string> splitWs(std::string_view line)
{
    std::vector<std::string> tokens;
    std::string current;
    for (const char ch : line)
    {
        if (std::isspace(static_cast<unsigned char>(ch)))
        {
            if (!current.empty())
            {
                tokens.push_back(current);
                current.clear();
            }
        } else
        {
            current.push_back(ch);
        }
    }
    if (!current.empty())
    {
        tokens.push_back(std::move(current));
    }
    return tokens;
}

[[nodiscard]] Core::Result<std::string> joinPath(std::string_view baseUtf8, std::string_view relativeOrAbsolute)
{
    const auto path = Core::Detail::pathFromUtf8Bytes(relativeOrAbsolute);
    if (path.is_absolute())
    {
        const auto generic = path.generic_u8string();
        return std::string(generic.begin(), generic.end());
    }
    const auto full = Core::Detail::pathFromUtf8Bytes(baseUtf8) / path;
    const auto generic = full.generic_u8string();
    return std::string(generic.begin(), generic.end());
}

// Core::parseStrictFloat rather than std::from_chars: libc++ through NDK 28 ships no
// floating-point from_chars, so this one line decided whether tina_asset compiles for
// Android. Decimal integers use Core::parseUnsigned/parseSigned from ParseInteger.hpp.
[[nodiscard]] bool parseColorTransformToken(std::string_view text, Core::ColorTransform& out) noexcept
{
    std::array<float, 8> channels{};
    for (Core::usize index = 0; index < channels.size(); ++index) {
        const auto comma = text.find(',');
        if ((index + 1 == channels.size()) != (comma == std::string_view::npos)) return false;
        auto value = Core::parseStrictFloat(text.substr(0, comma));
        if (!value) return false;
        channels[index] = *value;
        if (comma != std::string_view::npos) text.remove_prefix(comma + 1);
    }
    const auto candidate = Core::ColorTransform::fromChannels(channels);
    if (!Core::isValidColorTransform(candidate)) return false;
    out = candidate;
    return true;
}

[[nodiscard]] bool parseFloatToken(std::string_view text, float& out) noexcept
{
    const auto parsed = Core::parseStrictFloat(text);
    if (!parsed)
    {
        return false;
    }
    out = *parsed;
    return true;
}

[[nodiscard]] std::optional<std::byte> parseHexByte(std::string_view text) noexcept
{
    if (text.size() != 2)
    {
        return std::nullopt;
    }
    auto nibble = [](char ch) -> int {
        if (ch >= '0' && ch <= '9')
        {
            return ch - '0';
        }
        if (ch >= 'a' && ch <= 'f')
        {
            return ch - 'a' + 10;
        }
        if (ch >= 'A' && ch <= 'F')
        {
            return ch - 'A' + 10;
        }
        return -1;
    };
    const int high = nibble(text[0]);
    const int low = nibble(text[1]);
    if (high < 0 || low < 0)
    {
        return std::nullopt;
    }
    return static_cast<std::byte>((high << 4) | low);
}

// FNV-1a 32-bit over the raw identifier bytes. Event tag 0 is reserved by the wire format, so a
// hash that lands on zero is remapped to 1.
[[nodiscard]] Core::u32 hashSpriteAnimationEventTag(std::string_view name) noexcept
{
    constexpr Core::u32 offsetBasis = 2166136261U;
    constexpr Core::u32 prime = 16777619U;
    Core::u32 hash = offsetBasis;
    for (const char character : name)
    {
        hash ^= static_cast<Core::u32>(static_cast<unsigned char>(character));
        hash *= prime;
    }
    return hash == 0U ? 1U : hash;
}

[[nodiscard]] bool isSpriteAnimationEventIdentifier(std::string_view text) noexcept
{
    constexpr Tina::Core::usize maxIdentifierChars = 64U;
    if (text.empty() || text.size() > maxIdentifierChars)
    {
        return false;
    }
    auto isWordCharacter = [](char character) noexcept {
        return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') ||
               (character >= '0' && character <= '9') || character == '_';
    };
    if (text[0] >= '0' && text[0] <= '9')
    {
        return false;
    }
    return std::all_of(text.begin(), text.end(), isWordCharacter);
}

// <tag> := 0x<1..8 hex digits> | [A-Za-z_][A-Za-z0-9_]* (FNV-1a hashed). Zero is rejected by the
// caller so hex 0x0 and a hashed identifier report distinct messages.
[[nodiscard]] bool parseSpriteAnimationEventTag(std::string_view text, Core::u32& out) noexcept
{
    if (text.starts_with("0x") || text.starts_with("0X"))
    {
        const std::string_view digits = text.substr(2U);
        if (digits.empty() || digits.size() > 8U)
        {
            return false;
        }
        Core::u32 value = 0;
        const auto [end, err] =
            std::from_chars(digits.data(), digits.data() + digits.size(), value, 16);
        if (err != std::errc{} || end != digits.data() + digits.size())
        {
            return false;
        }
        out = value;
        return true;
    }
    if (!isSpriteAnimationEventIdentifier(text))
    {
        return false;
    }
    out = hashSpriteAnimationEventTag(text);
    return true;
}

// <offset> := decimal float in [0,1] or a percentage such as 50%. Range and finiteness are checked
// by the caller so out-of-range values report a distinct message from malformed ones.
[[nodiscard]] bool parseSpriteAnimationEventOffset(std::string_view text, float& out) noexcept
{
    if (text.empty())
    {
        return false;
    }
    if (text.back() == '%')
    {
        float percent = 0.0F;
        if (!parseFloatToken(text.substr(0U, text.size() - 1U), percent))
        {
            return false;
        }
        out = percent / 100.0F;
        return true;
    }
    return parseFloatToken(text, out);
}

// Parses the '#'-separated event suffix of one spriteanim frame token. eventSuffix excludes the
// leading '#'. totalEventCount accumulates across the whole clip and is advanced in place.
[[nodiscard]] Core::Result<std::vector<AssetFormat::SpriteAnimationEventDesc>>
parseSpriteAnimationFrameEvents(std::string_view eventSuffix, Core::u32& totalEventCount)
{
    std::vector<AssetFormat::SpriteAnimationEventDesc> events;
    for (std::string_view remaining = eventSuffix;;)
    {
        const auto next = remaining.find('#');
        const std::string_view eventToken = remaining.substr(0U, next);
        if (eventToken.empty())
        {
            return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                 "spriteanim frame event must not be empty");
        }
        const auto offsetSeparator = eventToken.find('@');
        if (offsetSeparator == std::string_view::npos)
        {
            return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                 "spriteanim frame event must be tag@offset");
        }
        Core::u32 eventTag = 0;
        if (!parseSpriteAnimationEventTag(eventToken.substr(0U, offsetSeparator), eventTag))
        {
            return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                 "spriteanim event tag must be hex 0x... or an identifier");
        }
        if (eventTag == 0U)
        {
            return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                 "spriteanim event tag must be non-zero");
        }
        float normalizedOffset = 0.0F;
        if (!parseSpriteAnimationEventOffset(eventToken.substr(offsetSeparator + 1U),
                                             normalizedOffset))
        {
            return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                 "spriteanim event offset must be a decimal or percentage");
        }
        if (!std::isfinite(normalizedOffset))
        {
            return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                 "spriteanim event offset must be finite");
        }
        if (!(normalizedOffset >= 0.0F && normalizedOffset <= 1.0F))
        {
            return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                 "spriteanim event offset must be in [0.0, 1.0]");
        }
        if (events.size() >= AssetFormat::SpriteAnimationClipWire::MaxEventsPerFrame)
        {
            return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                 "spriteanim frame event count exceeds MaxEventsPerFrame (64)");
        }
        if (totalEventCount >= AssetFormat::SpriteAnimationClipWire::MaxTotalEvents)
        {
            return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                 "spriteanim total event count exceeds MaxTotalEvents (16384)");
        }
        events.push_back(AssetFormat::SpriteAnimationEventDesc{
            .eventTag = eventTag,
            .normalizedOffset = normalizedOffset,
        });
        ++totalEventCount;
        if (next == std::string_view::npos)
        {
            break;
        }
        remaining = remaining.substr(next + 1U);
    }
    // The payload writer requires ascending offsets per frame; ties keep authoring order.
    std::stable_sort(events.begin(), events.end(),
                     [](const AssetFormat::SpriteAnimationEventDesc& left,
                        const AssetFormat::SpriteAnimationEventDesc& right) {
                         return left.normalizedOffset < right.normalizedOffset;
                     });
    return events;
}

// A recipe texture holds its pixels until the whole recipe is parsed, because whether it
// wants a mip chain is decided by the references other lines make to it, and those lines
// may come after it.
struct PendingRecipeTexture final {
    Tina::Core::usize assetIndex = 0;
    Core::AssetId assetId{};
    Core::u16 width = 0;
    Core::u16 height = 0;
    std::vector<std::byte> rgba8Pixels{};
};

[[nodiscard]] Core::Result<PendingRecipeTexture> parseTexture2dInline(const std::vector<std::string>& tokens)
{
    // texture2d <id> <w> <h> <hexRRGGBBAA>...
    if (tokens.size() < 5)
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig, "texture2d needs id width height pixels...");
    }
    auto assetId = Core::AssetId::parseCanonical(tokens[1]);
    if (!assetId)
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig, "invalid texture2d asset id");
    }
    Core::u32 width = 0;
    Core::u32 height = 0;
    if (!Core::parseUnsigned(tokens[2], width) || !Core::parseUnsigned(tokens[3], height) || width == 0 || height == 0 ||
        width > AssetFormat::Texture2DWire::MaxDimension || height > AssetFormat::Texture2DWire::MaxDimension)
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig, "invalid texture2d dimensions");
    }
    const auto expectedPixels = static_cast<Tina::Core::usize>(width) * static_cast<Tina::Core::usize>(height);
    if (tokens.size() != 4U + expectedPixels)
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig, "texture2d pixel count mismatch");
    }
    std::vector<std::byte> pixels;
    pixels.reserve(expectedPixels * 4U);
    for (Tina::Core::usize index = 0; index < expectedPixels; ++index)
    {
        const auto& token = tokens[4U + index];
        if (token.size() != 8)
        {
            return Core::failure(AssetErrorCode::InvalidCatalogConfig, "pixel must be 8 hex chars RRGGBBAA");
        }
        for (Tina::Core::usize byteIndex = 0; byteIndex < 4U; ++byteIndex)
        {
            auto byte = parseHexByte(std::string_view(token).substr(byteIndex * 2U, 2U));
            if (!byte)
            {
                return Core::failure(AssetErrorCode::InvalidCatalogConfig, "invalid pixel hex");
            }
            pixels.push_back(*byte);
        }
    }
    return PendingRecipeTexture{
        .assetId = *assetId,
        .width = static_cast<Core::u16>(width),
        .height = static_cast<Core::u16>(height),
        .rgba8Pixels = std::move(pixels),
    };
}

// Whether a referrer samples its whole texture rather than a rect carved out of it.
[[nodiscard]] bool recipeReferrerSamplesWholeTexture(const CatalogCookAssetSpec& referrer)
{
    switch (referrer.assetKind)
    {
    case AssetFormat::AssetKind::Material:
        // Material UVs come from mesh vertices, so the material itself carves nothing.
        return true;
    case AssetFormat::AssetKind::Sprite: {
        auto view = AssetFormat::parseSpritePayload(referrer.payload);
        if (!view)
        {
            return false;
        }
        return view->u0 == 0.0F && view->v0 == 0.0F && view->u1 == 1.0F && view->v1 == 1.0F;
    }
    default:
        // A tileset carves a grid. An unrecognised referrer is assumed to carve as well,
        // because guessing "whole image" would mip an atlas and blend unrelated sprites
        // together, while guessing "sub-rect" only forgoes a chain.
        return false;
    }
}

// Writes the deferred texture payloads, giving a mip chain to exactly those textures no
// referrer carves a sub-rect out of.
//
// Whole images want a chain: minified sampling without one aliases, and sampling is also
// cheaper with one because the selected level fits the texture cache. Gutterless atlases
// want the opposite -- their small levels average across sprite boundaries, so the 1x1
// level of a 3-frame character atlas is idle+walk+hit blended into mud. Deriving which is
// which from the references the recipe already states beats a per-texture flag, because a
// wrong flag is invisible until someone looks at a minified sprite.
[[nodiscard]] Core::Status writePendingRecipeTexturePayloads(CatalogCookRequest& request,
                                                             std::span<PendingRecipeTexture> pendingTextures)
{
    // One pass over the parsed assets collects every carved texture, so deciding a texture
    // is a lookup rather than a rescan of the asset list.
    std::vector<Core::AssetId> carvedTextureIds;
    for (const auto& asset : request.assets)
    {
        if (recipeReferrerSamplesWholeTexture(asset))
        {
            continue;
        }
        for (const auto& dependency : asset.dependencies)
        {
            if (dependency.expectedKind == AssetFormat::AssetKind::Texture2D)
            {
                carvedTextureIds.push_back(dependency.assetId);
            }
        }
    }
    std::sort(carvedTextureIds.begin(), carvedTextureIds.end());
    carvedTextureIds.erase(std::unique(carvedTextureIds.begin(), carvedTextureIds.end()),
                           carvedTextureIds.end());

    for (auto& pending : pendingTextures)
    {
        const bool carved = std::binary_search(carvedTextureIds.begin(), carvedTextureIds.end(),
                                               pending.assetId);
        auto payload = carved ? AssetFormat::writeTexture2DPayloadBytesRgba8(
                                    pending.width, pending.height, pending.rgba8Pixels)
                              : writeMippedTexture2DPayloadBytesRgba8(
                                    pending.width, pending.height, pending.rgba8Pixels,
                                    AssetFormat::Texture2DColorSpace::Srgb);
        if (!payload)
        {
            return Core::failure(std::move(payload.error()));
        }
        request.assets[pending.assetIndex].payload = std::move(*payload);
    }
    return Core::success();
}

[[nodiscard]] Core::Result<CatalogCookAssetSpec>
parseAudioClipInline(const std::vector<std::string>& tokens,
                     std::string_view baseDirectoryUtf8,
                     const RecipeSourceCaptureContext* sourceCapture)
{
    // audioclip <id> <sampleRate> <channels> <frameCount> <f0 f1 ...>
    // audioclip <id> <sampleRate> <channels> <frameCount> sine <freqHz>
    // audioclip <id> file <relativeOrAbsolutePath> [memory|stream]
    if (tokens.size() < 3)
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                             "audioclip needs id + (geometry samples|sine) or file path");
    }
    auto assetId = Core::AssetId::parseCanonical(tokens[1]);
    if (!assetId)
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig, "invalid audioclip asset id");
    }

    std::vector<float> pcm;
    AssetFormat::AudioClipPayloadDesc desc{};

    if (tokens[2] == "file")
    {
        if (tokens.size() != 4 && tokens.size() != 5)
        {
            return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                 "audioclip file needs a path and optional memory|stream");
        }
        auto storage = AssetFormat::AudioClipStorage::MemoryPcm;
        if (tokens.size() == 5)
        {
            if (tokens[4] == "stream")
            {
                storage = AssetFormat::AudioClipStorage::EncodedStream;
            }
            else if (tokens[4] != "memory")
            {
                return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                     "audioclip storage must be memory or stream");
            }
        }
        auto path = joinPath(baseDirectoryUtf8, tokens[3]);
        if (!path)
        {
            return Core::failure(std::move(path.error()));
        }
        if (auto validated = validateRecipeSourcePath(
                sourceCapture != nullptr ? &sourceCapture->config : nullptr, *path);
            !validated)
        {
            return Core::failure(std::move(validated.error()).withContext(
                "parseAudioClipInline", "validateAudioPath"));
        }
        std::pmr::unsynchronized_pool_resource audioMemory;
        auto bytes = Core::readFile(
            *path, Core::ReadFileConfig{.maxBytes = Detail::MaxAudioSourceFileBytes, .memoryResource = &audioMemory});
        if (!bytes)
        {
            return Core::failure(std::move(bytes.error()).withContext("parseAudioClipInline", "readAudio"));
        }
        if (auto captured = captureRecipeDependencyBytes(sourceCapture, *path, *bytes); !captured)
        {
            return Core::failure(std::move(captured.error()).withContext(
                "parseAudioClipInline", "captureAudio"));
        }
        auto payload = Detail::cookAudioClipPayload(
            *bytes, storage, sourceCapture ? sourceCapture->cancellation : Core::CancellationToken{});
        if (!payload)
        {
            return Core::failure(std::move(payload.error()).withContext("parseAudioClipInline", "decodeAudio"));
        }
        return CatalogCookAssetSpec{
            .assetKind = AssetFormat::AssetKind::AudioClip,
            .assetId = *assetId,
            .assetTypeVersion = AssetFormat::AudioClipWire::SchemaVersion,
            .payload = std::move(*payload),
        };
    }
    else
    {
        if (tokens.size() < 5)
        {
            return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                 "audioclip needs id sampleRate channels frameCount samples|sine freq");
        }
        Core::u32 sampleRate = 0;
        Core::u32 channels = 0;
        Core::u32 frameCount = 0;
        if (!Core::parseUnsigned(tokens[2], sampleRate) || !Core::parseUnsigned(tokens[3], channels) ||
            !Core::parseUnsigned(tokens[4], frameCount))
        {
            return Core::failure(AssetErrorCode::InvalidCatalogConfig, "invalid audioclip geometry fields");
        }
        if (channels == 0 || channels > AssetFormat::AudioClipWire::MaxChannels || frameCount == 0 ||
            frameCount > AssetFormat::AudioClipWire::MaxFrameCount ||
            sampleRate < AssetFormat::AudioClipWire::MinSampleRate ||
            sampleRate > AssetFormat::AudioClipWire::MaxSampleRate)
        {
            return Core::failure(AssetErrorCode::InvalidCatalogConfig, "audioclip geometry out of range");
        }

        const Tina::Core::usize sampleCount =
            static_cast<Tina::Core::usize>(frameCount) * static_cast<Tina::Core::usize>(channels);
        pcm.resize(sampleCount, 0.0F);

        if (tokens.size() >= 6 && tokens[5] == "sine")
        {
            if (tokens.size() != 7)
            {
                return Core::failure(AssetErrorCode::InvalidCatalogConfig, "audioclip sine needs freqHz");
            }
            float frequency = 0.0F;
            if (!parseFloatToken(tokens[6], frequency) || !(frequency > 0.0F) || !std::isfinite(frequency))
            {
                return Core::failure(AssetErrorCode::InvalidCatalogConfig, "invalid audioclip sine frequency");
            }
            constexpr float kPi = 3.14159265358979323846F;
            for (Core::u32 frame = 0; frame < frameCount; ++frame)
            {
                const float t = static_cast<float>(frame) / static_cast<float>(sampleRate);
                const float sample = 0.25F * std::sin(2.0F * kPi * frequency * t);
                for (Core::u32 channel = 0; channel < channels; ++channel)
                {
                    pcm[static_cast<Tina::Core::usize>(frame) * channels + channel] = sample;
                }
            }
        }
        else
        {
            if (tokens.size() != 5U + sampleCount)
            {
                return Core::failure(AssetErrorCode::InvalidCatalogConfig, "audioclip sample count mismatch");
            }
            for (Tina::Core::usize index = 0; index < sampleCount; ++index)
            {
                float value = 0.0F;
                if (!parseFloatToken(tokens[5U + index], value) || !std::isfinite(value))
                {
                    return Core::failure(AssetErrorCode::InvalidCatalogConfig, "invalid audioclip sample value");
                }
                pcm[index] = value;
            }
        }

        desc = AssetFormat::AudioClipPayloadDesc{
            .channels = static_cast<Core::u16>(channels),
            .sampleRate = sampleRate,
            .frameCount = frameCount,
            .interleavedPcm = pcm,
        };
    }

    auto payload = AssetFormat::writeAudioClipPayloadBytes(desc);
    if (!payload)
    {
        return Core::failure(std::move(payload.error()));
    }
    return CatalogCookAssetSpec{
        .assetKind = AssetFormat::AssetKind::AudioClip,
        .assetId = *assetId,
        .assetTypeVersion = AssetFormat::AudioClipWire::SchemaVersion,
        .payload = std::move(*payload),
    };
}

[[nodiscard]] Core::Result<CatalogCookAssetSpec> parseSpriteInline(const std::vector<std::string>& tokens)
{
    // sprite <id> <textureId> [u0 v0 u1 v1 pivotX pivotY ppu]
    if (tokens.size() != 3 && tokens.size() != 10)
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                             "sprite needs id textureId [u0 v0 u1 v1 pivotX pivotY ppu]");
    }
    auto spriteId = Core::AssetId::parseCanonical(tokens[1]);
    auto textureId = Core::AssetId::parseCanonical(tokens[2]);
    if (!spriteId || !textureId)
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig, "invalid sprite/texture asset id");
    }
    AssetFormat::SpritePayloadDesc desc{.textureId = *textureId};
    if (tokens.size() == 10)
    {
        if (!parseFloatToken(tokens[3], desc.u0) || !parseFloatToken(tokens[4], desc.v0) ||
            !parseFloatToken(tokens[5], desc.u1) || !parseFloatToken(tokens[6], desc.v1) ||
            !parseFloatToken(tokens[7], desc.pivotX) || !parseFloatToken(tokens[8], desc.pivotY) ||
            !parseFloatToken(tokens[9], desc.pixelsPerUnit))
        {
            return Core::failure(AssetErrorCode::InvalidCatalogConfig, "invalid sprite numeric fields");
        }
    }
    auto payload = AssetFormat::writeSpritePayloadBytes(desc);
    if (!payload)
    {
        return Core::failure(std::move(payload.error()));
    }
    CatalogCookAssetSpec asset{
        .assetKind = AssetFormat::AssetKind::Sprite,
        .assetId = *spriteId,
        .assetTypeVersion = AssetFormat::SpriteWire::SchemaVersion,
        .payload = std::move(*payload),
    };
    asset.dependencies.push_back(AssetFormat::CookedAssetWriteDependency{
        .assetId = *textureId,
        .expectedKind = AssetFormat::AssetKind::Texture2D,
        .flags = AssetFormat::DependencyFlags::Required,
    });
    return asset;
}

[[nodiscard]] Core::Result<CatalogCookAssetSpec>
parseSpriteAnimationInline(const std::vector<std::string>& tokens)
{
    // spriteanim <id> <Once|Loop|PingPong> <spriteId:durationSeconds[#tag@offset...]>...
    if (tokens.size() < 4U)
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                             "spriteanim needs id mode and at least one spriteId:duration frame");
    }
    const auto animationId = Core::AssetId::parseCanonical(tokens[1]);
    if (!animationId)
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                             "invalid sprite animation clip asset id");
    }

    AssetFormat::SpriteAnimationPlaybackMode playbackMode{};
    if (tokens[2] == "Once")
    {
        playbackMode = AssetFormat::SpriteAnimationPlaybackMode::Once;
    } else if (tokens[2] == "Loop")
    {
        playbackMode = AssetFormat::SpriteAnimationPlaybackMode::Loop;
    } else if (tokens[2] == "PingPong")
    {
        playbackMode = AssetFormat::SpriteAnimationPlaybackMode::PingPong;
    } else
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                             "spriteanim mode must be Once, Loop, or PingPong");
    }

    std::vector<AssetFormat::SpriteAnimationFrameDesc> frames;
    frames.reserve(tokens.size() - 3U);
    // SpriteAnimationFrameDesc::events is a non-owning span, so every per-frame event vector must
    // outlive the payload desc built below. std::deque never relocates already-inserted elements,
    // so spans into frameEvents stay valid while later frames are appended.
    std::deque<std::vector<AssetFormat::SpriteAnimationEventDesc>> frameEvents;
    Core::u32 totalEventCount = 0;
    for (Tina::Core::usize tokenIndex = 3U; tokenIndex < tokens.size(); ++tokenIndex)
    {
        const std::string_view token = tokens[tokenIndex];
        // Split the optional event suffix at the FIRST '#' so the spriteId:duration prefix keeps
        // using rfind(':'); AssetId hex text contains neither '#' nor ':'.
        const auto eventSeparator = token.find('#');
        const std::string_view frameToken = token.substr(0U, eventSeparator);
        const auto separator = frameToken.rfind(':');
        if (separator == std::string_view::npos || separator == 0U ||
            separator + 1U == frameToken.size())
        {
            return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                 "spriteanim frame must be spriteId:durationSeconds[#tag@offset...]");
        }
        const auto spriteId = Core::AssetId::parseCanonical(frameToken.substr(0U, separator));
        float durationSeconds = 0.0F;
        if (!spriteId || !parseFloatToken(frameToken.substr(separator + 1U), durationSeconds) ||
            !(durationSeconds > 0.0F) || !std::isfinite(durationSeconds))
        {
            return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                 "spriteanim frame requires a valid Sprite AssetId and positive duration");
        }
        if (*spriteId == *animationId)
        {
            return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                 "sprite animation clip cannot depend on itself");
        }

        std::vector<AssetFormat::SpriteAnimationEventDesc> events;
        if (eventSeparator != std::string_view::npos)
        {
            auto parsedEvents = parseSpriteAnimationFrameEvents(token.substr(eventSeparator + 1U),
                                                               totalEventCount);
            if (!parsedEvents)
            {
                return Core::failure(std::move(parsedEvents.error()));
            }
            events = std::move(*parsedEvents);
        }

        const auto& stableEvents = frameEvents.emplace_back(std::move(events));
        frames.push_back(AssetFormat::SpriteAnimationFrameDesc{
            .spriteId = *spriteId,
            .durationSeconds = durationSeconds,
            .events = stableEvents,
        });
    }

    const AssetFormat::SpriteAnimationClipPayloadDesc desc{
        .playbackMode = playbackMode,
        .frames = frames,
    };
    auto payload = AssetFormat::writeSpriteAnimationClipPayloadBytes(desc);
    if (!payload)
    {
        return Core::failure(std::move(payload.error()));
    }
    auto dependencies = AssetFormat::makeSpriteAnimationClipDependencies(desc);
    if (!dependencies)
    {
        return Core::failure(std::move(dependencies.error()));
    }
    return CatalogCookAssetSpec{
        .assetKind = AssetFormat::AssetKind::SpriteAnimationClip,
        .assetId = *animationId,
        .assetTypeVersion = AssetFormat::SpriteAnimationClipWire::SchemaVersion,
        .payload = std::move(*payload),
        .dependencies = std::move(*dependencies),
    };
}

[[nodiscard]] Core::Status validateStageOutsideBaseline(std::string_view stagingRootUtf8,
                                                        std::string_view baselineRootUtf8)
{
    try
    {
        std::error_code errorCode;
        const auto stage = std::filesystem::weakly_canonical(
            Core::Detail::pathFromUtf8Bytes(stagingRootUtf8), errorCode);
        if (errorCode)
        {
            return Core::failure(makeStageFilesystemError("failed to resolve staging root", errorCode));
        }
        const auto baseline = std::filesystem::weakly_canonical(
            Core::Detail::pathFromUtf8Bytes(baselineRootUtf8), errorCode);
        if (errorCode)
        {
            return Core::failure(makeStageFilesystemError("failed to resolve baseline root", errorCode));
        }
        if (Core::Detail::pathsOverlap(stage.lexically_normal(),
                                       baseline.lexically_normal()))
        {
            return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                 "staging root must be outside the baseline package");
        }
        return Core::success();
    } catch (const std::bad_alloc&)
    {
        return Core::failure(Core::CoreErrorCode::OutOfMemory,
                             "catalog package path validation allocation failed");
    } catch (const std::filesystem::filesystem_error& exception)
    {
        return Core::failure(makeStageFilesystemError(
            "catalog package path validation failed", exception.code()));
    }
}

[[nodiscard]] Core::Status validateTileMapCookAsset(const CookAssetValidationView& tileMapAsset,
                                                     std::span<const CookAssetValidationView> assets)
{
    if (tileMapAsset.assetTypeVersion != AssetFormat::TileMapWire::SchemaVersion)
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                             "tilemap cook asset type version must match the current payload schema");
    }
    auto tileMap = AssetFormat::parseTileMapPayload(tileMapAsset.payload);
    if (!tileMap)
    {
        return Core::failure(std::move(tileMap.error()));
    }
    const AssetFormat::CookedAssetWriteDependency* tilesetDependency = nullptr;
    Core::u32 deferredChunkDependencyCount = 0;
    for (const auto& dependency : tileMapAsset.dependencies)
    {
        if (dependency.expectedKind == AssetFormat::AssetKind::Tileset &&
            dependency.flags == AssetFormat::DependencyFlags::Required)
        {
            if (tilesetDependency != nullptr)
            {
                return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                     "tilemap cook asset requires exactly one required Tileset dependency");
            }
            tilesetDependency = &dependency;
        }
        else if (dependency.expectedKind == AssetFormat::AssetKind::TileMapChunk &&
                 dependency.flags == (AssetFormat::DependencyFlags::Required |
                                      AssetFormat::DependencyFlags::Deferred))
        {
            ++deferredChunkDependencyCount;
        }
        else
        {
            return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                 "tilemap cook asset dependency must be required Tileset or deferred TileMapChunk");
        }
    }
    if (tilesetDependency == nullptr)
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                             "tilemap cook asset requires exactly one required Tileset dependency");
    }

    const CookAssetValidationView* tilesetAsset = findCookAsset(assets, tilesetDependency->assetId);
    if (tilesetAsset == nullptr || tilesetAsset->assetKind != AssetFormat::AssetKind::Tileset ||
        tilesetAsset->assetTypeVersion != AssetFormat::TilesetWire::SchemaVersion)
    {
        return Core::failure(AssetErrorCode::CatalogEntryMismatch,
                             "tilemap Tileset dependency is missing or has the wrong kind/version");
    }
    auto tileset = AssetFormat::parseTilesetPayload(tilesetAsset->payload);
    if (!tileset)
    {
        return Core::failure(std::move(tileset.error()));
    }

    std::array<bool, 65536> knownLocalIds{};
    for (Core::u32 index = 0; index < tileset->tileCount; ++index)
    {
        const auto tile = tileset->tile(index);
        if (!tile || tile->localId == AssetFormat::TileMapWire::EmptyTileId || knownLocalIds[tile->localId])
        {
            return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                 "tilemap Tileset dependency has an invalid or duplicate local tile id");
        }
        knownLocalIds[tile->localId] = true;
    }

    Core::u32 chunkRefCount = 0;
    for (Core::u16 layerIndex = 0; layerIndex < tileMap->layerCount; ++layerIndex)
    {
        const auto layer = tileMap->layerAt(layerIndex);
        if (!layer)
        {
            return Core::failure(AssetErrorCode::CatalogEntryMismatch,
                                 "tilemap layer disappeared after payload validation");
        }
        if (layer->kind != AssetFormat::TileMapLayerKind::Tile)
        {
            continue;
        }
        chunkRefCount += layer->chunkRefCount;
        for (Core::u32 chunkIndex = 0; chunkIndex < layer->chunkRefCount; ++chunkIndex)
        {
            const auto ref = layer->chunkRefAt(chunkIndex);
            if (!ref)
            {
                return Core::failure(AssetErrorCode::CatalogEntryMismatch,
                                     "tilemap chunk ref disappeared after payload validation");
            }
            const auto dependency = std::find_if(
                tileMapAsset.dependencies.begin(), tileMapAsset.dependencies.end(),
                [assetId = ref->chunkAssetId](const AssetFormat::CookedAssetWriteDependency& candidate) {
                    return candidate.assetId == assetId &&
                           candidate.expectedKind == AssetFormat::AssetKind::TileMapChunk &&
                           candidate.flags == (AssetFormat::DependencyFlags::Required |
                                               AssetFormat::DependencyFlags::Deferred);
                });
            if (dependency == tileMapAsset.dependencies.end())
            {
                return Core::failure(AssetErrorCode::CatalogEntryMismatch,
                                     "tilemap chunk ref is missing a deferred chunk dependency");
            }
            const CookAssetValidationView* chunkAsset = findCookAsset(assets, ref->chunkAssetId);
            if (chunkAsset == nullptr || chunkAsset->assetKind != AssetFormat::AssetKind::TileMapChunk ||
                chunkAsset->assetTypeVersion != AssetFormat::TileMapChunkWire::SchemaVersion)
            {
                return Core::failure(AssetErrorCode::CatalogEntryMismatch,
                                     "tilemap chunk dependency is missing or has the wrong kind/version");
            }
            auto chunk = AssetFormat::parseTileMapChunkPayload(chunkAsset->payload);
            if (!chunk)
            {
                return Core::failure(std::move(chunk.error()));
            }
            if (chunk->parentTileMapId != tileMapAsset.assetId || chunk->layerId != layer->stableLayerId ||
                chunk->chunkX != ref->chunkX || chunk->chunkY != ref->chunkY ||
                chunk->widthCells != ref->widthCells || chunk->heightCells != ref->heightCells ||
                chunk->nonEmptyCount != ref->nonEmptyCount)
            {
                return Core::failure(AssetErrorCode::CatalogEntryMismatch,
                                     "tilemap chunk payload does not match its root chunk ref");
            }
            for (Core::u16 y = 0; y < chunk->heightCells; ++y)
            {
                for (Core::u16 x = 0; x < chunk->widthCells; ++x)
                {
                    const auto localId = chunk->cellAt(x, y);
                    if (!localId || (*localId != AssetFormat::TileMapWire::EmptyTileId && !knownLocalIds[*localId]))
                    {
                        return Core::failure(AssetErrorCode::CatalogEntryMismatch,
                                             "tilemap tile chunk references an unknown Tileset local id");
                    }
                }
            }
        }
    }
    if (chunkRefCount != deferredChunkDependencyCount)
    {
        return Core::failure(AssetErrorCode::CatalogEntryMismatch,
                             "tilemap deferred chunk dependency count does not match chunk refs");
    }
    return Core::success();
}

[[nodiscard]] Core::Status validateShaderCookAsset(const CookAssetValidationView& asset)
{
    if (asset.assetTypeVersion != AssetFormat::ShaderWire::SchemaVersion)
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                             "Shader requires the current asset version");
    }
    auto shader = AssetFormat::parseShaderPayload(asset.payload);
    if (!shader)
    {
        return Core::failure(std::move(shader.error()).withContext("validateShaderCookAsset", "recook shader"));
    }
    return Core::success();
}

[[nodiscard]] Core::Status validateCookAssets(std::span<const CookAssetValidationView> assets)
{
    for (const auto& asset : assets)
    {
        Core::Status status = Core::success();
        switch (asset.assetKind)
        {
        case AssetFormat::AssetKind::Shader:
            status = validateShaderCookAsset(asset);
            break;
        case AssetFormat::AssetKind::Font:
            status = validateBitmapFontCookAsset(asset, assets);
            break;
        case AssetFormat::AssetKind::TileMap:
            status = validateTileMapCookAsset(asset, assets);
            break;
        default:
            continue;
        }
        if (!status)
        {
            const auto id = asset.assetId.canonicalText();
            return Core::failure(std::move(status.error()).withContext("assetId", {id.data(), id.size()}));
        }
    }
    return Core::success();
}

[[nodiscard]] Core::Status validateCookedGraph(std::span<const std::byte> bytes,
                                               CatalogFileLoadConfig config)
{
    if (config.maxFileBytes == 0U || config.maxFileBytes > AssetFormat::Wire::MaxManifestFileBytes ||
        bytes.size() > config.maxFileBytes)
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig, "invalid or exceeded manifest byte budget");
    }
    auto manifest = AssetFormat::parseCookedManifestView(bytes, config.manifestLimits);
    if (!manifest) return Core::failure(std::move(manifest.error()));
    if (!config.catalog.memoryResource) config.catalog.memoryResource = std::pmr::new_delete_resource();
    auto graph = CatalogSnapshot::Create(*manifest, config.catalog);
    if (!graph) return Core::failure(std::move(graph.error()));
    return Core::success();
}

enum class CookOutput { Manifest, Package, DirtyObjects };

[[nodiscard]] Core::Result<CookedPackage> cookPackageInternal(const CatalogCookRequest& request,
                                                               CookOutput output,
                                                               CatalogFileLoadConfig limits = {})
try
{
    const bool completePackage = output != CookOutput::DirtyObjects;
    if (request.assets.empty())
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig, "cook request requires at least one asset");
    }
    if (request.targetPlatform == AssetFormat::TargetPlatform::Invalid)
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig, "cook request requires target platform");
    }

    if (request.assets.size() > AssetFormat::Wire::MaxManifestEntries)
    {
        return Core::failure(AssetFormat::AssetFormatErrorCode::SizeLimitExceeded, "too many cook entries");
    }
    // Borrow the immutable request only until the cooked bytes and manifest are written.
    std::vector<CookAssetValidationView> sorted;
    sorted.reserve(request.assets.size());
    for (const auto& asset : request.assets)
    {
        sorted.push_back({asset.assetKind, asset.assetId, asset.assetTypeVersion,
                          asset.payload, asset.dependencies});
    }
    std::ranges::sort(sorted, {}, &CookAssetValidationView::assetId);
    for (Tina::Core::usize index = 1; index < sorted.size(); ++index)
    {
        if (!(sorted[index - 1U].assetId < sorted[index].assetId))
        {
            return Core::failure(AssetErrorCode::InvalidCatalogConfig, "duplicate AssetId in cook request");
        }
    }
    // Dependency streams must be strictly increasing AssetId (manifest + cooked validation).
    Core::u32 dependencyCount = 0;
    for (const auto& asset : sorted)
    {
        if (asset.dependencies.size() > AssetFormat::Wire::MaxManifestDependencies - dependencyCount)
        {
            return Core::failure(AssetFormat::AssetFormatErrorCode::SizeLimitExceeded, "too many cook dependencies");
        }
        dependencyCount += static_cast<Core::u32>(asset.dependencies.size());
        for (Tina::Core::usize depIndex = 1; depIndex < asset.dependencies.size(); ++depIndex)
        {
            if (!(asset.dependencies[depIndex - 1U].assetId < asset.dependencies[depIndex].assetId))
            {
                return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                     "cook dependency AssetIds must be strictly increasing");
            }
        }
    }
    // Incremental staging validates the merged dirty and clean views before publication.
    if (completePackage)
    {
        if (auto status = validateCookAssets(sorted); !status)
        {
            return Core::failure(std::move(status.error()).withContext("cookCatalogPackage", "validateAssets"));
        }
    }

    CookedPackage package{};
    if (output != CookOutput::Manifest)
    {
        package.objectStorage.reserve(sorted.size());
        package.objectViews.reserve(sorted.size());
    }
    std::vector<AssetFormat::CookedManifestWriteEntry> entries;
    if (completePackage) entries.reserve(sorted.size());

    for (const auto& asset : sorted)
    {
        if (!asset.assetId || asset.assetKind == AssetFormat::AssetKind::Invalid)
        {
            return Core::failure(AssetErrorCode::InvalidCatalogConfig, "cook asset requires id and kind");
        }
        const AssetFormat::CookedAssetWriteDesc desc{
            .assetKind = asset.assetKind,
            .assetTypeVersion = asset.assetTypeVersion,
            .targetPlatform = request.targetPlatform,
            .assetId = asset.assetId,
            .dependencies = asset.dependencies,
            .payload = asset.payload,
        };
        AssetFormat::CookedAssetHeader header{};
        if (output == CookOutput::Manifest)
        {
            auto planned = AssetFormat::planCookedAsset(desc);
            if (!planned) return Core::failure(std::move(planned.error()).withContext("cookCatalogPackage", "planAsset"));
            header = *planned;
        }
        else
        {
            auto cooked = AssetFormat::writeCookedAssetBytes(desc, &header);
            if (!cooked) return Core::failure(std::move(cooked.error()).withContext("cookCatalogPackage", "writeAsset"));
            package.objectStorage.push_back(std::move(*cooked));
            package.objectViews.push_back({asset.assetKind, asset.assetId, package.objectStorage.back()});
            if (!completePackage) continue;
        }
        entries.push_back(AssetFormat::CookedManifestWriteEntry{
            .assetId = asset.assetId,
            .contentHash = header.contentHash,
            .assetKind = asset.assetKind,
            .assetTypeVersion = asset.assetTypeVersion,
            .cookedFileBytes = header.fileBytes,
            .dependencies = asset.dependencies,
        });
    }
    // Dirty assets may depend on retained objects. Only the merged graph is meaningful.
    if (!completePackage) return package;

    auto manifest = AssetFormat::writeCookedManifestBytes(AssetFormat::CookedManifestWriteDesc{
        .targetPlatform = request.targetPlatform,
        .entries = entries,
    });
    if (!manifest)
    {
        return Core::failure(std::move(manifest.error()).withContext("cookCatalogPackage", "writeManifest"));
    }

    if (auto status = validateCookedGraph(*manifest, limits); !status)
    {
        return Core::failure(std::move(status.error()).withContext("cookCatalogPackage", "validateDependencies"));
    }
    package.summary = CatalogCookResult{
        .entryCount = static_cast<Core::u32>(sorted.size()),
        .dependencyCount = dependencyCount,
        .manifestBytes = std::move(*manifest),
    };
    return package;
}
catch (const std::bad_alloc&)
{
    return Core::failure(AssetErrorCode::AllocationFailed, "catalog cook allocation failed");
}

[[nodiscard]] Core::Status publishStage(
    std::string_view operation, std::string_view stagingRootUtf8, std::span<const std::byte> manifest,
    std::span<const CatalogPackageObjectBlob> objects, Core::CancellationToken cancellation)
{
    if (auto stopped = Detail::checkStopped(cancellation); !stopped)
        return Core::failure(std::move(stopped.error()).withContext(operation, "createStage"));
    if (auto created = createFreshStageRoot(stagingRootUtf8); !created)
        return Core::failure(std::move(created.error()).withContext(operation, "createStage"));

    auto published = Detail::publishCatalogPackage(stagingRootUtf8, DefaultCatalogPackageRelativePath,
        manifest, objects, {}, [cancellation](std::string_view phase) -> Core::Status {
            if (auto stopped = Detail::checkStopped(cancellation); !stopped)
                return Core::failure(std::move(stopped.error()).withContext("publishCatalogPackage", phase));
            return Core::success();
        });
    if (!published)
        return Core::failure(std::move(published.error()).withContext(operation, "publish"));
    return Core::success();
}

// Call only after the synchronous writer and its input owners have gone out of
// scope. Validation reads the new mapping, never the in-memory cooked objects.
[[nodiscard]] Core::Result<CatalogSnapshot> validatePublishedStage(
    std::string_view operation, std::string_view stagingRootUtf8, CatalogPackageOpenConfig config,
    Core::CancellationToken cancellation)
try
{
    // Cancellation can race the atomic replacement. Only the stage owner can roll back a complete package.
    if (auto stopped = Detail::checkStopped(cancellation); !stopped)
        return Core::failure(std::move(stopped.error()).withContext(operation, "validate"));
    config.packageRelativePath = DefaultCatalogPackageRelativePath;
    config.objectValidation = CatalogObjectValidation::OnOpen;
    config.validation.verifyContent = true;
    auto catalog = Detail::CatalogPackageValidator::open(stagingRootUtf8, config,
                                                         Detail::importValidationCheckpoint(cancellation));
    if (!catalog)
        return Core::failure(std::move(catalog.error()).withContext(operation, "validate"));
    return catalog;
}
catch (const std::bad_alloc&)
{
    return Core::failure(AssetErrorCode::AllocationFailed, "staged catalog validation allocation failed");
}

} // namespace

Core::Result<CatalogCookResult> cookCatalogPackage(const CatalogCookRequest& request)
{
    auto package = cookPackageInternal(request, CookOutput::Manifest);
    if (!package)
    {
        return Core::failure(std::move(package.error()));
    }
    return std::move(package->summary);
}

Core::Status cookAndPublishCatalogPackage(std::string_view catalogRootUtf8, const CatalogCookRequest& request)
{
    auto package = cookPackageInternal(request, CookOutput::Package);
    if (!package)
    {
        return Core::failure(std::move(package.error()));
    }
    return publishCatalogPackage(catalogRootUtf8, DefaultCatalogPackageRelativePath, package->summary.manifestBytes,
                                 package->objectViews);
}

Core::Result<CatalogSnapshot>
cookAndStageCatalogPackage(std::string_view stagingRootUtf8, const CatalogCookRequest& request,
                           CatalogPackageStageConfig config)
{
    return Detail::cookAndStageCatalogPackage(stagingRootUtf8, request, config, {});
}

Core::Result<CatalogSnapshot> Detail::cookAndStageCatalogPackage(
    std::string_view stagingRootUtf8, const CatalogCookRequest& request,
    CatalogPackageStageConfig config, Core::CancellationToken cancellation)
{
    if (config.validation.manifest.catalog.memoryResource == nullptr)
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                             "catalog staging validation requires a memory resource");
    }

    constexpr std::string_view operation = "cookAndStageCatalogPackage";
    {
        auto package = cookPackageInternal(request, CookOutput::Package, config.validation.manifest);
        if (!package)
            return Core::failure(std::move(package.error()).withContext(operation, "cook"));
        if (auto status = publishStage(operation, stagingRootUtf8, package->summary.manifestBytes,
                                       package->objectViews, cancellation); !status)
            return Core::failure(std::move(status.error()));
    }
    return validatePublishedStage(operation, stagingRootUtf8, config.validation, cancellation);
}

Core::Result<CatalogSnapshot>
cookAndStageIncrementalCatalogPackage(std::string_view stagingRootUtf8,
                                      std::string_view baselineRootUtf8,
                                      const CatalogSnapshot& baseline,
                                      std::span<const Core::AssetId> cleanAssetIds,
                                      const CatalogCookRequest& dirtyRequest,
                                      CatalogPackageStageConfig config)
{
    return Detail::cookAndStageIncrementalCatalogPackage(stagingRootUtf8, baselineRootUtf8, baseline,
                                                        cleanAssetIds, dirtyRequest, config, {});
}

Core::Result<CatalogSnapshot> Detail::cookAndStageIncrementalCatalogPackage(
    std::string_view stagingRootUtf8, std::string_view baselineRootUtf8,
    const CatalogSnapshot& baseline, std::span<const Core::AssetId> cleanAssetIds,
    const CatalogCookRequest& dirtyRequest, CatalogPackageStageConfig config,
    Core::CancellationToken cancellation)
{
    if (config.validation.manifest.catalog.memoryResource == nullptr)
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                             "incremental catalog staging requires validation memory resources");
    }
    if (stagingRootUtf8.empty() || !Core::isStrictUtf8WithoutNul(stagingRootUtf8))
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                             "incremental catalog staging root is invalid");
    }
    if (dirtyRequest.targetPlatform == AssetFormat::TargetPlatform::Invalid)
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                             "incremental catalog staging requires target platform");
    }
    if (!cleanAssetIds.empty() &&
        (!baseline || baselineRootUtf8.empty() || !Core::isStrictUtf8WithoutNul(baselineRootUtf8)))
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                             "incremental catalog staging requires a valid baseline package");
    }
    if (cleanAssetIds.empty() && dirtyRequest.assets.empty() &&
        (!baseline || baselineRootUtf8.empty() ||
         !Core::isStrictUtf8WithoutNul(baselineRootUtf8)))
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                             "empty incremental catalog staging requires a valid baseline package");
    }
    if (!baselineRootUtf8.empty())
    {
        if (const auto status = validateStageOutsideBaseline(stagingRootUtf8, baselineRootUtf8);
            !status)
        {
            return Core::failure(status.error());
        }
    }

    if (cleanAssetIds.size() > AssetFormat::Wire::MaxManifestEntries ||
        dirtyRequest.assets.size() > AssetFormat::Wire::MaxManifestEntries - cleanAssetIds.size())
    {
        return Core::failure(AssetFormat::AssetFormatErrorCode::SizeLimitExceeded,
                             "too many incremental cook entries");
    }
    constexpr std::string_view operation = "cookAndStageIncrementalCatalogPackage";
    try
    {
        std::vector<Core::AssetId> sortedCleanIds(cleanAssetIds.begin(), cleanAssetIds.end());
        std::sort(sortedCleanIds.begin(), sortedCleanIds.end());
        for (Tina::Core::usize index = 0; index < sortedCleanIds.size(); ++index)
        {
            if (!sortedCleanIds[index])
            {
                return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                     "clean catalog asset id is invalid");
            }
            if (index > 0U && !(sortedCleanIds[index - 1U] < sortedCleanIds[index]))
            {
                return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                     "duplicate clean AssetId in incremental catalog request");
            }
        }

        std::optional<CookedPackage> dirtyPackage;
        if (!dirtyRequest.assets.empty())
        {
            auto cooked = cookPackageInternal(dirtyRequest, CookOutput::DirtyObjects);
            if (!cooked)
            {
                return Core::failure(
                    std::move(cooked.error()).withContext(operation, "cookDirty"));
            }
            dirtyPackage.emplace(std::move(*cooked));
        }

        std::vector<CookedAssetFile> cleanObjectStorage;
        cleanObjectStorage.reserve(sortedCleanIds.size());
        std::vector<IncrementalCookEntry> entries;
        entries.reserve(sortedCleanIds.size() + dirtyRequest.assets.size());

        auto cleanLoadConfig = config.validation.validation.file;
        cleanLoadConfig.verifyContentHash = true;
        auto checkpoint = Detail::importValidationCheckpoint(cancellation);
        for (const Core::AssetId cleanAssetId : sortedCleanIds)
        {
            const auto entryIndex = baseline.find(cleanAssetId);
            if (!entryIndex)
            {
                return Core::failure(Core::CoreErrorCode::NotFound,
                                     "clean AssetId is not present in the baseline catalog");
            }
            const auto baselineEntry = baseline.entry(*entryIndex);
            if (!baselineEntry)
            {
                return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                     "baseline catalog entry is missing after find");
            }

            auto cleanObject = Detail::CookedAssetLoader::fromCatalog(baseline, cleanAssetId,
                                                                      cleanLoadConfig, &checkpoint);
            if (!cleanObject)
            {
                return Core::failure(std::move(cleanObject.error()).withContext(
                    operation, "loadCleanObject"));
            }
            if (cleanObject->header().targetPlatform != dirtyRequest.targetPlatform)
            {
                return Core::failure(AssetErrorCode::CatalogEntryMismatch,
                                     "clean and dirty catalog target platforms do not match");
            }
            std::vector<AssetFormat::CookedAssetWriteDependency> dependencies;
            dependencies.reserve(baselineEntry->dependencyCount);
            for (Core::u32 dependencyIndex = 0; dependencyIndex < baselineEntry->dependencyCount;
                 ++dependencyIndex)
            {
                const auto baselineDependency = baseline.dependency(*entryIndex, dependencyIndex);
                if (!baselineDependency)
                {
                    return Core::failure(AssetErrorCode::CatalogEntryMismatch, "baseline dependency is missing");
                }
                dependencies.push_back(AssetFormat::CookedAssetWriteDependency{
                    .assetId = baselineDependency->assetId,
                    .expectedKind = baselineDependency->expectedKind,
                    .flags = baselineDependency->flags,
                });
            }

            // Retain immutable package views; do not copy every clean object into a
            // second archive-sized staging heap or reparse its dependency table.
            cleanObjectStorage.push_back(std::move(*cleanObject));
            entries.push_back(IncrementalCookEntry{
                .assetKind = baselineEntry->assetKind,
                .assetId = baselineEntry->assetId,
                .assetTypeVersion = baselineEntry->assetTypeVersion,
                .contentHash = baselineEntry->contentHash,
                .payload = cleanObjectStorage.back().payload(),
                .objectBytes = cleanObjectStorage.back().bytes(),
                .dependencies = std::move(dependencies),
            });
        }

        if (dirtyPackage)
        {
            for (const CatalogPackageObjectBlob& object : dirtyPackage->objectViews)
            {
                auto view = AssetFormat::parseCookedAssetView(object.bytes);
                if (!view)
                {
                    return Core::failure(std::move(view.error()).withContext(
                        operation, "parseDirtyObject"));
                }
                std::vector<AssetFormat::CookedAssetWriteDependency> dependencies;
                dependencies.reserve(view->header().dependencyCount);
                for (Core::u32 dependencyIndex = 0; dependencyIndex < view->header().dependencyCount;
                     ++dependencyIndex)
                {
                    const auto dependency = view->dependency(dependencyIndex);
                    if (!dependency)
                    {
                        return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                             "dirty cooked object dependency is missing after parse");
                    }
                    dependencies.push_back(AssetFormat::CookedAssetWriteDependency{
                        .assetId = dependency->assetId,
                        .expectedKind = dependency->expectedKind,
                        .flags = dependency->flags,
                    });
                }
                entries.push_back(IncrementalCookEntry{
                    .assetKind = view->header().assetKind,
                    .assetId = view->header().assetId,
                    .assetTypeVersion = view->header().assetTypeVersion,
                    .contentHash = view->header().contentHash,
                    .payload = view->payload(),
                    .objectBytes = object.bytes,
                    .dependencies = std::move(dependencies),
                });
            }
        }

        std::sort(entries.begin(), entries.end(), [](const IncrementalCookEntry& left,
                                                     const IncrementalCookEntry& right) {
            return left.assetId < right.assetId;
        });
        for (Tina::Core::usize index = 0; index < entries.size(); ++index)
        {
            if (index > 0U && !(entries[index - 1U].assetId < entries[index].assetId))
            {
                return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                     "clean and dirty incremental assets contain duplicate AssetId");
            }
            for (Tina::Core::usize dependencyIndex = 1; dependencyIndex < entries[index].dependencies.size();
                 ++dependencyIndex)
            {
                if (!(entries[index].dependencies[dependencyIndex - 1U].assetId <
                      entries[index].dependencies[dependencyIndex].assetId))
                {
                    return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                         "incremental catalog dependency AssetIds must be strictly increasing");
                }
            }
        }

        std::vector<CookAssetValidationView> validationViews;
        validationViews.reserve(entries.size());
        for (const IncrementalCookEntry& entry : entries)
        {
            validationViews.push_back(CookAssetValidationView{
                .assetKind = entry.assetKind,
                .assetId = entry.assetId,
                .assetTypeVersion = entry.assetTypeVersion,
                .payload = entry.payload,
                .dependencies = entry.dependencies,
            });
        }
        if (auto status = validateCookAssets(validationViews); !status)
        {
            return Core::failure(std::move(status.error()).withContext(
                operation, "validateAssets"));
        }

        std::vector<AssetFormat::CookedManifestWriteEntry> manifestEntries;
        manifestEntries.reserve(entries.size());
        std::vector<CatalogPackageObjectBlob> objectViews;
        objectViews.reserve(entries.size());
        for (const IncrementalCookEntry& entry : entries)
        {
            manifestEntries.push_back(AssetFormat::CookedManifestWriteEntry{
                .assetId = entry.assetId,
                .contentHash = entry.contentHash,
                .assetKind = entry.assetKind,
                .assetTypeVersion = entry.assetTypeVersion,
                .cookedFileBytes = entry.objectBytes.size(),
                .dependencies = entry.dependencies,
            });
            objectViews.push_back(CatalogPackageObjectBlob{
                .assetKind = entry.assetKind,
                .assetId = entry.assetId,
                .bytes = entry.objectBytes,
            });
        }

        auto manifestBytes = AssetFormat::writeCookedManifestBytes(AssetFormat::CookedManifestWriteDesc{
            .targetPlatform = dirtyRequest.targetPlatform,
            .entries = manifestEntries,
        });
        if (!manifestBytes)
        {
            return Core::failure(std::move(manifestBytes.error()).withContext(
                operation, "writeManifest"));
        }

        if (auto status = validateCookedGraph(*manifestBytes, config.validation.manifest); !status)
        {
            return Core::failure(std::move(status.error()).withContext(
                operation, "validateDependencies"));
        }

        if (auto status = publishStage(operation, stagingRootUtf8, *manifestBytes, objectViews, cancellation); !status)
            return Core::failure(std::move(status.error()));
    } catch (const std::bad_alloc&)
    {
        return Core::failure(AssetErrorCode::AllocationFailed,
                             "incremental catalog staging allocation failed");
    }
    return validatePublishedStage(operation, stagingRootUtf8, config.validation, cancellation);
}

namespace {

[[nodiscard]] Core::Result<AssetFormat::TargetPlatform>
parseCatalogCookRecipeTargetPlatformInternal(std::string_view recipeText)
{
    AssetFormat::TargetPlatform targetPlatform = AssetFormat::TargetPlatform::Invalid;
    Tina::Core::usize cursor = 0;
    while (cursor <= recipeText.size())
    {
        const auto end = recipeText.find('\n', cursor);
        auto lineView = recipeText.substr(
            cursor, end == std::string_view::npos ? std::string_view::npos : end - cursor);
        if (!lineView.empty() && lineView.back() == '\r')
        {
            lineView.remove_suffix(1);
        }
        cursor = end == std::string_view::npos ? recipeText.size() + 1 : end + 1;

        const auto line = trim(lineView);
        if (line.empty() || line[0] == '#')
        {
            continue;
        }
        const auto tokens = splitWs(line);
        if (!tokens.empty() && tokens[0] == "platform" &&
            (tokens.size() != 2 || !isKnownPlatformName(tokens[1], targetPlatform)))
        {
            return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                 "invalid platform line in recipe");
        }
    }
    if (targetPlatform == AssetFormat::TargetPlatform::Invalid)
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                             "catalog recipe requires a platform line");
    }
    return targetPlatform;
}

[[nodiscard]] Core::Result<CatalogCookRequest>
parseCatalogCookRecipeInternal(std::string_view recipeText,
                               std::string_view baseDirectoryUtf8,
                               const RecipeSourceCaptureContext* sourceCapture)
{
    CatalogCookRequest request{};
    std::pmr::unsynchronized_pool_resource memory;
    std::vector<PendingRecipeTexture> pendingTextures;

    // Multi-line builders for tileset/tilemap.
    enum class MultiState : Core::u8 { None, Tileset, TileMap };
    enum class TileMapBlockState : Core::u8 { None, TileLayer, ObjectLayer };
    struct PendingTileMapProperty final {
        std::string key{};
        std::string value{};
    };
    struct PendingTileMapObject final {
        Core::u32 stableObjectId = 0;
        AssetFormat::TileMapObjectKind kind = AssetFormat::TileMapObjectKind::Point;
        bool visible = true;
        std::string name{};
        float x = 0.0f;
        float y = 0.0f;
        float width = 0.0f;
        float height = 0.0f;
        std::vector<PendingTileMapProperty> properties{};
    };
    struct PendingTileMapLayer final {
        Core::u32 stableLayerId = 0;
        AssetFormat::TileMapLayerKind kind = AssetFormat::TileMapLayerKind::Tile;
        bool visible = true;
        std::string name{};
        std::vector<PendingTileMapProperty> properties{};
        std::vector<Core::u16> tiles{};
        std::vector<PendingTileMapObject> objects{};
        Core::u32 rowCount = 0;
    };
    MultiState multi = MultiState::None;
    TileMapBlockState tileMapBlock = TileMapBlockState::None;
    Core::AssetId pendingTilesetId{};
    Core::AssetId pendingTilesetTextureId{};
    Core::u16 pendingTilePxW = 0;
    Core::u16 pendingTilePxH = 0;
    std::vector<AssetFormat::TilesetTileDesc> pendingTiles{};
    Core::AssetId pendingMapId{};
    Core::AssetId pendingMapTilesetId{};
    Core::u32 pendingMapW = 0;
    Core::u32 pendingMapH = 0;
    float pendingCellSize = 1.0f;
    std::vector<PendingTileMapLayer> pendingMapLayers{};

    auto flushTileset = [&]() -> Core::Status {
        if (multi != MultiState::Tileset)
        {
            return Core::success();
        }
        if (pendingTiles.empty())
        {
            return Core::failure(AssetErrorCode::InvalidCatalogConfig, "tileset requires at least one tile line");
        }
        auto payload = AssetFormat::writeTilesetPayloadBytes(AssetFormat::TilesetPayloadDesc{
            .tilePixelWidth = pendingTilePxW,
            .tilePixelHeight = pendingTilePxH,
            .tiles = pendingTiles,
            .textureId = pendingTilesetTextureId,
        });
        if (!payload)
        {
            return Core::failure(std::move(payload.error()));
        }
        CatalogCookAssetSpec asset{
            .assetKind = AssetFormat::AssetKind::Tileset,
            .assetId = pendingTilesetId,
            .assetTypeVersion = AssetFormat::TilesetWire::SchemaVersion,
            .payload = std::move(*payload),
        };
        asset.dependencies.push_back(AssetFormat::CookedAssetWriteDependency{
            .assetId = pendingTilesetTextureId,
            .expectedKind = AssetFormat::AssetKind::Texture2D,
            .flags = AssetFormat::DependencyFlags::Required,
        });
        request.assets.push_back(std::move(asset));
        multi = MultiState::None;
        pendingTiles.clear();
        return Core::success();
    };

    auto flushTileMap = [&]() -> Core::Status {
        if (multi != MultiState::TileMap)
        {
            return Core::success();
        }
        if (tileMapBlock != TileMapBlockState::None)
        {
            return Core::failure(AssetErrorCode::InvalidCatalogConfig, "tilemap layer must end before endtilemap");
        }
        if (pendingMapLayers.empty())
        {
            return Core::failure(AssetErrorCode::InvalidCatalogConfig, "tilemap requires at least one layer");
        }

        std::vector<std::vector<AssetFormat::TileMapPropertyDesc>> layerProperties;
        std::vector<std::vector<std::vector<AssetFormat::TileMapPropertyDesc>>> objectProperties;
        std::vector<std::vector<AssetFormat::TileMapObjectDesc>> layerObjects;
        std::vector<std::vector<AssetFormat::TileMapChunkRefDesc>> layerChunkRefs;
        std::vector<AssetFormat::TileMapLayerDesc> layers;
        std::vector<CatalogCookAssetSpec> chunkAssets;
        layerProperties.reserve(pendingMapLayers.size());
        objectProperties.reserve(pendingMapLayers.size());
        layerObjects.reserve(pendingMapLayers.size());
        layers.reserve(pendingMapLayers.size());
        layerChunkRefs.reserve(pendingMapLayers.size());
        chunkAssets.reserve(pendingMapLayers.size() * 4U);
        constexpr Core::u16 RecipeChunkSize = 16U;
        for (Tina::Core::usize pendingLayerIndex = 0; pendingLayerIndex < pendingMapLayers.size(); ++pendingLayerIndex)
        {
            const PendingTileMapLayer& pendingLayer = pendingMapLayers[pendingLayerIndex];
            if (pendingLayer.kind == AssetFormat::TileMapLayerKind::Tile && pendingLayer.rowCount != pendingMapH)
            {
                return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                     "tile layer row count does not match tilemap height");
            }

            layerProperties.emplace_back();
            auto& properties = layerProperties.back();
            properties.reserve(pendingLayer.properties.size());
            for (const PendingTileMapProperty& property : pendingLayer.properties)
            {
                properties.push_back(AssetFormat::TileMapPropertyDesc{
                    .key = property.key,
                    .value = property.value,
                });
            }

            layerChunkRefs.emplace_back();
            auto& chunkRefs = layerChunkRefs.back();

            if (pendingLayer.kind == AssetFormat::TileMapLayerKind::Tile)
            {
                const Core::u32 chunkCountX = (pendingMapW + RecipeChunkSize - 1U) / RecipeChunkSize;
                const Core::u32 chunkCountY = (pendingMapH + RecipeChunkSize - 1U) / RecipeChunkSize;
                for (Core::u32 chunkY = 0; chunkY < chunkCountY; ++chunkY)
                {
                    for (Core::u32 chunkX = 0; chunkX < chunkCountX; ++chunkX)
                    {
                        const Core::u32 originX = chunkX * RecipeChunkSize;
                        const Core::u32 originY = chunkY * RecipeChunkSize;
                        const Core::u16 widthCells = static_cast<Core::u16>((std::min)(static_cast<Core::u32>(RecipeChunkSize), pendingMapW - originX));
                        const Core::u16 heightCells = static_cast<Core::u16>((std::min)(static_cast<Core::u32>(RecipeChunkSize), pendingMapH - originY));
                        std::vector<Core::u16> chunkCells;
                        chunkCells.reserve(static_cast<Tina::Core::usize>(widthCells) * heightCells);
                        Core::u32 nonEmptyCount = 0;
                        for (Core::u16 localY = 0; localY < heightCells; ++localY)
                        {
                            for (Core::u16 localX = 0; localX < widthCells; ++localX)
                            {
                                const Core::u16 cell = pendingLayer.tiles[(originY + localY) * pendingMapW + originX + localX];
                                chunkCells.push_back(cell);
                                nonEmptyCount += cell != AssetFormat::TileMapWire::EmptyTileId ? 1U : 0U;
                            }
                        }
                        if (nonEmptyCount == 0U)
                        {
                            continue;
                        }
                        auto chunkId = AssetFormat::deriveTileMapChunkAssetId(
                            pendingMapId, pendingLayer.stableLayerId, chunkX, chunkY);
                        if (!chunkId)
                        {
                            return Core::failure(std::move(chunkId.error()));
                        }
                        auto chunkPayload = AssetFormat::writeTileMapChunkPayloadBytes(AssetFormat::TileMapChunkPayloadDesc{
                            .parentTileMapId = pendingMapId,
                            .layerId = pendingLayer.stableLayerId,
                            .chunkX = chunkX,
                            .chunkY = chunkY,
                            .widthCells = widthCells,
                            .heightCells = heightCells,
                            .cells = chunkCells,
                        });
                        if (!chunkPayload)
                        {
                            return Core::failure(std::move(chunkPayload.error()));
                        }
                        chunkRefs.push_back(AssetFormat::TileMapChunkRefDesc{
                            .chunkX = chunkX,
                            .chunkY = chunkY,
                            .widthCells = widthCells,
                            .heightCells = heightCells,
                            .nonEmptyCount = nonEmptyCount,
                            .chunkAssetId = *chunkId,
                        });
                        chunkAssets.push_back(CatalogCookAssetSpec{
                            .assetKind = AssetFormat::AssetKind::TileMapChunk,
                            .assetId = *chunkId,
                            .assetTypeVersion = AssetFormat::TileMapChunkWire::SchemaVersion,
                            .payload = std::move(*chunkPayload),
                        });
                    }
                }
            }
            objectProperties.emplace_back();
            layerObjects.emplace_back();
            auto& ownedObjectProperties = objectProperties.back();
            auto& objects = layerObjects.back();
            ownedObjectProperties.reserve(pendingLayer.objects.size());
            objects.reserve(pendingLayer.objects.size());
            for (const PendingTileMapObject& pendingObject : pendingLayer.objects)
            {
                ownedObjectProperties.emplace_back();
                auto& objectPropertyViews = ownedObjectProperties.back();
                objectPropertyViews.reserve(pendingObject.properties.size());
                for (const PendingTileMapProperty& property : pendingObject.properties)
                {
                    objectPropertyViews.push_back(AssetFormat::TileMapPropertyDesc{
                        .key = property.key,
                        .value = property.value,
                    });
                }
                objects.push_back(AssetFormat::TileMapObjectDesc{
                    .stableObjectId = pendingObject.stableObjectId,
                    .kind = pendingObject.kind,
                    .visible = pendingObject.visible,
                    .name = pendingObject.name,
                    .x = pendingObject.x,
                    .y = pendingObject.y,
                    .width = pendingObject.width,
                    .height = pendingObject.height,
                    .properties = objectPropertyViews,
                });
            }
            layers.push_back(AssetFormat::TileMapLayerDesc{
                .stableLayerId = pendingLayer.stableLayerId,
                .kind = pendingLayer.kind,
                .visible = pendingLayer.visible,
                .name = pendingLayer.name,
                .properties = properties,
                .chunkRefs = chunkRefs,
                .objects = objects,
            });
        }

        auto payload = AssetFormat::writeTileMapPayloadBytes(AssetFormat::TileMapPayloadDesc{
            .widthCells = pendingMapW,
            .heightCells = pendingMapH,
            .cellSizeMeters = pendingCellSize,
            .chunkSizeCells = RecipeChunkSize,
            .layers = layers,
            .tilesetId = pendingMapTilesetId,
        });
        if (!payload)
        {
            return Core::failure(std::move(payload.error()));
        }
        CatalogCookAssetSpec asset{
            .assetKind = AssetFormat::AssetKind::TileMap,
            .assetId = pendingMapId,
            .assetTypeVersion = AssetFormat::TileMapWire::SchemaVersion,
            .payload = std::move(*payload),
        };
        asset.dependencies.push_back(AssetFormat::CookedAssetWriteDependency{
            .assetId = pendingMapTilesetId,
            .expectedKind = AssetFormat::AssetKind::Tileset,
            .flags = AssetFormat::DependencyFlags::Required,
        });
        for (const CatalogCookAssetSpec& chunkAsset : chunkAssets)
        {
            asset.dependencies.push_back(AssetFormat::CookedAssetWriteDependency{
                .assetId = chunkAsset.assetId,
                .expectedKind = AssetFormat::AssetKind::TileMapChunk,
                .flags = AssetFormat::DependencyFlags::Required | AssetFormat::DependencyFlags::Deferred,
            });
        }
        std::sort(asset.dependencies.begin(), asset.dependencies.end(),
                  [](const AssetFormat::CookedAssetWriteDependency& left,
                     const AssetFormat::CookedAssetWriteDependency& right) { return left.assetId < right.assetId; });
        request.assets.push_back(std::move(asset));
        for (CatalogCookAssetSpec& chunkAsset : chunkAssets)
        {
            request.assets.push_back(std::move(chunkAsset));
        }
        multi = MultiState::None;
        tileMapBlock = TileMapBlockState::None;
        pendingMapLayers.clear();
        return Core::success();
    };

    auto flushMulti = [&]() -> Core::Status {
        if (multi == MultiState::Tileset)
        {
            return flushTileset();
        }
        if (multi == MultiState::TileMap)
        {
            return Core::failure(AssetErrorCode::InvalidCatalogConfig, "tilemap requires explicit endtilemap");
        }
        return Core::success();
    };

    Tina::Core::usize cursor = 0;
    while (cursor <= recipeText.size())
    {
        const auto end = recipeText.find('\n', cursor);
        auto lineView = recipeText.substr(cursor, end == std::string_view::npos ? std::string_view::npos : end - cursor);
        if (!lineView.empty() && lineView.back() == '\r')
        {
            lineView.remove_suffix(1);
        }
        cursor = end == std::string_view::npos ? recipeText.size() + 1 : end + 1;

        const auto line = trim(lineView);
        if (line.empty() || line[0] == '#')
        {
            continue;
        }
        const auto tokens = splitWs(line);
        if (tokens.empty())
        {
            continue;
        }

        // Continue multi-line blocks first.
        if (multi == MultiState::Tileset && tokens[0] == "tile")
        {
            if (tokens.size() != 7)
            {
                return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                     "tile needs localId flags u0 v0 u1 v1");
            }
            Core::u32 localId = 0;
            Core::u32 flags = 0;
            AssetFormat::TilesetTileDesc tile{};
            if (!Core::parseUnsigned(tokens[1], localId) || !Core::parseUnsigned(tokens[2], flags) ||
                !parseFloatToken(tokens[3], tile.u0) || !parseFloatToken(tokens[4], tile.v0) ||
                !parseFloatToken(tokens[5], tile.u1) || !parseFloatToken(tokens[6], tile.v1) || localId > 0xFFFFU ||
                flags > 0xFFFFU)
            {
                return Core::failure(AssetErrorCode::InvalidCatalogConfig, "invalid tile fields");
            }
            tile.localId = static_cast<Core::u16>(localId);
            tile.materialFlags = static_cast<Core::u16>(flags);
            pendingTiles.push_back(tile);
            continue;
        }
        if (multi == MultiState::TileMap)
        {
            if (tokens[0] == "endtilemap")
            {
                if (tokens.size() != 1 || tileMapBlock != TileMapBlockState::None)
                {
                    return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                         "endtilemap requires all layers to be closed");
                }
                if (const auto status = flushTileMap(); !status)
                {
                    return Core::failure(status.error());
                }
                continue;
            }

            if (tokens[0] == "tilelayer" || tokens[0] == "objectlayer")
            {
                if (tileMapBlock != TileMapBlockState::None || tokens.size() != 4)
                {
                    return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                         "tilemap layer needs id visible name and no open layer");
                }
                Core::u32 layerId = 0;
                Core::u32 visible = 0;
                if (!Core::parseUnsigned(tokens[1], layerId) || !Core::parseUnsigned(tokens[2], visible) || layerId == 0 ||
                    visible > 1)
                {
                    return Core::failure(AssetErrorCode::InvalidCatalogConfig, "invalid tilemap layer fields");
                }
                PendingTileMapLayer layer{};
                layer.stableLayerId = layerId;
                layer.kind = tokens[0] == "tilelayer" ? AssetFormat::TileMapLayerKind::Tile
                                                        : AssetFormat::TileMapLayerKind::Object;
                layer.visible = visible != 0;
                layer.name = tokens[3];
                if (layer.kind == AssetFormat::TileMapLayerKind::Tile)
                {
                    layer.tiles.reserve(static_cast<Tina::Core::usize>(pendingMapW) * pendingMapH);
                    tileMapBlock = TileMapBlockState::TileLayer;
                }
                else
                {
                    tileMapBlock = TileMapBlockState::ObjectLayer;
                }
                pendingMapLayers.push_back(std::move(layer));
                continue;
            }

            if (tokens[0] == "endlayer")
            {
                if (tokens.size() != 1 || tileMapBlock == TileMapBlockState::None || pendingMapLayers.empty())
                {
                    return Core::failure(AssetErrorCode::InvalidCatalogConfig, "endlayer has no open tilemap layer");
                }
                const PendingTileMapLayer& layer = pendingMapLayers.back();
                if (layer.kind == AssetFormat::TileMapLayerKind::Tile && layer.rowCount != pendingMapH)
                {
                    return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                         "tile layer row count does not match tilemap height");
                }
                tileMapBlock = TileMapBlockState::None;
                continue;
            }

            if (tileMapBlock == TileMapBlockState::None || pendingMapLayers.empty())
            {
                return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                     "tilemap content must be inside tilelayer or objectlayer");
            }
            PendingTileMapLayer& layer = pendingMapLayers.back();
            if (tokens[0] == "property")
            {
                if (tokens.size() != 3)
                {
                    return Core::failure(AssetErrorCode::InvalidCatalogConfig, "property needs key value");
                }
                layer.properties.push_back(PendingTileMapProperty{.key = tokens[1], .value = tokens[2]});
                continue;
            }
            if (tileMapBlock == TileMapBlockState::TileLayer && tokens[0] == "row")
            {
                if (tokens.size() != 1U + pendingMapW)
                {
                    return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                         "row width does not match tilemap width");
                }
                if (layer.rowCount >= pendingMapH)
                {
                    return Core::failure(AssetErrorCode::InvalidCatalogConfig, "too many tilemap rows");
                }
                for (Core::u32 index = 0; index < pendingMapW; ++index)
                {
                    Core::u32 cell = 0;
                    if (!Core::parseUnsigned(tokens[1U + index], cell) || cell > 0xFFFFU)
                    {
                        return Core::failure(AssetErrorCode::InvalidCatalogConfig, "invalid tilemap cell id");
                    }
                    layer.tiles.push_back(static_cast<Core::u16>(cell));
                }
                ++layer.rowCount;
                continue;
            }
            if (tileMapBlock == TileMapBlockState::ObjectLayer && tokens[0] == "point")
            {
                if (tokens.size() != 6)
                {
                    return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                         "point needs id visible name x y");
                }
                PendingTileMapObject object{};
                object.kind = AssetFormat::TileMapObjectKind::Point;
                Core::u32 visible = 0;
                object.name = tokens[3];
                if (!Core::parseUnsigned(tokens[1], object.stableObjectId) || object.stableObjectId == 0 ||
                    !Core::parseUnsigned(tokens[2], visible) || visible > 1 || !parseFloatToken(tokens[4], object.x) ||
                    !parseFloatToken(tokens[5], object.y))
                {
                    return Core::failure(AssetErrorCode::InvalidCatalogConfig, "invalid point fields");
                }
                object.visible = visible != 0;
                layer.objects.push_back(std::move(object));
                continue;
            }
            if (tileMapBlock == TileMapBlockState::ObjectLayer && tokens[0] == "rectangle")
            {
                if (tokens.size() != 8)
                {
                    return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                         "rectangle needs id visible name x y width height");
                }
                PendingTileMapObject object{};
                object.kind = AssetFormat::TileMapObjectKind::Rectangle;
                Core::u32 visible = 0;
                object.name = tokens[3];
                if (!Core::parseUnsigned(tokens[1], object.stableObjectId) || object.stableObjectId == 0 ||
                    !Core::parseUnsigned(tokens[2], visible) || visible > 1 || !parseFloatToken(tokens[4], object.x) ||
                    !parseFloatToken(tokens[5], object.y) || !parseFloatToken(tokens[6], object.width) ||
                    !parseFloatToken(tokens[7], object.height))
                {
                    return Core::failure(AssetErrorCode::InvalidCatalogConfig, "invalid rectangle fields");
                }
                object.visible = visible != 0;
                layer.objects.push_back(std::move(object));
                continue;
            }
            if (tileMapBlock == TileMapBlockState::ObjectLayer && tokens[0] == "objectproperty")
            {
                if (tokens.size() != 4)
                {
                    return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                         "objectproperty needs objectId key value");
                }
                Core::u32 objectId = 0;
                if (!Core::parseUnsigned(tokens[1], objectId) || objectId == 0)
                {
                    return Core::failure(AssetErrorCode::InvalidCatalogConfig, "invalid objectproperty id");
                }
                auto object = std::find_if(layer.objects.begin(), layer.objects.end(),
                                           [objectId](const PendingTileMapObject& candidate) {
                                               return candidate.stableObjectId == objectId;
                                           });
                if (object == layer.objects.end())
                {
                    return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                         "objectproperty references unknown object id");
                }
                object->properties.push_back(PendingTileMapProperty{.key = tokens[2], .value = tokens[3]});
                continue;
            }
            return Core::failure(AssetErrorCode::InvalidCatalogConfig, "invalid directive inside tilemap");
        }

        // Starting a new top-level directive flushes any open multi-line block.
        if (const auto flushStatus = flushMulti(); !flushStatus)
        {
            return Core::failure(flushStatus.error());
        }

        if (tokens[0] == "platform")
        {
            if (tokens.size() != 2 || !isKnownPlatformName(tokens[1], request.targetPlatform))
            {
                return Core::failure(AssetErrorCode::InvalidCatalogConfig, "invalid platform line in recipe");
            }
            continue;
        }
        if (tokens[0] == "texture2d")
        {
            auto pending = parseTexture2dInline(tokens);
            if (!pending)
            {
                return Core::failure(std::move(pending.error()));
            }
            // The slot is reserved in authoring order and its payload filled after the
            // recipe is fully parsed, so deferring the mip decision cannot reorder assets.
            pending->assetIndex = request.assets.size();
            request.assets.push_back(CatalogCookAssetSpec{
                .assetKind = AssetFormat::AssetKind::Texture2D,
                .assetId = pending->assetId,
                .assetTypeVersion = AssetFormat::Texture2DWire::SchemaVersion,
            });
            pendingTextures.push_back(std::move(*pending));
            continue;
        }
        if (tokens[0] == "bitmapfont")
        {
            if (tokens.size() != 3) return Core::failure(AssetErrorCode::InvalidCatalogConfig, "bitmapfont requires id and source JSON path");
            const auto id = Core::AssetId::parseCanonical(tokens[1]);
            auto sourcePath = joinPath(baseDirectoryUtf8, tokens[2]);
            if (!id || !*id || !sourcePath) return Core::failure(AssetErrorCode::InvalidCatalogConfig, "Invalid bitmapfont identity/path");
            const auto readCaptured = [&](std::string_view path) -> Core::Result<std::vector<std::byte>> {
                if (auto status = validateRecipeSourcePath(sourceCapture ? &sourceCapture->config : nullptr, path); !status)
                    return Core::failure(status.error());
                auto bytes = Core::readFile(path, Core::ReadFileConfig{.maxBytes = 64ULL * 1024ULL * 1024ULL, .memoryResource = &memory});
                if (!bytes) return Core::failure(bytes.error());
                if (auto status = captureRecipeDependencyBytes(sourceCapture, path, *bytes); !status) return Core::failure(status.error());
                return std::vector<std::byte>{bytes->begin(), bytes->end()};
            };
            auto source = readCaptured(*sourcePath);
            if (!source) return Core::failure(source.error());
            const auto directory = Core::Detail::pathToUtf8(Core::Detail::pathFromUtf8Bytes(*sourcePath).parent_path());
            auto assets = Detail::cookBitmapFontSource(*id, *source, [&](std::string_view relative) -> Core::Result<std::vector<std::byte>> {
                auto path = joinPath(directory, relative);
                if (!path) return Core::failure(path.error());
                return readCaptured(*path);
            });
            if (!assets) return Core::failure(std::move(assets.error()).withContext("bitmapfont", *sourcePath));
            for (auto& asset : *assets) request.assets.push_back(std::move(asset));
            continue;
        }
        if (tokens[0] == "sprite")
        {
            auto asset = parseSpriteInline(tokens);
            if (!asset)
            {
                return Core::failure(std::move(asset.error()));
            }
            request.assets.push_back(std::move(*asset));
            continue;
        }
        if (tokens[0] == "spriteanim")
        {
            auto asset = parseSpriteAnimationInline(tokens);
            if (!asset)
            {
                return Core::failure(std::move(asset.error()));
            }
            request.assets.push_back(std::move(*asset));
            continue;
        }
        if (tokens[0] == "navigation2d")
        {
            if (tokens.size() < 8U)
            {
                return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                     "navigation2d needs id dimensions origin cell size and cell flags:cost values");
            }
            const auto assetId = Core::AssetId::parseCanonical(tokens[1]);
            Core::u32 width = 0;
            Core::u32 height = 0;
            float originX = 0.0F;
            float originY = 0.0F;
            float cellSize = 0.0F;
            if (!assetId || !Core::parseUnsigned(tokens[2], width) || !Core::parseUnsigned(tokens[3], height) ||
                !parseFloatToken(tokens[4], originX) || !parseFloatToken(tokens[5], originY) ||
                !parseFloatToken(tokens[6], cellSize) || width == 0U || height == 0U ||
                static_cast<Core::u64>(width) * height != tokens.size() - 7U)
            {
                return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                     "navigation2d header or cell count is invalid");
            }
            std::vector<Core::u8> flags;
            std::vector<Core::u8> costs;
            flags.reserve(tokens.size() - 7U);
            costs.reserve(tokens.size() - 7U);
            for (Core::usize index = 7U; index < tokens.size(); ++index)
            {
                const auto separator = tokens[index].find(':');
                Core::u32 cellFlags = 0;
                Core::u32 traversalCost = 0;
                if (separator == std::string::npos ||
                    !Core::parseUnsigned(std::string_view{tokens[index]}.substr(0U, separator), cellFlags) ||
                    !Core::parseUnsigned(std::string_view{tokens[index]}.substr(separator + 1U), traversalCost) ||
                    cellFlags > (std::numeric_limits<Core::u8>::max)() ||
                    traversalCost > (std::numeric_limits<Core::u8>::max)())
                {
                    return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                         "navigation2d cell must be flags:cost with byte values");
                }
                flags.push_back(static_cast<Core::u8>(cellFlags));
                costs.push_back(static_cast<Core::u8>(traversalCost));
            }
            auto payload = AssetFormat::writeNavigationGrid2DPayloadBytes({
                .widthCells = width,
                .heightCells = height,
                .originXMeters = originX,
                .originYMeters = originY,
                .cellSizeMeters = cellSize,
                .cellFlags = flags,
                .traversalCosts = costs,
            });
            if (!payload)
            {
                return Core::failure(std::move(payload.error()));
            }
            request.assets.push_back(CatalogCookAssetSpec{
                .assetKind = AssetFormat::AssetKind::NavigationGrid2D,
                .assetId = *assetId,
                .assetTypeVersion = AssetFormat::NavigationGrid2DWire::SchemaVersion,
                .payload = std::move(*payload),
            });
            continue;
        }
        if (tokens[0] == "localization")
        {
            // `localization <id> <localeTag> <file>`: the strings live in an external UTF-8 file
            // rather than inline, because splitWs() cuts on whitespace and localized text almost
            // always contains spaces. Quoting the tokenizer would change every other verb's
            // lexing, and translator-authored content belongs in a file a translator can edit.
            if (tokens.size() != 4U)
            {
                return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                     "localization needs id localeTag and a strings file path");
            }
            const auto assetId = Core::AssetId::parseCanonical(tokens[1]);
            if (!assetId)
            {
                return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                     "invalid localization asset id in recipe (expect 32 hex)");
            }
            auto stringsPath = joinPath(baseDirectoryUtf8, tokens[3]);
            if (!stringsPath)
            {
                return Core::failure(std::move(stringsPath.error()));
            }
            if (auto validated = validateRecipeSourcePath(
                    sourceCapture != nullptr ? &sourceCapture->config : nullptr, *stringsPath);
                !validated)
            {
                return Core::failure(std::move(validated.error()).withContext(
                    "parseCatalogCookRecipe", "validateLocalizationPath"));
            }
            auto stringsBytes = Core::readFile(*stringsPath, Core::ReadFileConfig{.memoryResource = &memory});
            if (!stringsBytes)
            {
                return Core::failure(std::move(stringsBytes.error()).withContext(
                    "parseCatalogCookRecipe", "readLocalizationStrings"));
            }
            if (auto captured = captureRecipeDependencyBytes(sourceCapture, *stringsPath, *stringsBytes);
                !captured)
            {
                return Core::failure(std::move(captured.error()).withContext(
                    "parseCatalogCookRecipe", "captureLocalizationStrings"));
            }
            auto entries = parseLocalizationStringsFile(
                std::string_view{reinterpret_cast<const char*>(stringsBytes->data()), stringsBytes->size()});
            if (!entries)
            {
                return Core::failure(std::move(entries.error()));
            }
            // `entries` must outlive this call: the descs hold views into its owned strings.
            const auto entryDescs = entries->makeDescs();
            auto payload = AssetFormat::writeLocalizationTablePayloadBytes({
                .localeTag = tokens[2],
                .entries = entryDescs,
            });
            if (!payload)
            {
                return Core::failure(std::move(payload.error()));
            }
            request.assets.push_back(CatalogCookAssetSpec{
                .assetKind = AssetFormat::AssetKind::LocalizationTable,
                .assetId = *assetId,
                .assetTypeVersion = AssetFormat::LocalizationTableWire::SchemaVersion,
                .payload = std::move(*payload),
            });
            continue;
        }
        if (tokens[0] == "fx2d")
        {
            // Every authored emitter, particle, and trail field is explicit. Dependency
            // indices remain wire-owned because v1 requires exactly one Sprite dependency.
            if (tokens.size() != 40U)
            {
                return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                     "fx2d requires exactly 39 authored values");
            }
            auto fxId = Core::AssetId::parseCanonical(tokens[1]);
            auto spriteId = Core::AssetId::parseCanonical(tokens[2]);
            AssetFormat::Fx2DPayloadDesc desc{};
            Core::i32 particleSortingLayer = 0;
            Core::i32 trailSortingLayer = 0;
            if (!fxId || !spriteId ||
                !Core::parseUnsigned(tokens[3], desc.particle.capacity) ||
                !Core::parseUnsigned(tokens[4], desc.particle.count) ||
                !Core::parseUnsigned(tokens[5], desc.particle.randomSeed) ||
                !Core::parseUnsigned(tokens[6], desc.particle.firstStableParticleKey) ||
                !parseFloatToken(tokens[7], desc.particle.originX) ||
                !parseFloatToken(tokens[8], desc.particle.originY) ||
                !parseFloatToken(tokens[9], desc.particle.positionOffsetMinX) ||
                !parseFloatToken(tokens[10], desc.particle.positionOffsetMinY) ||
                !parseFloatToken(tokens[11], desc.particle.positionOffsetMaxX) ||
                !parseFloatToken(tokens[12], desc.particle.positionOffsetMaxY) ||
                !parseFloatToken(tokens[13], desc.particle.velocityMinX) ||
                !parseFloatToken(tokens[14], desc.particle.velocityMinY) ||
                !parseFloatToken(tokens[15], desc.particle.velocityMaxX) ||
                !parseFloatToken(tokens[16], desc.particle.velocityMaxY) ||
                !parseFloatToken(tokens[17], desc.particle.lifetimeMinSeconds) ||
                !parseFloatToken(tokens[18], desc.particle.lifetimeMaxSeconds) ||
                !parseFloatToken(tokens[19], desc.particle.startWidthMeters) ||
                !parseFloatToken(tokens[20], desc.particle.startHeightMeters) ||
                !parseFloatToken(tokens[21], desc.particle.endWidthMeters) ||
                !parseFloatToken(tokens[22], desc.particle.endHeightMeters) ||
                !parseColorTransformToken(tokens[23], desc.particle.startColorTransform) ||
                !parseColorTransformToken(tokens[24], desc.particle.endColorTransform) ||
                !parseFloatToken(tokens[25], desc.particle.rotationRadians) ||
                !Core::parseSigned(tokens[26], particleSortingLayer) ||
                !Core::parseSigned(tokens[27], desc.particle.orderInLayer) ||
                !Core::parseUnsigned(tokens[28], desc.trail.segmentCapacity) ||
                !parseFloatToken(tokens[29], desc.trail.segmentLifetimeSeconds) ||
                !parseFloatToken(tokens[30], desc.trail.startWidthMeters) ||
                !parseFloatToken(tokens[31], desc.trail.endWidthMeters) ||
                !Core::parseUnsigned(tokens[32], desc.trail.stableEntityKeyBase) ||
                !parseFloatToken(tokens[33], desc.trail.u0) ||
                !parseFloatToken(tokens[34], desc.trail.v0) ||
                !parseFloatToken(tokens[35], desc.trail.u1) ||
                !parseFloatToken(tokens[36], desc.trail.v1) ||
                !parseColorTransformToken(tokens[37], desc.trail.colorTransform) ||
                !Core::parseSigned(tokens[38], trailSortingLayer) ||
                !Core::parseSigned(tokens[39], desc.trail.orderInLayer) ||
                particleSortingLayer < (std::numeric_limits<Core::i16>::min)() ||
                particleSortingLayer > (std::numeric_limits<Core::i16>::max)() ||
                trailSortingLayer < (std::numeric_limits<Core::i16>::min)() ||
                trailSortingLayer > (std::numeric_limits<Core::i16>::max)()) {
                return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                     "fx2d contains an invalid authored value");
            }
            desc.spriteAssetId = *spriteId;
            desc.particle.sortingLayer = static_cast<Core::i16>(particleSortingLayer);
            desc.trail.sortingLayer = static_cast<Core::i16>(trailSortingLayer);
            auto payload = AssetFormat::writeFx2DPayloadBytes(desc);
            if (!payload)
            {
                return Core::failure(std::move(payload.error()));
            }
            CatalogCookAssetSpec asset{
                .assetKind = AssetFormat::AssetKind::Fx2D,
                .assetId = *fxId,
                .assetTypeVersion = AssetFormat::Fx2DWire::SchemaVersion,
                .payload = std::move(*payload),
            };
            asset.dependencies.push_back({
                .assetId = *spriteId,
                .expectedKind = AssetFormat::AssetKind::Sprite,
                .flags = AssetFormat::DependencyFlags::Required,
            });
            request.assets.push_back(std::move(asset));
            continue;
        }
        if (tokens[0] == "audioclip")
        {
            auto asset = parseAudioClipInline(tokens, baseDirectoryUtf8, sourceCapture);
            if (!asset)
            {
                return Core::failure(std::move(asset.error()));
            }
            request.assets.push_back(std::move(*asset));
            continue;
        }
        if (tokens[0] == "staticmesh")
        {
            // staticmesh <id> cube [shader <shader32hex>]  — canonical unit cube
            // (product-3D before glTF). The optional shader names the mesh's own default
            // Mesh3D fragment stage; MeshRenderer3D::shader still overrides it per instance.
            if (tokens.size() != 3 && tokens.size() != 5)
            {
                return Core::failure(
                    AssetErrorCode::InvalidCatalogConfig,
                    "staticmesh currently supports: staticmesh <id> cube [shader <shaderId>]");
            }
            if (tokens[2] != "cube")
            {
                return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                     "staticmesh currently supports: staticmesh <id> cube");
            }
            auto meshId = Core::AssetId::parseCanonical(tokens[1]);
            if (!meshId)
            {
                return Core::failure(AssetErrorCode::InvalidCatalogConfig, "invalid staticmesh asset id");
            }
            Core::AssetId shaderOverrideId{};
            if (tokens.size() == 5)
            {
                if (tokens[3] != "shader")
                {
                    return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                         "staticmesh optional token must be: shader <shaderId>");
                }
                auto shaderId = Core::AssetId::parseCanonical(tokens[4]);
                if (!shaderId)
                {
                    return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                         "invalid staticmesh shader override asset id");
                }
                shaderOverrideId = *shaderId;
            }
            std::array<AssetFormat::StaticMeshSubmeshDesc, 1> submeshes{};
            std::array<float, 24 * AssetFormat::StaticMeshWire::FloatsPerVertex> vertices{};
            std::array<Core::u32, 36> indices{};
            AssetFormat::StaticMeshPayloadDesc desc =
                AssetFormat::makeCanonicalUnitCubeMeshDesc(submeshes, vertices, indices);
            if (desc.vertices.empty() || desc.indices.empty())
            {
                return Core::failure(AssetErrorCode::InvalidCatalogConfig, "failed to build canonical cube mesh");
            }
            desc.shaderOverrideId = shaderOverrideId;
            auto payload = AssetFormat::writeStaticMeshPayloadBytes(desc);
            if (!payload)
            {
                return Core::failure(std::move(payload.error()));
            }
            CatalogCookAssetSpec asset{
                .assetKind = AssetFormat::AssetKind::StaticMesh,
                .assetId = *meshId,
                .assetTypeVersion = AssetFormat::StaticMeshWire::SchemaVersion,
                .payload = std::move(*payload),
            };
            if (shaderOverrideId)
            {
                // A cooked StaticMesh has no other dependency, so this is already the sorted
                // stream parseCookedAssetView demands. Adding a second kind here would need an
                // AssetId sort, the way the prefab recipe below does it.
                asset.dependencies.push_back(AssetFormat::CookedAssetWriteDependency{
                    .assetId = shaderOverrideId,
                    .expectedKind = AssetFormat::AssetKind::Shader,
                    .flags = AssetFormat::DependencyFlags::Required,
                });
            }
            request.assets.push_back(std::move(asset));
            continue;
        }
        if (tokens[0] == "material")
        {
            // material <id> unlit <opaque|blend|mask> <r> <g> <b>
            //          [a] [alphaCutoff] [baseColorTextureId]
            if (tokens.size() < 3U)
            {
                return Core::failure(
                    AssetErrorCode::InvalidCatalogConfig,
                    "material supports: material <id> unlit <opaque|blend|mask> <r> <g> <b> [a] [alphaCutoff] [textureId]");
            }
            if (tokens[2] != "unlit")
            {
                return Core::failure(AssetErrorCode::InvalidCatalogConfig, "material model must be unlit");
            }
            if (tokens.size() < 4U ||
                (tokens[3] != "opaque" && tokens[3] != "blend" && tokens[3] != "mask"))
            {
                return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                     "material alpha mode must be opaque, blend, or mask");
            }
            const bool isMask = tokens[3] == "mask";
            const AssetFormat::MaterialAlphaMode alphaMode =
                tokens[3] == "blend" ? AssetFormat::MaterialAlphaMode::Blend
                                      : (isMask ? AssetFormat::MaterialAlphaMode::Mask
                                                : AssetFormat::MaterialAlphaMode::Opaque);
            constexpr Tina::Core::usize ColorOffset = 4;
            const Tina::Core::usize maximumTokenCount = isMask ? ColorOffset + 6U : ColorOffset + 5U;
            if (tokens.size() < ColorOffset + 3U || tokens.size() > maximumTokenCount)
            {
                return Core::failure(
                    AssetErrorCode::InvalidCatalogConfig,
                    "material supports: material <id> unlit <opaque|blend|mask> <r> <g> <b> [a] [alphaCutoff] [textureId]");
            }
            auto materialId = Core::AssetId::parseCanonical(tokens[1]);
            if (!materialId)
            {
                return Core::failure(AssetErrorCode::InvalidCatalogConfig, "invalid material asset id");
            }
            float r = 0.0F;
            float g = 0.0F;
            float b = 0.0F;
            float a = 1.0F;
            if (!parseFloatToken(tokens[ColorOffset], r) ||
                !parseFloatToken(tokens[ColorOffset + 1U], g) ||
                !parseFloatToken(tokens[ColorOffset + 2U], b))
            {
                return Core::failure(AssetErrorCode::InvalidCatalogConfig, "invalid material baseColor RGB");
            }
            Core::AssetId textureId{};
            float alphaCutoff = 0.5F;
            const Tina::Core::usize optionalOffset = ColorOffset + 3U;
            Tina::Core::usize numericEnd = tokens.size();
            if (numericEnd > optionalOffset)
            {
                // Recognize the trailing identity before numbers: a canonical id
                // containing only decimal digits can also parse as a float.
                if (auto parsed = Core::AssetId::parseCanonical(tokens.back()))
                {
                    textureId = *parsed;
                    --numericEnd;
                }
            }
            const Tina::Core::usize numericCount = numericEnd - optionalOffset;
            if (numericCount > (isMask ? 2U : 1U))
            {
                return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                     "material expects [alpha] [mask cutoff] [trailing texture id]");
            }
            for (Tina::Core::usize index = optionalOffset; index < numericEnd; ++index)
            {
                if (Core::AssetId::parseCanonical(tokens[index]))
                {
                    return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                         "material texture id must be the final argument");
                }
            }
            if (numericCount >= 1U && !parseFloatToken(tokens[optionalOffset], a))
            {
                return Core::failure(AssetErrorCode::InvalidCatalogConfig, "invalid material alpha");
            }
            if (numericCount == 2U &&
                (!parseFloatToken(tokens[optionalOffset + 1U], alphaCutoff) || alphaCutoff < 0.0F))
            {
                return Core::failure(AssetErrorCode::InvalidCatalogConfig, "invalid material alpha cutoff");
            }
            AssetFormat::MaterialPayloadDesc desc{
                .model = AssetFormat::MaterialModel::UnlitBaseColor,
                .baseColorR = r,
                .baseColorG = g,
                .baseColorB = b,
                .baseColorA = a,
                .doubleSided = false,
                .alphaMode = alphaMode,
                .alphaCutoff = alphaCutoff,
                .baseColorTextureId = textureId,
            };
            auto payload = AssetFormat::writeMaterialPayloadBytes(desc);
            if (!payload)
            {
                return Core::failure(std::move(payload.error()));
            }
            CatalogCookAssetSpec asset{
                .assetKind = AssetFormat::AssetKind::Material,
                .assetId = *materialId,
                .assetTypeVersion = AssetFormat::MaterialWire::SchemaVersion,
                .payload = std::move(*payload),
            };
            if (textureId)
            {
                asset.dependencies.push_back(AssetFormat::CookedAssetWriteDependency{
                    .assetId = textureId,
                    .expectedKind = AssetFormat::AssetKind::Texture2D,
                    .flags = AssetFormat::DependencyFlags::Required,
                });
            }
            request.assets.push_back(std::move(asset));
            continue;
        }
        if (tokens[0] == "prefab")
        {
            // prefab <id> root [meshId] [materialId]
            if (tokens.size() != 3 && tokens.size() != 5)
            {
                return Core::failure(
                    AssetErrorCode::InvalidCatalogConfig,
                    "prefab currently supports: prefab <id> root [meshId materialId]");
            }
            if (tokens[2] != "root")
            {
                return Core::failure(AssetErrorCode::InvalidCatalogConfig, "prefab layout must be root");
            }
            auto prefabId = Core::AssetId::parseCanonical(tokens[1]);
            if (!prefabId)
            {
                return Core::failure(AssetErrorCode::InvalidCatalogConfig, "invalid prefab asset id");
            }
            AssetFormat::PrefabNodeDesc node{
                .stableNodeId = 1,
                .parentIndex = -1,
            };
            if (tokens.size() == 5)
            {
                auto meshId = Core::AssetId::parseCanonical(tokens[3]);
                auto materialId = Core::AssetId::parseCanonical(tokens[4]);
                if (!meshId || !materialId)
                {
                    return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                         "invalid prefab mesh/material asset id");
                }
                node.nodeKind = AssetFormat::PrefabNodeKind::Mesh3D;
                node.meshId = *meshId;
                node.materialId = *materialId;
            }
            const std::array nodes{node};
            auto payload =
                AssetFormat::writePrefabPayloadBytes(AssetFormat::PrefabPayloadDesc{.nodes = nodes});
            if (!payload)
            {
                return Core::failure(std::move(payload.error()));
            }
            CatalogCookAssetSpec asset{
                .assetKind = AssetFormat::AssetKind::Prefab,
                .assetId = *prefabId,
                .assetTypeVersion = AssetFormat::PrefabWire::SchemaVersion,
                .payload = std::move(*payload),
            };
            if (static_cast<bool>(node.meshId))
            {
                asset.dependencies.push_back(AssetFormat::CookedAssetWriteDependency{
                    .assetId = node.meshId,
                    .expectedKind = AssetFormat::AssetKind::StaticMesh,
                    .flags = AssetFormat::DependencyFlags::Required,
                });
                asset.dependencies.push_back(AssetFormat::CookedAssetWriteDependency{
                    .assetId = node.materialId,
                    .expectedKind = AssetFormat::AssetKind::Material,
                    .flags = AssetFormat::DependencyFlags::Required,
                });
                std::sort(asset.dependencies.begin(), asset.dependencies.end(),
                          [](const AssetFormat::CookedAssetWriteDependency& left,
                             const AssetFormat::CookedAssetWriteDependency& right) {
                              return left.assetId < right.assetId;
                          });
            }
            request.assets.push_back(std::move(asset));
            continue;
        }
        if (tokens[0] == "tileset")
        {
            // tileset <id> <textureId> <tilePxW> <tilePxH>
            if (tokens.size() != 5)
            {
                return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                     "tileset needs id textureId tilePxW tilePxH");
            }
            auto tilesetId = Core::AssetId::parseCanonical(tokens[1]);
            auto textureId = Core::AssetId::parseCanonical(tokens[2]);
            Core::u32 tw = 0;
            Core::u32 th = 0;
            if (!tilesetId || !textureId || !Core::parseUnsigned(tokens[3], tw) || !Core::parseUnsigned(tokens[4], th) || tw == 0 ||
                th == 0 || tw > 0xFFFFU || th > 0xFFFFU)
            {
                return Core::failure(AssetErrorCode::InvalidCatalogConfig, "invalid tileset header fields");
            }
            multi = MultiState::Tileset;
            pendingTilesetId = *tilesetId;
            pendingTilesetTextureId = *textureId;
            pendingTilePxW = static_cast<Core::u16>(tw);
            pendingTilePxH = static_cast<Core::u16>(th);
            pendingTiles.clear();
            continue;
        }
        if (tokens[0] == "tilemap")
        {
            // tilemap <id> <tilesetId> <w> <h> <cellSize>
            //   tilelayer <stableLayerId> <0|1 visible> <name>
            //   property <key> <value>
            //   row <localId>...
            //   endlayer
            //   objectlayer <stableLayerId> <0|1 visible> <name>
            //   point <stableObjectId> <0|1 visible> <name> <x> <y>
            //   rectangle <stableObjectId> <0|1 visible> <name> <x> <y> <width> <height>
            //   objectproperty <stableObjectId> <key> <value>
            //   endlayer
            // endtilemap
            if (tokens.size() != 6)
            {
                return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                     "tilemap needs id tilesetId width height cellSize");
            }
            auto mapId = Core::AssetId::parseCanonical(tokens[1]);
            auto tilesetId = Core::AssetId::parseCanonical(tokens[2]);
            Core::u32 width = 0;
            Core::u32 height = 0;
            float cellSize = 0.0f;
            if (!mapId || !tilesetId || !Core::parseUnsigned(tokens[3], width) || !Core::parseUnsigned(tokens[4], height) ||
                !parseFloatToken(tokens[5], cellSize) || width == 0 || height == 0 ||
                width > AssetFormat::TileMapWire::MaxDimension || height > AssetFormat::TileMapWire::MaxDimension ||
                !std::isfinite(cellSize) || !(cellSize > 0.0f))
            {
                return Core::failure(AssetErrorCode::InvalidCatalogConfig, "invalid tilemap header fields");
            }
            multi = MultiState::TileMap;
            pendingMapId = *mapId;
            pendingMapTilesetId = *tilesetId;
            pendingMapW = width;
            pendingMapH = height;
            pendingCellSize = cellSize;
            pendingMapLayers.clear();
            tileMapBlock = TileMapBlockState::None;
            continue;
        }
        if (tokens[0] == "prefab2d")
        {
            // prefab2d <id> <relativeSnapshotPath>
            if (tokens.size() != 3)
            {
                return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                     "prefab2d needs id and a World2D snapshot path");
            }
            auto prefabId = Core::AssetId::parseCanonical(tokens[1]);
            if (!prefabId)
            {
                return Core::failure(AssetErrorCode::InvalidCatalogConfig, "invalid prefab2d asset id");
            }
            auto payloadPath = joinPath(baseDirectoryUtf8, tokens[2]);
            if (!payloadPath)
            {
                return Core::failure(std::move(payloadPath.error()));
            }
            if (auto validated = validateRecipeSourcePath(
                    sourceCapture != nullptr ? &sourceCapture->config : nullptr, *payloadPath);
                !validated)
            {
                return Core::failure(std::move(validated.error()).withContext(
                    "parseCatalogCookRecipe", "validatePrefab2DPath"));
            }
            auto payloadBytes = Core::readFile(*payloadPath, Core::ReadFileConfig{.memoryResource = &memory});
            if (!payloadBytes)
            {
                return Core::failure(std::move(payloadBytes.error()).withContext(
                    "parseCatalogCookRecipe", "readPrefab2D"));
            }
            if (auto captured = captureRecipeDependencyBytes(sourceCapture, *payloadPath, *payloadBytes);
                !captured)
            {
                return Core::failure(std::move(captured.error()).withContext(
                    "parseCatalogCookRecipe", "capturePrefab2D"));
            }
            std::vector<AssetFormat::World2DEntityDesc> entities;
            auto parsed = AssetFormat::parsePrefab2DPayload(*payloadBytes, entities);
            if (!parsed)
            {
                return Core::failure(std::move(parsed.error()));
            }
            auto dependencies = AssetFormat::collectPrefab2DDependencies(entities);
            if (!dependencies)
            {
                return Core::failure(std::move(dependencies.error()));
            }
            auto payload = AssetFormat::writePrefab2DPayloadBytes(entities);
            if (!payload)
            {
                return Core::failure(std::move(payload.error()));
            }
            CatalogCookAssetSpec asset{
                .assetKind = AssetFormat::AssetKind::Prefab2D,
                .assetId = *prefabId,
                .assetTypeVersion = AssetFormat::Prefab2DWire::SchemaVersion,
                .payload = std::move(*payload),
                .dependencies = std::move(*dependencies),
            };
            request.assets.push_back(std::move(asset));
            continue;
        }
        if (tokens[0] != "asset" || tokens.size() < 4)
        {
            return Core::failure(AssetErrorCode::InvalidCatalogConfig, "invalid asset line in recipe");
        }
        AssetFormat::AssetKind kind = AssetFormat::AssetKind::Invalid;
        if (!isKnownKindName(tokens[1], kind))
        {
            return Core::failure(AssetErrorCode::InvalidCatalogConfig, "unknown asset kind in recipe");
        }
        auto assetId = Core::AssetId::parseCanonical(tokens[2]);
        if (!assetId)
        {
            return Core::failure(AssetErrorCode::InvalidCatalogConfig, "invalid asset id in recipe (expect 32 hex)");
        }
        auto payloadPath = joinPath(baseDirectoryUtf8, tokens[3]);
        if (!payloadPath)
        {
            return Core::failure(std::move(payloadPath.error()));
        }
        if (auto validated = validateRecipeSourcePath(
                sourceCapture != nullptr ? &sourceCapture->config : nullptr, *payloadPath);
            !validated)
        {
            return Core::failure(std::move(validated.error()).withContext(
                "parseCatalogCookRecipe", "validatePayloadPath"));
        }
        Core::ReadFileConfig readConfig{.memoryResource = &memory};
        if (kind == AssetFormat::AssetKind::Shader)
        {
            readConfig.maxBytes = AssetFormat::ShaderWire::MaxPayloadBytes;
        }
        auto payload = Core::readFile(*payloadPath, readConfig);
        if (!payload)
        {
            return Core::failure(std::move(payload.error()).withContext("parseCatalogCookRecipe", "readPayload"));
        }
        if (kind == AssetFormat::AssetKind::Shader)
        {
            if (auto shader = AssetFormat::parseShaderPayload(*payload); !shader)
            {
                return Core::failure(std::move(shader.error()).withContext("parseCatalogCookRecipe", *payloadPath));
            }
        }
        if (auto captured = captureRecipeDependencyBytes(sourceCapture, *payloadPath, *payload); !captured)
        {
            return Core::failure(std::move(captured.error()).withContext(
                "parseCatalogCookRecipe", "capturePayload"));
        }

        CatalogCookAssetSpec asset{
            .assetKind = kind,
            .assetId = *assetId,
            .assetTypeVersion = currentAssetTypeVersion(kind),
            .payload = std::vector<std::byte>(payload->begin(), payload->end()),
        };
        for (Tina::Core::usize index = 4; index < tokens.size(); ++index)
        {
            const auto& depToken = tokens[index];
            const auto colon = depToken.find(':');
            if (colon == std::string::npos)
            {
                return Core::failure(AssetErrorCode::InvalidCatalogConfig, "dependency must be id:Kind");
            }
            auto depId = Core::AssetId::parseCanonical(std::string_view(depToken).substr(0, colon));
            AssetFormat::AssetKind depKind = AssetFormat::AssetKind::Invalid;
            if (!depId || !isKnownKindName(std::string_view(depToken).substr(colon + 1), depKind))
            {
                return Core::failure(AssetErrorCode::InvalidCatalogConfig, "invalid dependency token in recipe");
            }
            asset.dependencies.push_back(AssetFormat::CookedAssetWriteDependency{
                .assetId = *depId,
                .expectedKind = depKind,
                .flags = AssetFormat::DependencyFlags::Required,
            });
        }
        request.assets.push_back(std::move(asset));
    }
    if (const auto flushStatus = flushMulti(); !flushStatus)
    {
        return Core::failure(flushStatus.error());
    }
    if (request.assets.empty())
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig, "recipe contains no assets");
    }
    if (const auto status = writePendingRecipeTexturePayloads(request, pendingTextures); !status)
    {
        return Core::failure(status.error());
    }
    return request;
}

[[nodiscard]] Core::Result<SourceImportCandidate>
finalizeCatalogRecipeSourceImports(SourceImportCandidate candidate,
                                   Core::u32 primarySourceIndex,
                                   const CatalogCookRequest& request)
{
    if (primarySourceIndex >= candidate.sources.size() || !candidate.units.empty())
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                             "catalog recipe source capture state is invalid");
    }

    auto contract = currentCatalogRecipeSourceImportContract(
        candidate.sources[primarySourceIndex].path, request.targetPlatform);
    if (!contract)
    {
        return Core::failure(std::move(contract.error()).withContext(
            "finalizeCatalogRecipeSourceImports", "currentContract"));
    }

    try
    {
        SourceImportCapturedUnit unit{
            .unitId = contract->unitId,
            .importerKind = contract->importerKind,
            .importerVersion = contract->importerVersion,
            .settingsHash = contract->settingsHash,
        };
        unit.inputs.reserve(candidate.sources.size());
        for (Core::u32 sourceIndex = 0; sourceIndex < candidate.sources.size(); ++sourceIndex)
        {
            unit.inputs.push_back(SourceImportCapturedInput{
                .sourceIndex = sourceIndex,
                .flags = sourceIndex == primarySourceIndex ? AssetFormat::SourceImportInputFlags::Primary
                                                           : AssetFormat::SourceImportInputFlags::None,
            });
        }
        unit.outputs.reserve(request.assets.size());
        for (const auto& asset : request.assets)
        {
            unit.outputs.push_back(SourceImportCapturedOutput{
                .assetId = asset.assetId,
                .assetKind = asset.assetKind,
            });
        }
        candidate.targetPlatform = request.targetPlatform;
        candidate.units.push_back(std::move(unit));
        return candidate;
    } catch (const std::bad_alloc&)
    {
        return Core::failure(AssetErrorCode::AllocationFailed,
                             "catalog recipe source result allocation failed");
    }
}

} // namespace

Core::Result<CatalogCookSourceResult> Detail::loadCatalogCookRecipeFileInternal(
    std::string_view recipeUtf8Path, const SourceImportCaptureConfig* captureConfig,
    Core::CancellationToken cancellation)
{
    if (auto validated = validateRecipeSourcePath(captureConfig, recipeUtf8Path); !validated)
    {
        return Core::failure(std::move(validated.error()).withContext(
            "loadCatalogCookRecipeFileInternal", "validateRecipePath"));
    }
    std::pmr::unsynchronized_pool_resource memory;
    auto bytes = Core::readFile(recipeUtf8Path, Core::ReadFileConfig{.maxBytes = 16ULL * 1024ULL * 1024ULL,
                                                                     .memoryResource = &memory});
    if (!bytes)
    {
        return Core::failure(std::move(bytes.error()).withContext(
            "loadCatalogCookRecipeFileInternal", "readRecipe"));
    }

    SourceImportCandidate sourceImports{};
    std::optional<Core::u32> primarySourceIndex;
    std::optional<RecipeSourceCaptureContext> sourceCapture;
    if (captureConfig != nullptr)
    {
        auto captured = captureSourceImportBytes(sourceImports, *captureConfig, recipeUtf8Path,
                                                 AssetFormat::SourceImportReadExtent::WholeFile,
                                                 *bytes);
        if (!captured)
        {
            return Core::failure(std::move(captured.error()).withContext(
                "loadCatalogCookRecipeFileInternal", "captureRecipe"));
        }
        primarySourceIndex = *captured;
        sourceCapture.emplace(RecipeSourceCaptureContext{sourceImports, *captureConfig, cancellation});
    }

    try
    {
        std::string text;
        text.resize(bytes->size());
        for (Tina::Core::usize index = 0; index < bytes->size(); ++index)
        {
            text[index] = static_cast<char>(std::to_integer<unsigned char>((*bytes)[index]));
        }
        const auto path = Core::Detail::pathFromUtf8Bytes(recipeUtf8Path);
        const auto base = path.parent_path();
        std::string baseUtf8 = ".";
        if (!base.empty())
        {
            const auto generic = base.generic_u8string();
            baseUtf8.assign(generic.begin(), generic.end());
        }
        auto request = parseCatalogCookRecipeInternal(
            text, baseUtf8, sourceCapture ? &*sourceCapture : nullptr);
        if (!request)
        {
            return Core::failure(std::move(request.error()).withContext(
                "loadCatalogCookRecipeFileInternal", "parseRecipe"));
        }
        if (captureConfig == nullptr)
        {
            return CatalogCookSourceResult{.request = std::move(*request)};
        }

        auto finalized = finalizeCatalogRecipeSourceImports(
            std::move(sourceImports), *primarySourceIndex, *request);
        if (!finalized)
        {
            return Core::failure(std::move(finalized.error()).withContext(
                "loadCatalogCookRecipeFileInternal", "finalizeSources"));
        }
        return CatalogCookSourceResult{
            .request = std::move(*request),
            .sourceImports = std::move(*finalized),
        };
    } catch (const std::bad_alloc&)
    {
        return Core::failure(AssetErrorCode::AllocationFailed,
                             "catalog recipe file load allocation failed");
    }
}

Core::Result<CatalogCookRequest> parseCatalogCookRecipe(std::string_view recipeText,
                                                         std::string_view baseDirectoryUtf8)
{
    return parseCatalogCookRecipeInternal(recipeText, baseDirectoryUtf8, nullptr);
}

Core::Result<CatalogCookRequest> loadCatalogCookRecipeFile(std::string_view recipeUtf8Path)
{
    auto result = Detail::loadCatalogCookRecipeFileInternal(recipeUtf8Path, nullptr, {});
    if (!result)
    {
        return Core::failure(std::move(result.error()));
    }
    return std::move(result->request);
}

Core::Result<AssetFormat::TargetPlatform>
loadCatalogCookRecipeTargetPlatform(std::string_view recipeUtf8Path)
{
    std::pmr::unsynchronized_pool_resource memory;
    auto bytes = Core::readFile(
        recipeUtf8Path,
        Core::ReadFileConfig{.maxBytes = 16ULL * 1024ULL * 1024ULL,
                             .memoryResource = &memory});
    if (!bytes)
    {
        return Core::failure(std::move(bytes.error()).withContext(
            "loadCatalogCookRecipeTargetPlatform", "readRecipe"));
    }
    try
    {
        std::string text(bytes->size(), '\0');
        std::transform(bytes->begin(), bytes->end(), text.begin(), [](const std::byte value) {
            return static_cast<char>(std::to_integer<unsigned char>(value));
        });
        auto platform = parseCatalogCookRecipeTargetPlatformInternal(text);
        if (!platform)
        {
            return Core::failure(std::move(platform.error()).withContext(
                "loadCatalogCookRecipeTargetPlatform", "parsePlatform"));
        }
        return *platform;
    } catch (const std::bad_alloc&)
    {
        return Core::failure(AssetErrorCode::AllocationFailed,
                             "catalog recipe target platform allocation failed");
    }
}

Core::Result<CatalogCookSourceResult>
loadCatalogCookRecipeSourceFile(std::string_view recipeUtf8Path,
                                SourceImportCaptureConfig captureConfig)
{
    return Detail::loadCatalogCookRecipeFileInternal(recipeUtf8Path, &captureConfig, {});
}

} // namespace Tina::Asset
