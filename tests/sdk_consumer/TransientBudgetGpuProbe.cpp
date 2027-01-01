// Installed-SDK probe. Only this diagnostic wrapper submits/retries frames.
// State code keeps the ordinary Desktop lifecycle and never drives a device.
#include <tina/core/BuildInfo.hpp>
#include <tina/core/text/JsonWriter.hpp>
#include <tina/desktop/DesktopEngine.hpp>
#include <tina/render/RenderFramePacket.hpp>
#include <tina/runtime/GameApplication.hpp>
#include <tina/runtime/PhaseContexts.hpp>

#include <array>
#include <exception>
#include <fstream>
#include <iostream>
#include <memory>
#include <optional>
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
constexpr u32 Frames = 12;

struct Evidence final {
    Render::Rgba8FrameCapture capture;
    Render::RenderStatistics beforeShutdown{}, afterShutdown{};
    u64 frames = 0, rejected = 0, accepted = 0, pins = 0, releasedPins = 0;
    u64 completedTextures = 0;
    u32 destroyedTargets = 0;
    bool cleanupOk = true;
};

Core::Status invalid(std::string_view message)
{
    return Core::failure(Core::CoreErrorCode::Internal, message);
}

class Device final : public Render::IRenderDevice {
public:
    Device(std::unique_ptr<IRenderDevice> device, Evidence& evidence, bool sprite)
        : device_(std::move(device)), evidence_(evidence), sprite_(sprite) {}
    ~Device() override { shutdown(); }

    Core::Result<Render::RenderFrameSubmission> submitFrame(const Render::RenderFrame& original) override
    {
        if (!ready_)
        {
            if (auto status = initialize(original); !status) return Core::failure(status.error());
            ready_ = true;
        }
        if (!original.primaryWindowSurface || original.primaryWindowSurface->framebufferExtent != extent_)
            return Core::failure(Core::CoreErrorCode::Internal, "surface changed during budget probe");
        if (auto status = packet_.beginFrame(original.frameIndex); !status) return Core::failure(status.error());
        if (auto status = scene_->beginFrame(); !status) return Core::failure(status.error());
        auto writer = scene_->writer();
        if (auto status = writer.setClearColor({0, 0, 0, 1}); !status) return Core::failure(status.error());
        if (sprite_)
        {
            ++evidence_.pins;
            auto ref = packet_.intern({.kind = Render::FrameResourceKind::Texture2D, .deviceBindingKey = textureKey_},
                Render::FramePin{Render::FramePinKind::Custom, textureKey_, &evidence_, [](void* owner) noexcept {
                    ++static_cast<Evidence*>(owner)->releasedPins;
                }});
            if (!ref) return Core::failure(ref.error());
            if (auto status = writer.setCamera2D({.stableCameraKey = 1,
                    .worldWidth = static_cast<float>(extent_.width), .worldHeight = static_cast<float>(extent_.height),
                    .actualPixelsPerMeter = 1, .pixelSnap = Render::RenderPixelSnapPolicy::Disabled}); !status)
                return Core::failure(status.error());
            if (auto status = writer.setSprite2DLighting({.ambientScale = 1}); !status)
                return Core::failure(status.error());
            if (auto status = writer.addSprite2D({.texture = *ref, .stableEntityKey = 1,
                    .quad = Render::makeSprite2DQuad({.positionX = 20 - extent_.width * 0.5F,
                        .positionY = extent_.height * 0.5F - 20, .widthMeters = 24, .heightMeters = 24})}); !status)
                return Core::failure(status.error());
        }
        auto scene = scene_->commit();
        if (!scene) return Core::failure(scene.error());
        const Render::RenderOffscreenPassView pass{.stablePassKey = 1, .colorTargetBindingKey = targetKeys_[0],
            .scene = *scene, .ui = sprite_ ? Render::UIDisplayListView{} : ui_[0]->publishedView(),
            .clearA = 1, .clearDepth = false};
        const Render::RenderPostProcessStep copy{.sourceBindingKey = targetKeys_[0],
                                                 .destinationBindingKey = targetKeys_[1]};
        auto frame = original;
        frame.resources = packet_.resourceTableView();
        frame.postProcess = {.sceneColorTargetBindingKey = targetKeys_[1], .offscreenPasses = {&pass, 1},
            .toneMapping = {.operation = Render::ToneMappingOperator::None}, .customSteps = {&copy, 1}};
        frame.primaryWindowUIDisplayList = ui_[2]->publishedView();
        // Both attempts share the exact Tina frame, resource generation and
        // surface revision. Rejection must not submit, present or release pins.
        for (u32 attempt = 0; attempt < 2; ++attempt)
        {
            const auto before = device_->statistics();
            const auto released = evidence_.releasedPins;
            const auto rejected = device_->submitFrame(frame);
            if (rejected)
                return Core::failure(Core::CoreErrorCode::Internal, "oversized frame was accepted");
            if (rejected.error().code != Render::RenderErrorCode::TransientBufferCapacityExceeded)
                return Core::failure(rejected.error());
            const auto after = device_->statistics();
            const u64 rejectedBefore = before.geometryBudget ? before.geometryBudget->rejectedByLimit : 0;
            if (!after.geometryBudget || after.submitted != before.submitted || after.presented != before.presented ||
                after.liveResources != before.liveResources || after.liveRenderTextures != before.liveRenderTextures ||
                after.postProcessChainsExecuted != before.postProcessChainsExecuted ||
                after.postProcessPassesPlanned != before.postProcessPassesPlanned ||
                after.sprite2DDrawsSubmitted != before.sprite2DDrawsSubmitted || evidence_.releasedPins != released ||
                after.geometryBudget->lastCheckedFrameIndex != frame.frameIndex ||
                after.geometryBudget->requestedVertexBytes != 624 || after.geometryBudget->requestedIndexBytes != 72 ||
                after.geometryBudget->rejectedByLimit != rejectedBefore + 1 ||
                after.geometryBudget->rejectedByBackend != 0)
                return Core::failure(Core::CoreErrorCode::Internal, "rejected frame changed committed state or lost demand");
            ++evidence_.rejected;
        }
        frame.primaryWindowUIDisplayList = ui_[1]->publishedView();
        if (evidence_.accepted + 1 == Frames)
            if (auto status = device_->requestPrimaryFrameCaptureOnNextPresent(); !status)
                return Core::failure(status.error());
        auto accepted = device_->submitFrame(frame);
        if (!accepted) return Core::failure(accepted.error());
        const auto stats = device_->statistics();
        if (!accepted->requiresPresent() || !stats.geometryBudget || stats.presented != evidence_.accepted ||
            stats.geometryBudget->lastCheckedFrameIndex != frame.frameIndex ||
            stats.geometryBudget->requestedVertexBytes != 416 || stats.geometryBudget->requestedIndexBytes != 48 ||
            stats.submitted != evidence_.accepted + 1)
            return Core::failure(Core::CoreErrorCode::Internal, "same-frame retry did not accept the reduced request");
        ++evidence_.accepted;
        return accepted;
    }

    Core::Status present() override
    {
        if (auto status = device_->present(); !status) return status;
        if (evidence_.pins - evidence_.releasedPins != (sprite_ ? 1U : 0U))
            return invalid("frame pin was released before packet completion");
        if (auto status = packet_.complete(); !status) return status;
        if (evidence_.accepted == Frames)
        {
            auto capture = device_->collectPrimaryFrameCapture();
            if (!capture) return Core::failure(capture.error());
            if (capture->width != extent_.width || capture->height != extent_.height)
                return invalid("capture does not match framebuffer extent");
            evidence_.capture = std::move(*capture);
        }
        const auto stats = device_->statistics();
        if (stats.presented != evidence_.accepted || evidence_.pins != evidence_.releasedPins)
            return invalid("presentation or packet completion did not finish exactly once");
        return Core::success();
    }
    Render::RenderStatistics statistics() const noexcept override { return device_->statistics(); }
    void setVsyncEnabled(bool enabled) noexcept override { device_->setVsyncEnabled(enabled); }
    bool vsyncEnabled() const noexcept override { return device_->vsyncEnabled(); }
    Core::Status drainGpuRetirements() noexcept override { return device_->drainGpuRetirements(); }

    void shutdown() noexcept override
    {
        if (closed_) return;
        closed_ = true;
        if (!packet_.abandon()) evidence_.cleanupOk = false;
        evidence_.beforeShutdown = device_->statistics();
        for (usize i = 0; i < targets_.size(); ++i)
        {
            if (targetKeys_[i] && !device_->clearRenderTextureBinding(targetKeys_[i])) evidence_.cleanupOk = false;
            if (targets_[i])
            {
                if (device_->destroyRenderTexture(targets_[i])) ++evidence_.destroyedTargets;
                else evidence_.cleanupOk = false;
            }
        }
        if (textureKey_ && !device_->setTexture2DBinding(textureKey_, {})) evidence_.cleanupOk = false;
        if (texture_)
        {
            Render::FramePin completion{Render::FramePinKind::Custom, textureKey_, &evidence_, [](void* owner) noexcept {
                ++static_cast<Evidence*>(owner)->completedTextures;
            }};
            if (!device_->retireTexture2D(texture_, completion)) evidence_.cleanupOk = false;
        }
        if (!device_->drainGpuRetirements()) evidence_.cleanupOk = false;
        device_->shutdown();
        evidence_.afterShutdown = device_->statistics();
    }

private:
    Core::Status initialize(const Render::RenderFrame& frame)
    {
        if (!frame.primaryWindowSurface) return invalid("missing primary surface");
        extent_ = frame.primaryWindowSurface->framebufferExtent;
        if (extent_.width < 112 || extent_.height < 64 || extent_.width > 4096 || extent_.height > 4096)
            return invalid("unsupported probe framebuffer extent");
        auto scene = Render::RenderSceneBuilder::Create();
        if (!scene) return Core::failure(scene.error());
        scene_.emplace(std::move(*scene));
        for (usize i = 0; i < ui_.size(); ++i)
        {
            auto list = Render::UIDisplayListBuilder::Create({.commandCount = 2, .clipCount = 1, .batchCount = 2});
            if (!list) return Core::failure(list.error());
            ui_[i].emplace(std::move(*list));
            if (auto status = ui_[i]->beginFrame(); !status) return status;
            if (auto status = ui_[i]->addSolidQuad({.paintOrdinal = 0,
                    .bounds = {i == 0 ? 8 : 80, 8, 24, 24},
                    .color = i == 0 ? Render::UIPremultipliedRgba8{0, 255, 0, 255}
                                    : Render::UIPremultipliedRgba8{0, 0, 255, 255}}); !status) return status;
            if (i == 2)
                if (auto status = ui_[i]->addSolidQuad({.paintOrdinal = 1, .bounds = {40, 40, 16, 16},
                        .color = {255, 0, 255, 255}}); !status) return status;
            auto published = ui_[i]->commit();
            if (!published) return Core::failure(published.error());
        }
        const Render::RenderTextureDesc targetDesc{.width = static_cast<u16>(extent_.width),
            .height = static_cast<u16>(extent_.height), .format = Render::RenderTextureFormat::Rgba16Float,
            .usage = Render::RenderTextureUsage::ColorAttachment | Render::RenderTextureUsage::Sampled};
        for (usize i = 0; i < targets_.size(); ++i)
        {
            auto target = device_->createRenderTexture(targetDesc);
            if (!target) return Core::failure(target.error());
            targets_[i] = *target;
            auto key = device_->createRenderTextureBinding(*target);
            if (!key) return Core::failure(key.error());
            targetKeys_[i] = *key;
        }
        if (sprite_)
        {
            constexpr std::array<u8, 4> green{0, 255, 0, 255};
            const Render::Texture2DUploadLevel level{1, 1, std::as_bytes(std::span{green})};
            auto texture = device_->createTexture2D({.format = Render::GpuTextureFormat::Rgba8Unorm,
                .sampler = {.wrapU = Render::GpuTextureWrapMode::Clamp, .wrapV = Render::GpuTextureWrapMode::Clamp,
                    .minFilter = Render::GpuTextureFilterMode::Point, .magFilter = Render::GpuTextureFilterMode::Point,
                    .mipFilter = Render::GpuTextureMipFilterMode::None}, .levels = {&level, 1}});
            if (!texture) return Core::failure(texture.error());
            texture_ = *texture;
            auto key = device_->createTexture2DBinding(*texture);
            if (!key) return Core::failure(key.error());
            textureKey_ = *key;
        }
        return Core::success();
    }
    std::unique_ptr<IRenderDevice> device_;
    Evidence& evidence_;
    bool sprite_, ready_ = false, closed_ = false;
    Render::RenderSurfaceExtent extent_{};
    Render::RenderFramePacket packet_;
    std::optional<Render::RenderSceneBuilder> scene_;
    std::array<std::optional<Render::UIDisplayListBuilder>, 3> ui_;
    std::array<Render::GpuRenderTextureId, 2> targets_{};
    std::array<u32, 2> targetKeys_{};
    Render::GpuTextureId texture_{};
    u32 textureKey_ = 0;
};

class State final : public IGameState {
public:
    explicit State(Evidence& evidence) : evidence_(evidence) {}
    Core::Status updateFrame(FrameUpdateContext& context) override
    {
        if (++evidence_.frames == Frames) context.requestExitAfterFrame();
        return Core::success();
    }
private:
    Evidence& evidence_;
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
    if (argc != 4) return fail("arguments", "expected <d3d11|d3d12> <ui-vertex|ui-index|sprite-vertex|sprite-index> capture.ppm");
    const std::string_view api(argv[1]), fixture(argv[2]);
    const bool sprite = fixture == "sprite-vertex" || fixture == "sprite-index";
    const bool vertex = fixture == "ui-vertex" || fixture == "sprite-vertex";
    if ((!sprite && fixture != "ui-vertex" && fixture != "ui-index") || (api != "d3d11" && api != "d3d12"))
        return fail("arguments", "unknown API or fixture");
    const auto& build = Core::buildInfo();
    if (build.version != TINA_EXPECTED_SDK_VERSION || build.buildId != TINA_EXPECTED_SDK_BUILD_ID)
        return fail("identity", "linked SDK differs from configured installed package");
    Evidence evidence;
    Application application(evidence);
    auto config = EngineConfig::Defaults();
    config.applicationName = "Tina installed transient budget probe";
    config.primaryWindow.title = config.applicationName;
    config.primaryWindow.initialLogicalExtent = {160, 100};
    config.primaryWindow.resizable = false;
    config.primaryWindow.initiallyVisible = false;
    config.renderVsync = false;
    config.rendererApi = api == "d3d11" ? Render::RendererApi::Direct3D11 : Render::RendererApi::Direct3D12;
    config.renderTransientVertexBufferBytes = vertex ? 416 : 1024;
    config.renderTransientIndexBufferBytes = vertex ? 128 : 48;
    Desktop::CreateEngineOptions options;
    options.wrapWindowSurfaceRenderDevice = [&](std::unique_ptr<Render::IRenderDevice> device)
        -> Core::Result<std::unique_ptr<Render::IRenderDevice>> {
        return std::unique_ptr<Render::IRenderDevice>{std::make_unique<Device>(std::move(device), evidence, sprite)};
    };
    auto host = Desktop::CreateEngine(config, std::move(options));
    if (!host) return fail("create", host.error().message);
    auto result = (*host)->run(application);
    host->reset();
    if (!result) return fail("run", result.error().message);
    if (*result != RunExitReason::GameRequestedExitAfterCurrentFrame || evidence.frames != Frames ||
        evidence.accepted != Frames || evidence.rejected != Frames * 2 || !evidence.cleanupOk ||
        evidence.destroyedTargets != 2 || evidence.pins != evidence.releasedPins ||
        evidence.completedTextures != (sprite ? 1 : 0) || evidence.capture.empty())
        return fail("lifecycle", "incomplete retry, capture or resource release evidence");
    const auto& capture = evidence.capture;
    if (capture.rgba8Pixels.size() != static_cast<usize>(capture.width) * capture.height * 4)
        return fail("capture", "invalid RGBA8 storage");
    std::ofstream ppm(argv[3], std::ios::binary);
    ppm << "P6\n" << capture.width << ' ' << capture.height << "\n255\n";
    for (usize offset = 0; offset < capture.rgba8Pixels.size(); offset += 4)
        ppm.write(reinterpret_cast<const char*>(capture.rgba8Pixels.data() + offset), 3);
    ppm.close();
    if (!ppm) return fail("capture", "failed to write PPM");
    const auto& stats = evidence.beforeShutdown;
    if (!stats.geometryBudget) return fail("statistics", "missing geometry budget");
    const auto& budget = *stats.geometryBudget;
    Core::JsonWriter json(std::cout);
    json.beginObject();
    json.member("status", "ok"); json.member("api", api); json.member("fixture", fixture);
    json.member("sdkVersion", build.version); json.member("sdkBuildId", build.buildId);
    json.member("sdkConfiguration", build.configuration);
    json.member("frames", evidence.frames); json.member("rejected", evidence.rejected);
    json.member("submitted", stats.submitted); json.member("presented", stats.presented);
    json.member("skipped", stats.skippedSuspendedSurfaceFrames);
    json.member("width", capture.width); json.member("height", capture.height);
    json.member("lastCheckedFrameIndex", budget.lastCheckedFrameIndex);
    json.member("requestedVertexBytes", budget.requestedVertexBytes); json.member("requestedIndexBytes", budget.requestedIndexBytes);
    json.member("peakRequestedVertexBytes", budget.peakRequestedVertexBytes); json.member("peakRequestedIndexBytes", budget.peakRequestedIndexBytes);
    json.member("vertexLimitBytes", budget.vertexLimitBytes); json.member("indexLimitBytes", budget.indexLimitBytes);
    json.member("vertexReservationBytes", budget.vertexReservationBytes); json.member("indexReservationBytes", budget.indexReservationBytes);
    json.member("rejectedByLimit", budget.rejectedByLimit); json.member("rejectedByBackend", budget.rejectedByBackend);
    json.member("postProcessChains", stats.postProcessChainsExecuted); json.member("postProcessPasses", stats.postProcessPassesPlanned);
    json.member("spriteDraws", stats.sprite2DDrawsSubmitted); json.member("pins", evidence.pins);
    json.member("releasedPins", evidence.releasedPins); json.member("completedTextures", evidence.completedTextures);
    json.member("destroyedTargets", evidence.destroyedTargets); json.member("cleanupOk", evidence.cleanupOk);
    json.member("liveResourcesAfterShutdown", evidence.afterShutdown.liveResources);
    json.member("liveRenderTexturesAfterShutdown", evidence.afterShutdown.liveRenderTextures);
    json.member("pendingRetirementsAfterShutdown", evidence.afterShutdown.pendingGpuRetirements);
    json.member("shutdownResourceImbalances", evidence.afterShutdown.shutdownResourceImbalances);
    json.endObject(); std::cout << std::endl;
    return json.failed() || !std::cout.good() ? 1 : 0;
}
} // namespace

int main(int argc, char** argv)
{
    try { return run(argc, argv); }
    catch (const std::exception& error) { return fail("exception", error.what()); }
}
