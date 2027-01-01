// Public installed-SDK integration probe. The Python driver computes the color
// reference independently. No private renderer or source-tree headers are used.
#include <tina/core/BuildInfo.hpp>
#include <tina/core/text/JsonWriter.hpp>
#include <tina/desktop/DesktopEngine.hpp>
#include <tina/render/RenderScene.hpp>
#include <tina/runtime/GameApplication.hpp>
#include <tina/runtime/PhaseContexts.hpp>
#include <tina/ui/UIElement.hpp>

#include <array>
#include <exception>
#include <fstream>
#include <iostream>
#include <memory>
#include <span>
#include <string_view>
#include <utility>

namespace {
using namespace Tina;
using Core::u8;
using Core::u32;
using Core::u64;
using Core::usize;
using Texel = std::array<u8, 4>;
constexpr u32 Swatches = 274, Left = 8, SwatchWidth = 2, RowHeight = 16;
constexpr std::array<u32, 5> RowTops{16, 48, 80, 112, 144};
constexpr std::array AssetIds{
    *Core::AssetId::parseCanonical("10000000000000000000000000000001"),
    *Core::AssetId::parseCanonical("10000000000000000000000000000002")};
constexpr auto Pixels = [] {
    std::array<Texel, Swatches> pixels{};
    for (u32 i = 0; i < 256; ++i)
        pixels[i] = {static_cast<u8>(i), static_cast<u8>(255 - i), static_cast<u8>(i ^ 0x80U), 255};
    constexpr std::array<u8, 9> alphas{0, 1, 32, 64, 127, 128, 192, 254, 255};
    for (u32 i = 0; i < alphas.size(); ++i)
    {
        pixels[256 + i] = {21, 20, 39, alphas[i]};
        pixels[265 + i] = {54, 199, 188, alphas[i]};
    }
    return pixels;
}();

UI::UILayoutStyle layout(float x, float y, float width, float height)
{
    UI::UILayoutStyle style;
    style.size = {UI::UILayoutLength::Px(width), UI::UILayoutLength::Px(height)};
    style.placement = UI::UILayoutPlacement::Overlay;
    style.overlay.offset = {UI::UILayoutLength::Px(x), UI::UILayoutLength::Px(y)};
    return style;
}

struct Evidence final {
    Render::Rgba8FrameCapture frame;
    Platform::WindowMetricsSnapshot metrics;
    u64 frames = 0, resolverCalls = 0, releasedPins = 0;
    u32 retired = 0;
    bool unbound = true, layoutsMatched = false;
};

class State final : public IGameState {
public:
    explicit State(Evidence& evidence) : evidence_(evidence) {}
    ~State() override { if (borrows_ != 0) std::terminate(); }

    Core::Status onEnter(GameStateEnterContext& context) override
    {
        const auto metrics = context.primaryWindowMetrics();
        if (!metrics || metrics->logicalExtent.width < 568 || metrics->logicalExtent.height < 176)
            return Core::failure(Core::CoreErrorCode::Internal, "window too small for swatches");
        metrics_ = *metrics;
        auto& device = context.renderDevice();
        constexpr std::array spaces{Render::GpuTextureColorSpace::Linear, Render::GpuTextureColorSpace::Srgb};
        const Render::Texture2DUploadLevel level{Swatches, 1, std::as_bytes(std::span{Pixels})};
        for (u32 i = 0; i < spaces.size(); ++i)
        {
            auto texture = device.createTexture2D({
                .format = Render::GpuTextureFormat::Rgba8Unorm, .colorSpace = spaces[i],
                .sampler = {.wrapU = Render::GpuTextureWrapMode::Clamp, .wrapV = Render::GpuTextureWrapMode::Clamp,
                            .minFilter = Render::GpuTextureFilterMode::Point, .magFilter = Render::GpuTextureFilterMode::Point,
                            .mipFilter = Render::GpuTextureMipFilterMode::None},
                .levels = std::span{&level, 1}});
            if (!texture) return Core::failure(texture.error());
            textures_[i] = *texture;
            auto key = device.createTexture2DBinding(*texture);
            if (!key) return Core::failure(key.error());
            keys_[i] = *key;
        }
        auto builder = context.primaryWindowUIRootBuilder();
        if (!builder) return Core::failure(builder.error());
        auto root = builder->createRoot();
        if (!root) return Core::failure(root.error());
        root_ = std::move(*root);
        auto tree = builder->treeUpdater(root_);
        if (!tree) return Core::failure(tree.error());
        if (auto status = tree->setBoxPaint(root_.rootNodeId(), UI::makeSolidBox(UI::rgba8(0, 0, 0, 0))); !status)
            return status;
        auto resolver = builder->bindImageResolver(root_, {.userData = this, .resolve =
            [](void* owner, Core::AssetId asset, Render::FrameResourceSink& sink) noexcept
                -> Core::Result<std::optional<Render::Texture2DFrameResourceResolution>> {
                auto& state = *static_cast<State*>(owner);
                for (u32 i = 0; i < AssetIds.size(); ++i)
                {
                    if (asset != AssetIds[i]) continue;
                    ++state.evidence_.resolverCalls;
                    auto ref = state.pin(i, sink);
                    if (!ref) return Core::failure(ref.error());
                    return std::optional<Render::Texture2DFrameResourceResolution>{{*ref, Swatches, 1}};
                }
                return std::optional<Render::Texture2DFrameResourceResolution>{};
            }});
        if (!resolver) return Core::failure(resolver.error());
        resolver_ = std::move(*resolver);
        for (u32 i = 0; i < AssetIds.size(); ++i)
        {
            auto image = tree->createElement(root_.rootNodeId(), UI::makeImageElement({
                .source = {.texture = AssetIds[i], .sourcePixels = {0, 0, Swatches, 1},
                           .texturePixelExtent = {Swatches, 1}, .intrinsicLogicalSize = {Swatches, 1}},
                .fit = UI::UIImageFit::Fill, .sampling = UI::UIImageSampling::Nearest},
                i == 0 ? "Linear swatches" : "sRGB swatches",
                layout(Left, RowTops[i == 0 ? 1 : 3], Swatches * SwatchWidth, RowHeight)));
            if (!image) return Core::failure(image.error());
            images_[i] = *image;
        }
        for (u32 i = 0; i < Pixels.size(); ++i)
        {
            const auto [r, g, b, a] = Pixels[i];
            auto element = UI::makePanelElement(layout(Left + i * SwatchWidth, RowTops[2], SwatchWidth, RowHeight));
            element.visual.boxPaint = UI::makeSolidBox(UI::rgba8(r, g, b, a));
            auto node = tree->createElement(root_.rootNodeId(), element);
            if (!node) return Core::failure(node.error());
        }
        return Core::success();
    }

    void onExit(GameStateExitContext& context) noexcept override
    {
        resolver_.reset();
        root_.reset();
        auto& device = context.renderDevice();
        for (u32 i = 0; i < textures_.size(); ++i)
        {
            if (keys_[i] != 0 && !device.setTexture2DBinding(keys_[i], {})) evidence_.unbound = false;
            if (textures_[i])
            {
                Render::FramePin completion;
                if (device.retireTexture2D(textures_[i], completion)) ++evidence_.retired;
            }
        }
    }

    Core::Status updateFrame(FrameUpdateContext& context) override
    {
        ++evidence_.frames;
        auto metrics = context.primaryWindowMetrics();
        if (!metrics || metrics->logicalExtent != metrics_.logicalExtent ||
            metrics->framebufferExtent != metrics_.framebufferExtent)
            return Core::failure(Core::CoreErrorCode::Internal, "window resized during color verification");
        auto* device = context.renderDevice();
        if (!device) return Core::failure(Core::CoreErrorCode::Internal, "missing render device");
        if (evidence_.frames == 20) return device->requestPrimaryFrameCaptureOnNextPresent();
        if (evidence_.frames == 21)
        {
            auto capture = device->collectPrimaryFrameCapture();
            if (!capture) return Core::failure(capture.error());
            evidence_.frame = std::move(*capture);
            evidence_.metrics = metrics_;
        }
        if (evidence_.frames == 24) context.requestExitAfterFrame();
        return Core::success();
    }

    Core::Status updateUI(UIUpdateContext& context) override
    {
        if (evidence_.frames < 2) return Core::success();
        auto tree = context.primaryWindowUITreeUpdater(root_);
        if (!tree) return Core::failure(tree.error());
        for (u32 i = 0; i < images_.size(); ++i)
        {
            auto rect = tree->committedLayoutRect(images_[i]);
            const UI::UILogicalRect expected{Left, static_cast<float>(RowTops[i == 0 ? 1 : 3]),
                                              Swatches * SwatchWidth, RowHeight};
            if (!rect) return Core::failure(rect.error());
            if (*rect != expected) return Core::failure(Core::CoreErrorCode::Internal, "unexpected retained image layout");
        }
        evidence_.layoutsMatched = true;
        return Core::success();
    }

    Core::Status extractRenderScene(RenderSceneExtractionContext& context) const override
    {
        const float width = static_cast<float>(metrics_.logicalExtent.width);
        const float height = static_cast<float>(metrics_.logicalExtent.height);
        auto& writer = context.renderSceneWriter();
        if (auto status = writer.setClearColor({1, 1, 1, 1}); !status) return status;
        if (auto status = writer.setCamera2D({.stableCameraKey = 1, .worldWidth = width, .worldHeight = height,
                .actualPixelsPerMeter = 1.0F, .pixelSnap = Render::RenderPixelSnapPolicy::Disabled}); !status) return status;
        if (auto status = writer.setSprite2DLighting({.ambientScale = 1}); !status) return status;
        for (u32 i = 0; i < textures_.size(); ++i)
        {
            auto ref = pin(i, context.frameResourceSink());
            if (!ref) return Core::failure(ref.error());
            if (auto status = writer.addSprite2D({.texture = *ref, .stableEntityKey = i + 1,
                    .quad = Render::makeSprite2DQuad({
                        .positionX = Left + Swatches * SwatchWidth * 0.5F - width * 0.5F,
                        .positionY = height * 0.5F - RowTops[i == 0 ? 0 : 4] - RowHeight * 0.5F,
                        .widthMeters = Swatches * SwatchWidth, .heightMeters = RowHeight})}); !status) return status;
        }
        return Core::success();
    }

private:
    Core::Result<Render::FrameResourceRef> pin(u32 index, Render::FrameResourceSink& sink) const noexcept
    {
        ++borrows_;
        return sink.intern({.kind = Render::FrameResourceKind::Texture2D, .deviceBindingKey = keys_[index]},
            Render::FramePin{Render::FramePinKind::Custom, keys_[index], const_cast<State*>(this),
                [](void* owner) noexcept {
                    auto& state = *static_cast<State*>(owner);
                    if (state.borrows_ == 0) std::terminate();
                    --state.borrows_;
                    ++state.evidence_.releasedPins;
                }});
    }
    Evidence& evidence_;
    Platform::WindowMetricsSnapshot metrics_;
    std::array<Render::GpuTextureId, 2> textures_{};
    std::array<u32, 2> keys_{};
    UI::UIRootOwner root_;
    PrimaryWindowUIImageResolverRegistration resolver_;
    std::array<UI::UINodeId, 2> images_{};
    mutable u32 borrows_ = 0;
};

class Application final : public IGameApplication {
public:
    explicit Application(Evidence& evidence) : evidence_(evidence) {}
    Core::Result<std::unique_ptr<IGameState>> createInitialState(GameStartupContext&) override
    { return std::unique_ptr<IGameState>{std::make_unique<State>(evidence_)}; }
private:
    Evidence& evidence_;
};

int fail(std::string_view stage, std::string_view message)
{
    Core::JsonWriter json(std::cout);
    json.beginObject(); json.member("status", "error"); json.member("stage", stage);
    json.member("message", message); json.endObject(); std::cout << std::endl;
    return 1;
}

int run(int argc, char** argv)
{
    if (argc != 3) return fail("arguments", "expected <d3d11|d3d12> capture.ppm");
    const std::string_view api(argv[1]);
    Render::RendererApi renderer;
    if (api == "d3d11") renderer = Render::RendererApi::Direct3D11;
    else if (api == "d3d12") renderer = Render::RendererApi::Direct3D12;
    else return fail("arguments", "expected d3d11 or d3d12");
    const auto& build = Core::buildInfo();
    if (build.version != TINA_EXPECTED_SDK_VERSION || build.buildId != TINA_EXPECTED_SDK_BUILD_ID)
        return fail("identity", "linked SDK differs from configured installed package");
    auto config = EngineConfig::Defaults();
    config.applicationName = "Tina installed SDK direct color check";
    config.primaryWindow.title = config.applicationName;
    config.primaryWindow.initialLogicalExtent = {640, 240};
    config.primaryWindow.resizable = false;
    config.rendererApi = renderer; // Explicit API disables fallback.
    config.renderVsync = false;
    Evidence evidence;
    Application application(evidence);
    auto host = Desktop::CreateEngine(config);
    if (!host) return fail("create", host.error().message);
    auto result = (*host)->run(application);
    host->reset();
    if (!result) return fail("run", result.error().message);
    if (*result != RunExitReason::GameRequestedExitAfterCurrentFrame || evidence.frames != 24 ||
        evidence.retired != 2 || !evidence.unbound || !evidence.layoutsMatched ||
        evidence.resolverCalls == 0 || evidence.releasedPins == 0 || evidence.frame.empty())
        return fail("lifecycle", "incomplete integration evidence");
    const auto& frame = evidence.frame;
    if (frame.width != evidence.metrics.framebufferExtent.width ||
        frame.height != evidence.metrics.framebufferExtent.height ||
        frame.rgba8Pixels.size() != static_cast<usize>(frame.width) * frame.height * 4)
        return fail("capture", "unexpected capture extent or storage");
    std::ofstream ppm(argv[2], std::ios::binary);
    ppm << "P6\n" << frame.width << ' ' << frame.height << "\n255\n";
    for (usize offset = 0; offset < frame.rgba8Pixels.size(); offset += 4)
        ppm.write(reinterpret_cast<const char*>(frame.rgba8Pixels.data() + offset), 3);
    ppm.close();
    if (!ppm) return fail("capture", "failed to write PPM");
    Core::JsonWriter json(std::cout);
    json.beginObject();
    json.member("status", "ok"); json.member("api", api);
    json.member("sdkVersion", build.version); json.member("sdkBuildId", build.buildId);
    json.member("sdkConfiguration", build.configuration); json.member("frames", evidence.frames);
    json.member("width", frame.width); json.member("height", frame.height);
    json.member("logicalWidth", evidence.metrics.logicalExtent.width);
    json.member("logicalHeight", evidence.metrics.logicalExtent.height);
    json.member("contentScaleX", evidence.metrics.contentScale.x);
    json.member("contentScaleY", evidence.metrics.contentScale.y);
    json.member("swatches", Swatches); json.member("retired", evidence.retired);
    json.member("resolverCalls", evidence.resolverCalls); json.member("releasedPins", evidence.releasedPins);
    json.member("layoutsMatched", evidence.layoutsMatched);
    json.endObject(); std::cout << std::endl;
    return json.failed() || !std::cout.good() ? 1 : 0;
}
} // namespace

int main(int argc, char** argv)
{
    try { return run(argc, argv); }
    catch (const std::exception& error) { return fail("exception", error.what()); }
}
