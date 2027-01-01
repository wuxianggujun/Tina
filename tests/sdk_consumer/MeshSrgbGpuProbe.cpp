// Installed-SDK consumer. Pixel expectations are independently computed by Python.
#include <tina/core/BuildInfo.hpp>
#include <tina/core/text/JsonWriter.hpp>
#include <tina/desktop/DesktopEngine.hpp>
#include <tina/runtime/GameApplication.hpp>
#include <tina/runtime/PhaseContexts.hpp>

#include <algorithm>
#include <array>
#include <cmath>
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
using Core::u16;
using Core::u32;
using Core::u64;
using Core::usize;
using Pixel = std::array<u8, 4>;
constexpr u32 Swatches = 24, Rows = 16;
constexpr float Left = 16, Top = 16, CellWidth = 24, RowStep = 20, QuadWidth = 20, QuadHeight = 12;
constexpr std::array<float, 16> IdentityPalette{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
constexpr std::array<u32, 6> Indices{0, 1, 2, 0, 2, 3};
constexpr auto Pixels = [] {
    std::array<Pixel, Swatches> pixels{};
    constexpr std::array<u8, 12> gray{0, 1, 9, 10, 11, 12, 21, 54, 128, 199, 254, 255};
    for (u32 i = 0; i < gray.size(); ++i) pixels[i] = {gray[i], gray[i], gray[i], 255};
    constexpr std::array<u8, 6> alpha{0, 1, 64, 128, 192, 254};
    for (u32 i = 0; i < alpha.size(); ++i)
    {
        pixels[12 + i] = {21, 20, 39, alpha[i]};
        pixels[18 + i] = {54, 199, 188, alpha[i]};
    }
    return pixels;
}();

double decode(u8 value)
{
    const double channel = value / 255.0;
    return channel <= 0.04045 ? channel / 12.92 : std::pow((channel + 0.055) / 1.055, 2.4);
}

// RGBA8 cannot represent every decoded value. The Linear control stores the
// ceiling and multiplies by this independent float factor to restore radiance.
float correction(u8 value)
{
    const double radiance = decode(value);
    const double stored = std::ceil(radiance * 255.0);
    return stored == 0 ? 1.0F : static_cast<float>(radiance * 255.0 / stored);
}

struct Evidence final {
    Render::Rgba8FrameCapture capture;
    Platform::WindowMetricsSnapshot metrics;
    Render::RenderStatistics statistics;
    u64 frames = 0, pins = 0, releasedPins = 0;
    u64 peakLiveRenderTextures = 0;
    u32 retiredTextures = 0, retiredMeshes = 0, completedTextures = 0, completedMeshes = 0, clearedMaterials = 0;
    bool cleanupOk = true;
};

class State final : public IGameState {
public:
    State(Evidence& evidence, bool hdr, bool staticOnly) : evidence_(evidence), hdr_(hdr), staticOnly_(staticOnly) {}
    ~State() override { if (borrows_ != 0) std::terminate(); }

    Core::Status onEnter(GameStateEnterContext& context) override
    {
        auto metrics = context.primaryWindowMetrics();
        if (!metrics || metrics->logicalExtent.width != 640 || metrics->logicalExtent.height != 360)
            return Core::failure(Core::CoreErrorCode::Internal, "expected a 640x360 logical window");
        evidence_.metrics = *metrics;
        auto& device = context.renderDevice();
        auto linearPixels = Pixels;
        for (auto& pixel : linearPixels)
            for (u32 channel = 0; channel < 3; ++channel)
                pixel[channel] = static_cast<u8>(std::ceil(decode(pixel[channel]) * 255.0));
        for (u32 space = 0; space < 2; ++space)
        {
            const auto& pixels = space == 0 ? Pixels : linearPixels;
            const Render::Texture2DUploadLevel level{Swatches, 1, std::as_bytes(std::span{pixels})};
            auto texture = device.createTexture2D({.format = Render::GpuTextureFormat::Rgba8Unorm,
                .colorSpace = space == 0 ? Render::GpuTextureColorSpace::Srgb : Render::GpuTextureColorSpace::Linear,
                .sampler = {.wrapU = Render::GpuTextureWrapMode::Clamp, .wrapV = Render::GpuTextureWrapMode::Clamp,
                    .minFilter = Render::GpuTextureFilterMode::Point, .magFilter = Render::GpuTextureFilterMode::Point,
                    .mipFilter = Render::GpuTextureMipFilterMode::None}, .levels = std::span{&level, 1}});
            if (!texture) return Core::failure(texture.error());
            textures_[space] = *texture;
        }
        for (u32 i = 0; i < Swatches; ++i)
        {
            const float u = (static_cast<float>(i) + 0.5F) / Swatches;
            const std::array<float, 48> vertices{
                -0.5F, -0.5F, 0, 0, 0, 1, 1, 0, 0, 1, u, 0.5F,
                 0.5F, -0.5F, 0, 0, 0, 1, 1, 0, 0, 1, u, 0.5F,
                 0.5F,  0.5F, 0, 0, 0, 1, 1, 0, 0, 1, u, 0.5F,
                -0.5F,  0.5F, 0, 0, 0, 1, 1, 0, 0, 1, u, 0.5F};
            const std::array<u16, 16> joints{};
            constexpr std::array<u16, 16> weights{65535, 0, 0, 0, 65535, 0, 0, 0, 65535, 0, 0, 0, 65535, 0, 0, 0};
            for (u32 skin = 0; skin < 2; ++skin)
            {
                auto mesh = skin == 0 ? device.createStaticMesh({4, 6, vertices, Indices})
                    : device.createSkinnedMesh({4, 6, 1, vertices, joints, weights, Indices});
                if (!mesh) return Core::failure(mesh.error());
                const u32 index = skin * Swatches + i;
                meshes_[index] = *mesh;
                auto key = device.createMesh3DBinding(*mesh);
                if (!key) return Core::failure(key.error());
                meshKeys_[index] = *key;
            }
        }
        for (u32 role = 0; role < 2; ++role)
            for (u32 blend = 0; blend < 2; ++blend)
                for (u32 space = 0; space < 2; ++space)
                    for (u32 i = 0; i < Swatches; ++i)
                    {
                        const auto& pixel = Pixels[i];
                        Render::Mesh3DMaterialBindingDesc material;
                        material.baseColorTexture = textures_[space];
                        material.alphaMode = blend == 0 ? Render::Mesh3DAlphaMode::Opaque : Render::Mesh3DAlphaMode::Blend;
                        if (role == 1)
                        {
                            material.emissiveTexture = textures_[space];
                            material.emissiveFactorR = 0.5F * (space == 0 ? 1.0F : correction(pixel[0]));
                            material.emissiveFactorG = 0.5F * (space == 0 ? 1.0F : correction(pixel[1]));
                            material.emissiveFactorB = 0.5F * (space == 0 ? 1.0F : correction(pixel[2]));
                        }
                        auto key = device.createMesh3DMaterialBinding(material);
                        if (!key) return Core::failure(key.error());
                        materialKeys_[materialIndex(role, blend, space, i)] = *key;
                    }
        return Core::success();
    }

    void onExit(GameStateExitContext& context) noexcept override
    {
        auto& device = context.renderDevice();
        evidence_.statistics = device.statistics();
        for (auto key : materialKeys_)
            if (key != 0)
            {
                if (device.clearMesh3DMaterialBinding(key)) ++evidence_.clearedMaterials;
                else evidence_.cleanupOk = false;
            }
        for (u32 i = 0; i < meshes_.size(); ++i)
        {
            if (meshKeys_[i] != 0 && !device.setMesh3DBinding(meshKeys_[i], {})) evidence_.cleanupOk = false;
            if (meshes_[i])
            {
                Render::FramePin completion{Render::FramePinKind::Custom, i + 1, &evidence_,
                    [](void* owner) noexcept { ++static_cast<Evidence*>(owner)->completedMeshes; }};
                if (device.retireGpuMesh(meshes_[i], completion)) ++evidence_.retiredMeshes;
                else evidence_.cleanupOk = false;
            }
        }
        for (u32 i = 0; i < textures_.size(); ++i)
            if (textures_[i])
            {
                Render::FramePin completion{Render::FramePinKind::Custom, i + 1, &evidence_,
                    [](void* owner) noexcept { ++static_cast<Evidence*>(owner)->completedTextures; }};
                if (device.retireTexture2D(textures_[i], completion)) ++evidence_.retiredTextures;
                else evidence_.cleanupOk = false;
            }
    }

    Core::Status updateFrame(FrameUpdateContext& context) override
    {
        ++evidence_.frames;
        const auto metrics = context.primaryWindowMetrics();
        if (!metrics || metrics->logicalExtent != evidence_.metrics.logicalExtent ||
            metrics->framebufferExtent != evidence_.metrics.framebufferExtent)
            return Core::failure(Core::CoreErrorCode::Internal, "window resized during color verification");
        auto* device = context.renderDevice();
        if (!device) return Core::failure(Core::CoreErrorCode::Internal, "missing render device");
        evidence_.peakLiveRenderTextures = std::max(evidence_.peakLiveRenderTextures,
                                                   device->statistics().liveRenderTextures);
        if (evidence_.frames == 20) return device->requestPrimaryFrameCaptureOnNextPresent();
        if (evidence_.frames == 21)
        {
            auto capture = device->collectPrimaryFrameCapture();
            if (!capture) return Core::failure(capture.error());
            evidence_.capture = std::move(*capture);
        }
        if (evidence_.frames == 24) context.requestExitAfterFrame();
        return Core::success();
    }

    Core::Status extractRenderScene(RenderSceneExtractionContext& context) const override
    {
        auto& writer = context.renderSceneWriter();
        if (auto status = writer.setClearColor({1, 1, 1, 1}); !status) return status;
        if (auto status = writer.setPerspectiveCamera({.stableCameraKey = 1, .verticalFovDegrees = 90,
                .nearPlaneMeters = 0.1F, .farPlaneMeters = 1000}); !status) return status;
        if (auto status = writer.setMesh3DLighting({.ambientScale = 0.5F}); !status) return status;
        if (hdr_)
            if (auto status = context.setPrimaryPostProcess({.enabled = true,
                    .toneMapping = {.operation = Render::ToneMappingOperator::None}}); !status) return status;
        for (u32 row = 0; row < Rows; ++row)
        {
            const u32 space = row % 2, blend = (row / 2) % 2, skin = (row / 4) % 2, role = row / 8;
            if (staticOnly_ && skin == 1) continue;
            for (u32 i = 0; i < Swatches; ++i)
            {
                auto mesh = pin(skin == 0 ? Render::FrameResourceKind::Mesh3DGeometry : Render::FrameResourceKind::SkinnedMesh3DGeometry,
                                meshKeys_[skin * Swatches + i], context.frameResourceSink());
                if (!mesh) return Core::failure(mesh.error());
                auto material = pin(Render::FrameResourceKind::Mesh3DMaterial,
                                    materialKeys_[materialIndex(role, blend, space, i)], context.frameResourceSink());
                if (!material) return Core::failure(material.error());
                Render::RenderLinearColor factor;
                if (role == 1) factor = {0, 0, 0, 1};
                else if (space == 1) factor = {correction(Pixels[i][0]), correction(Pixels[i][1]), correction(Pixels[i][2]), 1};
                const Render::RenderTransform3DInput transform{
                    .pose = {.positionX = Left + i * CellWidth + QuadWidth * 0.5F - 320,
                             .positionY = 180 - Top - row * RowStep - QuadHeight * 0.5F, .positionZ = -180},
                    .scaleX = QuadWidth, .scaleY = QuadHeight};
                const auto alpha = blend == 0 ? Render::Mesh3DAlphaMode::Opaque : Render::Mesh3DAlphaMode::Blend;
                const auto status = skin == 0
                    ? writer.addMesh3D({.mesh = *mesh, .material = *material, .stableEntityKey = row * Swatches + i + 1,
                        .worldTransform = transform, .localBounds = {.radius = 1}, .baseColorFactor = factor, .alphaMode = alpha, .doubleSided = true})
                    : writer.addSkinnedMesh3D({.mesh = *mesh, .material = *material, .stableEntityKey = row * Swatches + i + 1,
                        .worldTransform = transform, .localBounds = {.radius = 1}, .baseColorFactor = factor,
                        .paletteColumnMajorJointMatrices = IdentityPalette, .alphaMode = alpha, .doubleSided = true});
                if (!status) return status;
            }
        }
        return Core::success();
    }

private:
    static constexpr u32 materialIndex(u32 role, u32 blend, u32 space, u32 swatch)
    { return ((role * 2 + blend) * 2 + space) * Swatches + swatch; }

    Core::Result<Render::FrameResourceRef> pin(Render::FrameResourceKind kind, u32 key, Render::FrameResourceSink& sink) const noexcept
    {
        ++borrows_;
        ++evidence_.pins;
        return sink.intern({.kind = kind, .deviceBindingKey = key},
            Render::FramePin{Render::FramePinKind::Custom, key, const_cast<State*>(this),
                [](void* owner) noexcept {
                    auto& state = *static_cast<State*>(owner);
                    if (state.borrows_ == 0) std::terminate();
                    --state.borrows_;
                    ++state.evidence_.releasedPins;
                }});
    }
    Evidence& evidence_;
    bool hdr_;
    bool staticOnly_;
    std::array<Render::GpuTextureId, 2> textures_{};
    std::array<Render::GpuMeshId, Swatches * 2> meshes_{};
    std::array<u32, Swatches * 2> meshKeys_{};
    std::array<u32, Swatches * 8> materialKeys_{};
    mutable u32 borrows_ = 0;
};

class Application final : public IGameApplication {
public:
    Application(Evidence& evidence, bool hdr, bool staticOnly) : evidence_(evidence), hdr_(hdr), staticOnly_(staticOnly) {}
    Core::Result<std::unique_ptr<IGameState>> createInitialState(GameStartupContext&) override
    { return std::unique_ptr<IGameState>{std::make_unique<State>(evidence_, hdr_, staticOnly_)}; }
private:
    Evidence& evidence_;
    bool hdr_;
    bool staticOnly_;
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
    if (argc != 4 && argc != 5) return fail("arguments", "expected <d3d11|d3d12> <direct|hdr> capture.ppm [static-only]");
    const bool staticOnly = argc == 5 && std::string_view(argv[4]) == "static-only";
    if (argc == 5 && !staticOnly) return fail("arguments", "expected static-only diagnostic mode");
    const std::string_view api(argv[1]), path(argv[2]);
    Render::RendererApi renderer;
    if (api == "d3d11") renderer = Render::RendererApi::Direct3D11;
    else if (api == "d3d12") renderer = Render::RendererApi::Direct3D12;
    else return fail("arguments", "expected d3d11 or d3d12");
    if (path != "direct" && path != "hdr") return fail("arguments", "expected direct or hdr");
    const auto& build = Core::buildInfo();
    if (build.version != TINA_EXPECTED_SDK_VERSION || build.buildId != TINA_EXPECTED_SDK_BUILD_ID)
        return fail("identity", "linked SDK differs from the configured package");
    auto config = EngineConfig::Defaults();
    config.applicationName = "Tina installed SDK Mesh3D sRGB check";
    config.primaryWindow.title = config.applicationName;
    config.primaryWindow.initialLogicalExtent = {640, 360};
    config.primaryWindow.resizable = false;
    config.rendererApi = renderer; // An explicit API disables fallback.
    config.renderVsync = false;
    Evidence evidence;
    Application application(evidence, path == "hdr", staticOnly);
    auto host = Desktop::CreateEngine(config);
    if (!host) return fail("create", host.error().message);
    auto result = (*host)->run(application);
    host->reset();
    if (!result) return fail("run", result.error().message);
    if (*result != RunExitReason::GameRequestedExitAfterCurrentFrame || evidence.frames != 24 ||
        !evidence.cleanupOk || evidence.retiredTextures != 2 || evidence.completedTextures != 2 ||
        evidence.retiredMeshes != Swatches * 2 || evidence.completedMeshes != Swatches * 2 ||
        evidence.clearedMaterials != Swatches * 8 || evidence.pins == 0 || evidence.pins != evidence.releasedPins)
        return fail("lifecycle", "incomplete pin, material or retirement evidence");
    const auto& frame = evidence.capture;
    if (frame.empty() || frame.width != evidence.metrics.framebufferExtent.width ||
        frame.height != evidence.metrics.framebufferExtent.height ||
        frame.rgba8Pixels.size() != static_cast<usize>(frame.width) * frame.height * 4)
        return fail("capture", "unexpected capture extent or storage");
    std::ofstream ppm(argv[3], std::ios::binary);
    ppm << "P6\n" << frame.width << ' ' << frame.height << "\n255\n";
    for (usize offset = 0; offset < frame.rgba8Pixels.size(); offset += 4)
        ppm.write(reinterpret_cast<const char*>(frame.rgba8Pixels.data() + offset), 3);
    ppm.close();
    if (!ppm) return fail("capture", "failed to write PPM");
    Core::JsonWriter json(std::cout);
    json.beginObject();
    json.member("status", "ok"); json.member("api", api); json.member("path", path);
    json.member("sdkVersion", build.version); json.member("sdkBuildId", build.buildId);
    json.member("sdkConfiguration", build.configuration); json.member("frames", evidence.frames);
    json.member("width", frame.width); json.member("height", frame.height);
    json.member("logicalWidth", evidence.metrics.logicalExtent.width);
    json.member("logicalHeight", evidence.metrics.logicalExtent.height);
    json.member("swatches", Swatches); json.member("rows", Rows);
    json.member("pins", evidence.pins); json.member("releasedPins", evidence.releasedPins);
    json.member("retiredTextures", evidence.retiredTextures); json.member("completedTextures", evidence.completedTextures);
    json.member("retiredMeshes", evidence.retiredMeshes); json.member("completedMeshes", evidence.completedMeshes);
    json.member("clearedMaterials", evidence.clearedMaterials);
    json.member("submitted", evidence.statistics.submitted); json.member("presented", evidence.statistics.presented);
    json.member("postProcessChains", evidence.statistics.postProcessChainsExecuted);
    json.member("postProcessPasses", evidence.statistics.postProcessPassesPlanned);
    json.member("liveRenderTextures", evidence.statistics.liveRenderTextures);
    json.member("peakLiveRenderTextures", evidence.peakLiveRenderTextures);
    json.member("uploadedTextureLevels", evidence.statistics.uploadedTextureLevels);
    json.member("staticItems", evidence.statistics.lastPrimaryScene.submittedMesh3DCount);
    json.member("skinnedItems", evidence.statistics.lastPrimaryScene.submittedSkinnedMesh3DCount);
    json.member("staticVisible", evidence.statistics.lastPrimaryScene.visibleMesh3DCount);
    json.member("staticBatches", evidence.statistics.lastPrimaryScene.mesh3DBatchCount);
    json.member("skinnedVisible", evidence.statistics.lastPrimaryScene.visibleSkinnedMesh3DCount);
    json.member("staticOnly", staticOnly);
    json.endObject(); std::cout << std::endl;
    return 0;
}
} // namespace

int main(int argc, char** argv)
{
    try { return run(argc, argv); }
    catch (const std::exception& error) { return fail("exception", error.what()); }
    catch (...) { return fail("exception", "unknown exception"); }
}
