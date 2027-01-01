// Installed-SDK pixel probe. The drivers independently decode BC blocks
// and compares premultiplied-alpha Sprite2D output against an opaque white clear.
// Unavailable backends and failed captures fail this gate.
#include <tina/asset/AssetGpuTexture.hpp>
#include <tina/asset/CatalogPackage.hpp>
#include <tina/asset_format/Texture2DPayload.hpp>
#include <tina/core/BuildInfo.hpp>
#include <tina/core/error/Error.hpp>
#include <tina/core/text/JsonWriter.hpp>
#include <tina/desktop/DesktopEngine.hpp>
#include <tina/render/RenderScene.hpp>
#include <tina/runtime/GameApplication.hpp>
#include <tina/runtime/PhaseContexts.hpp>

#include <exception>
#include <fstream>
#include <iostream>
#include <memory>
#include <memory_resource>
#include <string_view>
#include <utility>

namespace {
using namespace Tina;
using Core::u32;
using Core::u64;
using Core::usize;
constexpr float CameraWidth = 640.0F, CameraHeight = 400.0F;
constexpr u32 BaseX = 32, BaseY = 32, BaseExtent = 256;
constexpr u32 MinX = 400, MinY = 64;

struct Evidence final {
    Render::Rgba8FrameCapture frame;
    Render::RenderStatistics statistics;
    u64 frames = 0;
    bool retired = false;
    bool rejected = false;
};

class State final : public IGameState {
public:
    State(const Asset::CookedAssetFile& asset, Evidence& evidence, bool expectRejection)
        : asset_(asset), evidence_(evidence), expectRejection_(expectRejection) {}
    ~State() override { if (borrows_ != 0) std::terminate(); }
    Core::Status onEnter(GameStateEnterContext& context) override
    {
        auto& device = context.renderDevice();
        auto texture = Asset::uploadTexture2DFromCooked(device, asset_);
        if (!texture)
        {
            if (expectRejection_ && texture.error().code == Render::RenderErrorCode::InvalidTextureUpload &&
                texture.error().message.find("multiples of 4") != std::string::npos)
            {
                evidence_.rejected = true;
                return Core::success();
            }
            return Core::failure(texture.error());
        }
        texture_ = *texture;
        auto key = device.createTexture2DBinding(texture_);
        if (!key) return Core::failure(key.error());
        key_ = *key;
        return Core::success();
    }
    void onExit(GameStateExitContext& context) noexcept override
    {
        auto& device = context.renderDevice();
        if (key_ != 0) static_cast<void>(device.setTexture2DBinding(key_, {}));
        if (texture_)
        {
            Render::FramePin completion;
            evidence_.retired = static_cast<bool>(device.retireTexture2D(texture_, completion));
        }
    }
    Core::Status updateFrame(FrameUpdateContext& context) override
    {
        ++evidence_.frames;
        if (evidence_.rejected)
        {
            context.requestExitAfterFrame();
            return Core::success();
        }
        auto* device = context.renderDevice();
        if (!device) return Core::failure(Core::CoreErrorCode::Internal, "missing render device");
        if (evidence_.frames == 8 || evidence_.frames == 20)
            return device->requestPrimaryFrameCaptureOnNextPresent();
        if (evidence_.frames == 9 || evidence_.frames == 21)
        {
            auto capture = device->collectPrimaryFrameCapture();
            if (!capture) return Core::failure(capture.error());
            width_ = capture->width;
            height_ = capture->height;
            if (width_ < 512 || height_ < 320)
                return Core::failure(Core::CoreErrorCode::Internal, "capture is too small");
            if (evidence_.frames == 21) evidence_.frame = std::move(*capture);
        }
        if (evidence_.frames == 24)
        {
            evidence_.statistics = device->statistics();
            context.requestExitAfterFrame();
        }
        return Core::success();
    }
    Core::Status extractRenderScene(RenderSceneExtractionContext& context) const override
    {
        if (evidence_.rejected) return Core::success();
        auto& writer = context.renderSceneWriter();
        if (auto status = writer.setClearColor({1.0F, 1.0F, 1.0F, 1.0F}); !status)
            return status;
        if (auto status = writer.setCamera2D({
                .stableCameraKey = 1, .worldWidth = CameraWidth, .worldHeight = CameraHeight,
                .actualPixelsPerMeter = 1.0F, .pixelSnap = Render::RenderPixelSnapPolicy::Disabled}); !status)
            return status;
        if (auto status = writer.setSprite2DLighting({.ambientScale = 1.0F}); !status) return status;
        ++borrows_;
        auto texture = context.frameResourceSink().intern(
            {.kind = Render::FrameResourceKind::Texture2D, .deviceBindingKey = key_},
            Render::FramePin{Render::FramePinKind::Custom, key_, const_cast<State*>(this),
                [](void* owner) noexcept {
                    auto& state = *static_cast<State*>(owner);
                    if (state.borrows_ == 0) std::terminate();
                    --state.borrows_;
                }});
        if (!texture) return Core::failure(texture.error());
        const auto add = [&](u32 x, u32 y, u32 extent, u64 id) {
            return writer.addSprite2D({
                .texture = *texture, .stableEntityKey = id,
                .quad = Render::makeSprite2DQuad({
                    .positionX = ((static_cast<float>(x) + extent * 0.5F) / width_ - 0.5F) * CameraWidth,
                    .positionY = (0.5F - (static_cast<float>(y) + extent * 0.5F) / height_) * CameraHeight,
                    .widthMeters = extent * CameraWidth / width_,
                    .heightMeters = extent * CameraHeight / height_}),
                .visible = true});
        };
        if (auto status = add(BaseX, BaseY, BaseExtent, 1); !status) return status;
        return add(MinX, MinY, 1, 2);
    }
private:
    const Asset::CookedAssetFile& asset_;
    Evidence& evidence_;
    bool expectRejection_ = false;
    Render::GpuTextureId texture_{};
    u32 key_ = 0;
    u32 width_ = 640, height_ = 400;
    mutable u32 borrows_ = 0;
};

class Application final : public IGameApplication {
public:
    Application(const Asset::CookedAssetFile& asset, Evidence& evidence, bool expectRejection)
        : asset_(asset), evidence_(evidence), expectRejection_(expectRejection) {}
    Core::Result<std::unique_ptr<IGameState>> createInitialState(GameStartupContext&) override
    { return std::unique_ptr<IGameState>{std::make_unique<State>(asset_, evidence_, expectRejection_)}; }
private:
    const Asset::CookedAssetFile& asset_;
    Evidence& evidence_;
    bool expectRejection_ = false;
};

int fail(std::string_view stage, std::string_view message)
{
    Core::JsonWriter json(std::cout);
    json.beginObject();
    json.member("status", "error");
    json.member("stage", stage);
    json.member("message", message);
    json.endObject();
    std::cout << std::endl;
    return 1;
}

int run(int argc, char** argv)
{
    if (argc != 5) return fail("arguments", "expected catalogRoot capture.ppm payload.bin <d3d11|d3d12>");
    const std::string_view api(argv[4]);
    Render::RendererApi renderer;
    if (api == "d3d11") renderer = Render::RendererApi::Direct3D11;
    else if (api == "d3d12") renderer = Render::RendererApi::Direct3D12;
    else return fail("arguments", "expected d3d11 or d3d12");
    const auto& build = Core::buildInfo();
    if (build.version != TINA_EXPECTED_SDK_VERSION || build.buildId != TINA_EXPECTED_SDK_BUILD_ID)
        return fail("identity", "linked SDK differs from the configured installed package");
    std::pmr::unsynchronized_pool_resource memory;
    auto catalog = Asset::openCatalogPackage(argv[1], {.manifest = {.catalog = {.memoryResource = &memory}}});
    if (!catalog) return fail("catalog", catalog.error().message);
    if (catalog->entryCount() != 1 || catalog->entry(0)->assetKind != AssetFormat::AssetKind::Texture2D)
        return fail("catalog", "expected exactly one Texture2D");
    auto asset = Asset::loadCookedAssetFromCatalog(*catalog, catalog->entry(0)->assetId, {.memoryResource = &memory});
    if (!asset) return fail("asset", asset.error().message);
    auto view = AssetFormat::parseTexture2DPayload(asset->payload());
    if (!view) return fail("payload", view.error().message);
    if (view->pixelFormat != AssetFormat::Texture2DPixelFormat::Rgba8Unorm &&
        view->pixelFormat != AssetFormat::Texture2DPixelFormat::Bc1Rgba &&
        view->pixelFormat != AssetFormat::Texture2DPixelFormat::Bc3Rgba &&
        view->pixelFormat != AssetFormat::Texture2DPixelFormat::Bc7Rgba)
        return fail("payload", "expected RGBA8, BC1, BC3 or BC7");
    {
        std::ofstream payload(argv[3], std::ios::binary);
        payload.write(reinterpret_cast<const char*>(asset->payload().data()), static_cast<std::streamsize>(asset->payload().size()));
        payload.close();
        if (!payload) return fail("payload", "failed to save cooked payload");
    }
    auto config = EngineConfig::Defaults();
    config.applicationName = "Tina BC texture installed SDK GPU check";
    config.primaryWindow.title = config.applicationName;
    config.primaryWindow.initialLogicalExtent = {640, 400};
    // An explicit API disables fallback and Tina rejects a different selected backend.
    config.rendererApi = renderer;
    config.renderVsync = false;
    Evidence evidence;
    const bool blockCompressed = view->pixelFormat == AssetFormat::Texture2DPixelFormat::Bc1Rgba ||
                                 view->pixelFormat == AssetFormat::Texture2DPixelFormat::Bc3Rgba ||
                                 view->pixelFormat == AssetFormat::Texture2DPixelFormat::Bc7Rgba;
    const bool expectRejection = blockCompressed && (view->width % 4 != 0 || view->height % 4 != 0);
    Application application(*asset, evidence, expectRejection);
    auto host = Desktop::CreateEngine(config);
    if (!host) return fail("create", host.error().message);
    auto result = (*host)->run(application);
    host->reset();
    if (!result) return fail("run", result.error().message);
    if (*result != RunExitReason::GameRequestedExitAfterCurrentFrame ||
        evidence.rejected != expectRejection ||
        (expectRejection ? evidence.frames != 1 :
         (evidence.frames != 24 || !evidence.retired || evidence.frame.empty())))
        return fail("lifecycle", "incomplete evidence");
    const auto& capture = evidence.frame;
    if (!evidence.rejected)
    {
        std::ofstream ppm(argv[2], std::ios::binary);
        ppm << "P6\n" << capture.width << ' ' << capture.height << "\n255\n";
        for (usize offset = 0; offset < capture.rgba8Pixels.size(); offset += 4)
            ppm.write(reinterpret_cast<const char*>(capture.rgba8Pixels.data() + offset), 3);
        ppm.close();
        if (!ppm) return fail("capture", "failed to save PPM");
    }
    Core::JsonWriter json(std::cout);
    json.beginObject();
    json.member("status", "ok");
    json.member("api", api);
    json.member("sdkVersion", build.version);
    json.member("sdkBuildId", build.buildId);
    json.member("sdkConfiguration", build.configuration);
    json.member("frames", evidence.frames);
    json.member("width", capture.width);
    json.member("height", capture.height);
    json.member("textureWidth", view->width);
    json.member("textureHeight", view->height);
    json.member("format", static_cast<u32>(view->pixelFormat));
    json.member("levels", static_cast<u32>(view->levelCount));
    json.member("uploadedLevels", evidence.statistics.uploadedTextureLevels);
    json.member("retired", evidence.retired);
    json.member("uploadRejected", evidence.rejected);
    json.member("baseX", BaseX); json.member("baseY", BaseY); json.member("baseExtent", BaseExtent);
    json.member("minX", MinX); json.member("minY", MinY);
    json.member("backgroundR", 255U); json.member("backgroundG", 255U); json.member("backgroundB", 255U);
    json.member("backgroundX", 0U); json.member("backgroundY", 0U);
    json.endObject();
    std::cout << std::endl;
    return json.failed() || !std::cout.good() ? 1 : 0;
}
} // namespace

int main(int argc, char** argv)
{
    try { return run(argc, argv); }
    catch (const std::exception& error) { return fail("exception", error.what()); }
}
