#include "EditorIconResources.hpp"

#include <tina/render/RenderErrors.hpp>
#include <tina/ui/UIPaint.hpp>

#include <array>
#include <cstddef>
#include <exception>
#include <memory>
#include <new>
#include <utility>

namespace Tina::EditorApp::WorkspaceInternal {
namespace {

#include "EditorIconAtlas.generated.inc"

using EditorIconAtlasPixels =
    std::array<std::byte, EditorIconSheet.width * EditorIconSheet.height * 4U>;

// TreeView takes an image source with no per-row tint. Colour the dedicated
// node glyphs once on upload. Commands stay white for the theme's state tint.
[[nodiscard]] constexpr UI::UIStraightSrgba8Color atlasInk(EditorIcon icon) noexcept
{
    switch (icon) {
    case EditorIcon::Scene:
    case EditorIcon::Node2D:
    case EditorIcon::Node3D:
    case EditorIcon::Marker:
        return UI::rgb(0xB8C6DA);
    case EditorIcon::Sprite:
    case EditorIcon::AnimatedSprite:
    case EditorIcon::TileMap:
    case EditorIcon::Mesh:
    case EditorIcon::SkinnedMesh:
    case EditorIcon::Camera:
        return UI::rgb(0x91C6FF);
    case EditorIcon::PointLight:
    case EditorIcon::DirectionalLight:
    case EditorIcon::SpotLight:
    case EditorIcon::Occluder:
    case EditorIcon::Emitter:
        return UI::rgb(0xF6CE88);
    case EditorIcon::StaticBody:
    case EditorIcon::RigidBody:
    case EditorIcon::CharacterBody:
    case EditorIcon::Area:
    case EditorIcon::CollisionShape:
    case EditorIcon::Navigation:
        return UI::rgb(0x87DBCA);
    case EditorIcon::AudioPlayer:
    case EditorIcon::Prefab:
        return UI::rgb(0xCBB3FF);
    default:
        return UI::rgb(0xFFFFFF);
    }
}

void expandEditorIconAtlasRgba8(EditorIconAtlasPixels& pixels) noexcept
{
    for (Core::u32 i = 0; i < EditorIconCount; ++i) {
        const auto& rect = EditorIconAtlasRects[i];
        const auto& dest = EditorIconSheet.glyphs[i];
        const auto ink = atlasInk(static_cast<EditorIcon>(i));
        for (Core::u32 y = 0; y < rect.height; ++y) {
            for (Core::u32 x = 0; x < rect.width; ++x) {
                const Core::usize pixel = (dest.y + y) * EditorIconSheet.width + dest.x + x;
                const Core::usize alpha = (rect.y + y) * EditorIconAtlasWidth + rect.x + x;
                pixels[pixel * 4U] = std::byte{ink.red};
                pixels[pixel * 4U + 1U] = std::byte{ink.green};
                pixels[pixel * 4U + 2U] = std::byte{ink.blue};
                pixels[pixel * 4U + 3U] = std::byte{EditorIconAtlasAlpha[alpha]};
            }
        }
    }
}

} // namespace

EditorIconResources::~EditorIconResources() noexcept
{
    release();
    if (frameBorrowCount_ != 0U) {
        std::terminate();
    }
}

Core::Status EditorIconResources::initialize(Render::IRenderDevice& device)
{
    if (initialized() || bindingKey_ != 0U || device_ != nullptr) {
        return Core::failure(Core::CoreErrorCode::InvalidArgument,
                             "Editor icon atlas is already initialized");
    }
    // Keep the expanded atlas off the startup thread's stack. The render
    // device consumes the upload bytes during createTexture2D().
    auto pixels = std::unique_ptr<EditorIconAtlasPixels>{new (std::nothrow) EditorIconAtlasPixels{}};
    if (!pixels) {
        return Core::failure(Core::CoreErrorCode::OutOfMemory,
                             "Editor icon atlas upload allocation failed");
    }
    expandEditorIconAtlasRgba8(*pixels);
    const std::array<Render::Texture2DUploadLevel, 1> levels{
        Render::Texture2DUploadLevel{.width = static_cast<Core::u16>(EditorIconSheet.width),
                                     .height = static_cast<Core::u16>(EditorIconSheet.height),
                                     .bytes = *pixels}};
    // UI is composited after scene colour conversion. Sample the palette bytes
    // unchanged so a node icon matches the same UI::rgb colour in the theme.
    auto uploaded = device.createTexture2D(Render::Texture2DUploadDesc{
        .colorSpace = Render::GpuTextureColorSpace::Linear,
        .levels = levels,
    });
    if (!uploaded) {
        return Core::failure(std::move(uploaded.error()));
    }
    auto binding = device.createTexture2DBinding(*uploaded);
    if (!binding) {
        (void)device.destroyTexture2D(*uploaded);
        return Core::failure(std::move(binding.error()));
    }
    device_ = &device;
    texture_ = *uploaded;
    bindingKey_ = *binding;
    return Core::success();
}

void EditorIconResources::release() noexcept
{
    if (device_ != nullptr && texture_) {
        (void)device_->destroyTexture2D(texture_);
    }
    texture_ = {};
    bindingKey_ = 0U;
    device_ = nullptr;
}

Render::Texture2DFrameResourceResolver EditorIconResources::resolver() noexcept
{
    return {
        .userData = this,
        .resolve = &EditorIconResources::resolve,
    };
}

Core::Result<std::optional<Render::Texture2DFrameResourceResolution>>
EditorIconResources::resolve(void* userData, Core::AssetId asset,
                             Render::FrameResourceSink& sink) noexcept
{
    auto* resources = static_cast<EditorIconResources*>(userData);
    if (resources == nullptr) {
        return Core::failure(Core::CoreErrorCode::InvalidArgument,
                             "Editor icon resolver received null user data");
    }
    if (asset != editorIconAtlasAssetId() || resources->bindingKey_ == 0U) {
        return std::optional<Render::Texture2DFrameResourceResolution>{};
    }

    ++resources->frameBorrowCount_;
    Render::FramePin pin{
        Render::FramePinKind::Custom,
        resources->bindingKey_,
        resources,
        &EditorIconResources::releaseFrameBorrow,
    };
    auto frameResource = sink.intern(
        Render::FrameResourceDescriptor{
            .kind = Render::FrameResourceKind::Texture2D,
            .deviceBindingKey = resources->bindingKey_,
        },
        std::move(pin));
    if (!frameResource) {
        return Core::failure(std::move(frameResource.error()));
    }
    return std::optional<Render::Texture2DFrameResourceResolution>{
        Render::Texture2DFrameResourceResolution{
            .resource = *frameResource,
            .pixelWidth = EditorIconSheet.width,
            .pixelHeight = EditorIconSheet.height,
        }};
}

void EditorIconResources::releaseFrameBorrow(void* userData) noexcept
{
    auto* resources = static_cast<EditorIconResources*>(userData);
    if (resources == nullptr || resources->frameBorrowCount_ == 0U) {
        std::terminate();
    }
    --resources->frameBorrowCount_;
}

} // namespace Tina::EditorApp::WorkspaceInternal
