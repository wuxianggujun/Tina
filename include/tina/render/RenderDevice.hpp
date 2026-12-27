#pragma once

#include <tina/core/base/MoveOnlyFunction.hpp>
#include <tina/core/error/Result.hpp>
#include <tina/render/FramePin.hpp>
#include <tina/render/RenderErrors.hpp>
#include <tina/render/RenderFrame.hpp>
#include <tina/render/RenderFrameCapture.hpp>
#include <tina/render/RenderPostProcess.hpp>
#include <tina/render/ShadowMapExtentConfig.hpp>

#include <array>
#include <atomic>
#include <cstddef>
#include <exception>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <utility>

namespace Tina::Render {

// Which graphics API a device should use. Backend-neutral by name so the public
// surface stays free of bgfx tokens; a backend that cannot honour the request fails
// device creation rather than silently substituting another API, because a game that
// asked for Vulkan and got GL would be told nothing.
//
// `Automatic` defers to the backend's own preference. It is not "no opinion": Tina
// applies its own platform preference first (see preferredRendererApi), because bgfx's
// auto-pick scores OpenGLES highest on Android and never scores Vulkan there at all,
// even though Vulkan has shipped since Android 7.0 and is compiled in
// (bgfx/src/config.h enables BGFX_CONFIG_RENDERER_VULKAN for BX_PLATFORM_ANDROID).
enum class RendererApi : u8 {
    Automatic = 0,
    Vulkan = 1,
    Direct3D11 = 2,
    Direct3D12 = 3,
    Metal = 4,
    OpenGL = 5,
    OpenGLES = 6,
};

[[nodiscard]] constexpr bool isSupportedRendererApi(RendererApi api) noexcept
{
    switch (api)
    {
    case RendererApi::Automatic:
    case RendererApi::Vulkan:
    case RendererApi::Direct3D11:
    case RendererApi::Direct3D12:
    case RendererApi::Metal:
    case RendererApi::OpenGL:
    case RendererApi::OpenGLES:
        return true;
    }
    return false;
}

// Tina's platform preference, applied when a caller leaves the choice Automatic.
//
// Mobile prefers Vulkan: it is the current API on Android and the one with a real
// driver investment behind it, while bgfx's own scoring would pick OpenGLES. The ESSL
// shader variants stay as the fallback for devices whose Vulkan driver is unusable.
//
// Desktop leaves the choice to the available backends. A visual baseline that
// depends on a particular API should select it explicitly.
[[nodiscard]] constexpr RendererApi preferredRendererApi() noexcept
{
#if defined(__ANDROID__)
    return RendererApi::Vulkan;
#else
    return RendererApi::Automatic;
#endif
}

struct RenderDeviceCreateParams final {
    static constexpr u32 MinimumDrawCallCapacity = 1024;
    static constexpr u32 MaximumDrawCallCapacity = 65'535;
    static constexpr u32 DefaultDrawCallCapacity = MaximumDrawCallCapacity;
    static constexpr u32 TransientBufferAlignment = 16;
    static constexpr u32 DefaultTransientVertexBufferBytes = 6U * 1024U * 1024U;
    static constexpr u32 DefaultTransientIndexBufferBytes = 2U * 1024U * 1024U;

    [[nodiscard]] static constexpr bool isSupportedAndroidVulkanFrameLatency(u8 frames) noexcept
    {
        return frames == 1U || frames == 2U;
    }

    [[nodiscard]] static constexpr bool isSupportedDrawCallCapacity(
        u32 capacity) noexcept
    {
        return capacity >= MinimumDrawCallCapacity && capacity <= MaximumDrawCallCapacity &&
               (capacity == MaximumDrawCallCapacity ||
                capacity % MinimumDrawCallCapacity == 0U);
    }

    [[nodiscard]] static constexpr bool isSupportedTransientBufferSize(u32 bytes) noexcept
    {
        return bytes != 0U && bytes % TransientBufferAlignment == 0U;
    }

    std::optional<RenderSurfaceState> initialPrimaryWindowSurface;
    ShadowMapExtentConfig shadowMapExtents{};
    // Requested graphics API. Automatic resolves through preferredRendererApi(); an
    // explicit value the backend cannot create fails device creation.
    RendererApi rendererApi = RendererApi::Automatic;
    // Initial per-frame draw/compute storage reservation. A backend with
    // dynamic storage can grow to its own hard limit. Valid reservations use
    // 1024-entry blocks, except for the exact native maximum of 65535.
    u32 drawCallCapacity = DefaultDrawCallCapacity;
    // Device-lifetime per-frame byte limits shared across primary/offscreen
    // instances, sprites, particles and UI. Backend allocations can differ.
    u32 transientVertexBufferBytes = DefaultTransientVertexBufferBytes;
    u32 transientIndexBufferBytes = DefaultTransientIndexBufferBytes;
    // Backbuffer multisampling: 0 disables MSAA; 2/4/8/16 request that sample
    // count. Anything else fails device creation. Pixel-evidence gates keep 0.
    u8 msaaSamples = 0;
    // Initial vertical-sync state. Unlike the capacity and MSAA knobs above,
    // this one is not device-lifetime: see IRenderDevice::setVsyncEnabled.
    bool vsync = true;
    // Android Vulkan submissions in flight. One is the conservative high-refresh
    // default. Two allows more overlap on devices verified by the application.
    u8 androidVulkanFrameLatency = 1;
};

// Most recent backend sample. GPU timings can lag CPU submission. An absent
// reading means unavailable, including on a device without hardware counters.
struct RenderBackendSample final {
    std::optional<double> cpuSubmitMilliseconds{};
    // Backend frame interval and synchronization, measured on the CPU clock.
    std::optional<double> cpuFrameMilliseconds{};
    std::optional<double> waitForRenderMilliseconds{};
    std::optional<double> waitForSubmitMilliseconds{};
    std::optional<double> gpuMilliseconds{};
    std::optional<u32> gpuFrame{};
    // Backend reporting scope varies by graphics API. Texture and target
    // categories can be estimates and must not be added to the total.
    std::optional<u64> gpuBytes{};
    std::optional<u64> gpuBudgetBytes{};
    std::optional<u64> textureBytes{};
    std::optional<u64> renderTargetBytes{};
    std::optional<u64> bufferBytes{};
    std::optional<u64> reusableBytes{};
    // Allocated transient payload bytes in the sampled backend frame. The
    // backend sample can lag presentation and excludes buffer slack.
    std::optional<u64> transientVertexUsedBytes{};
    std::optional<u64> transientIndexUsedBytes{};
    // Draws reported by the sampled backend frame. Excludes compute dispatches.
    u32 drawCalls = 0;
    u32 computeCalls = 0;
    // Largest single-frame draw/compute request count observed since device
    // creation, including requests the backend did not retain.
    std::optional<u32> peakRequestedDrawComputeCalls{};
    // Maximum draw/compute submissions the backend can retain in one frame.
    std::optional<u32> drawComputeCallLimit{};
};

struct RenderGeometryBudget final {
    u64 lastCheckedFrameIndex = 0;
    u64 requestedVertexBytes = 0;
    u64 requestedIndexBytes = 0;
    u64 peakRequestedVertexBytes = 0;
    u64 peakRequestedIndexBytes = 0;
    u64 vertexLimitBytes = 0;
    u64 indexLimitBytes = 0;
    u64 rejectedByLimit = 0;
    u64 rejectedByBackend = 0;
    // Initial allocation floors. The backend can grow and later shrink storage.
    u32 vertexReservationBytes = 0;
    u32 indexReservationBytes = 0;
};

// Latest successful presentation. Host intervals are separate from the
// asynchronous backend sample and can overlap, especially glyph uploads.
struct RenderFrameTiming final {
    u64 frameIndex = 0;
    double submitMilliseconds = 0.0;
    double presentMilliseconds = 0.0;
    double uploadMilliseconds = 0.0;
    u64 uploadCalls = 0;
};

struct RenderStatistics final {
    u64 submitted = 0;
    u64 presented = 0;
    u64 skippedSuspendedSurfaceFrames = 0;
    // Times the backbuffer was rebuilt because the surface's native window was
    // replaced (ADR 0034). Zero on desktop, where the native window is stable for the
    // device lifetime; a gate can assert that.
    u64 nativeSurfaceRebinds = 0;
    u64 liveResources = 0;
    // Number of resource-accounting underflows or non-zero residuals observed
    // while shutting down. The backend still completes shutdown so pins and
    // native resources are released; this counter keeps the invariant failure
    // visible to diagnostics and headless callers.
    u64 shutdownResourceImbalances = 0;
    // Mip levels accepted across every Texture2D upload. Summed rather than counted
    // per texture so that a cooked mip chain silently collapsing to its base level
    // shows up in a headless assertion; the pixel difference it causes is only
    // visible under minification, which no unit test observes.
    u64 uploadedTextureLevels = 0;
    // Resources that are logically stale but whose native handles are still
    // waiting for backend-proven GPU completion.
    u64 pendingGpuRetirements = 0;
    u64 completedGpuRetirements = 0;
    // Offscreen render targets currently live on this device.
    u64 liveRenderTextures = 0;
    // Frames whose non-empty post-process chain was accepted and scheduled. A
    // caller can assert this advances, which is how "my chain silently did
    // nothing" becomes observable rather than invisible.
    u64 postProcessChainsExecuted = 0;
    // Extension passes the accepted chains planned, summed across frames.
    u64 postProcessPassesPlanned = 0;
    // Sprite2D batches handed to the backend's draw call, summed across frames. A
    // scene can carry a camera and sprites, schedule its pass, and still reach the
    // GPU with nothing drawn; this separates that from "the pixels were drawn but
    // the frame that was read back is not the frame they were drawn into".
    u64 sprite2DDrawsSubmitted = 0;
    // Particle3D batches handed to the backend's draw call, summed across frames.
    // Lower than the particle count whenever adjacent particles shared a texture and
    // blend mode, so a caller can tell "nothing drew" from "everything merged".
    u64 particle3DDrawsSubmitted = 0;
    RenderSceneStatistics lastPrimaryScene{};
    // All scene passes of the latest accepted frame. A switch changes the
    // actual base texture between consecutive batches in the same pass.
    u64 lastSpriteBatches = 0;
    u64 lastSpriteTextureSwitches = 0;
    u64 lastUIBatches = 0;
    u64 lastCulledUIBatches = 0;
    u64 lastUIImageResolutions = 0;
    // Device-lifetime number of shadow resource groups retired after inactivity.
    u64 idleShadowReleases = 0;
    std::optional<RenderFrameTiming> frameTiming{};
    // Cumulative upload traffic. liveTextureBytes includes all accepted mips
    // of uploaded textures. Decode targets and internal attachments are excluded.
    u64 uploadedTextureBytes = 0;
    u64 liveTextureBytes = 0;
    // Packed vertex, skin and index bytes on live GPU meshes. Excludes retired
    // handles, driver overhead and transient geometry.
    u64 liveMeshBytes = 0;
    // Logically invalidated payloads still waiting for GPU completion.
    u64 retiringTextureBytes = 0;
    u64 retiringMeshBytes = 0;
    u64 peakTrackedPayloadBytes = 0;
    // The device-lifetime high water mark of available GPU usage samples.
    std::optional<u64> peakGpuBytes{};
    std::optional<RenderBackendSample> backend{};
    // Present after the first complete geometry preflight on a supporting device.
    // Includes rejected requests. Peaks and rejection counts are device-lifetime.
    // Vertex requests include the padding required in allocation order. These
    // values do not measure GPU memory.
    std::optional<RenderGeometryBudget> geometryBudget{};

    [[nodiscard]] constexpr u64 trackedPayloadBytes() const noexcept
    {
        return liveTextureBytes + liveMeshBytes + retiringTextureBytes + retiringMeshBytes;
    }
};

// Backend-owned GPU texture handle. Owner rejects cross-device use, generation
// rejects stale slot reuse. Not a weak AssetHandle.
struct GpuTextureId final {
    inline static constexpr u32 InvalidIndex = (std::numeric_limits<u32>::max)();
    inline static constexpr u32 UnscopedOwner = (std::numeric_limits<u32>::max)();

    u32 owner = 0;
    u32 index = InvalidIndex;
    u32 generation = 0;

    constexpr GpuTextureId() noexcept = default;
    // Reserved unscoped namespace for deterministic backend test doubles. Real
    // devices issue the three-part owner/index/generation form and reject this owner.
    constexpr GpuTextureId(u32 indexValue, u32 generationValue) noexcept
        : owner(UnscopedOwner), index(indexValue), generation(generationValue)
    {
    }
    constexpr GpuTextureId(u32 ownerValue, u32 indexValue, u32 generationValue) noexcept
        : owner(ownerValue), index(indexValue), generation(generationValue)
    {
    }

    [[nodiscard]] constexpr bool hasValue() const noexcept
    {
        return owner != 0 && index != InvalidIndex && generation != 0;
    }
    [[nodiscard]] constexpr explicit operator bool() const noexcept
    {
        return hasValue();
    }
    [[nodiscard]] friend constexpr bool operator==(const GpuTextureId&, const GpuTextureId&) = default;
};

// Backend-owned offscreen render target. Deliberately a distinct type from
// GpuTextureId: a render target is attachable and its lifetime belongs to the
// post-process graph, not to an AssetLease. One type for both would let a sampled
// asset texture be bound as a color attachment, which no backend can honour.
struct GpuRenderTextureId final {
    inline static constexpr u32 InvalidIndex = (std::numeric_limits<u32>::max)();
    inline static constexpr u32 UnscopedOwner = (std::numeric_limits<u32>::max)();

    u32 owner = 0;
    u32 index = InvalidIndex;
    u32 generation = 0;

    constexpr GpuRenderTextureId() noexcept = default;
    // Reserved unscoped namespace for deterministic backend test doubles, matching
    // GpuTextureId. Real devices issue the three-part owner/index/generation form.
    constexpr GpuRenderTextureId(u32 indexValue, u32 generationValue) noexcept
        : owner(UnscopedOwner), index(indexValue), generation(generationValue)
    {
    }
    constexpr GpuRenderTextureId(u32 ownerValue, u32 indexValue, u32 generationValue) noexcept
        : owner(ownerValue), index(indexValue), generation(generationValue)
    {
    }

    [[nodiscard]] constexpr bool hasValue() const noexcept
    {
        return owner != 0 && index != InvalidIndex && generation != 0;
    }
    [[nodiscard]] constexpr explicit operator bool() const noexcept
    {
        return hasValue();
    }
    [[nodiscard]] friend constexpr bool operator==(const GpuRenderTextureId&,
                                                   const GpuRenderTextureId&) = default;
};

// One backend-owned IBL resource: diffuse irradiance cubemap, prefiltered
// specular cubemap, and BRDF integration LUT. The three native textures share
// one generation identity and retire atomically.
struct GpuEnvironmentMapId final {
    inline static constexpr u32 InvalidIndex = (std::numeric_limits<u32>::max)();
    inline static constexpr u32 UnscopedOwner = (std::numeric_limits<u32>::max)();

    u32 owner = 0;
    u32 index = InvalidIndex;
    u32 generation = 0;

    constexpr GpuEnvironmentMapId() noexcept = default;
    constexpr GpuEnvironmentMapId(u32 indexValue, u32 generationValue) noexcept
        : owner(UnscopedOwner), index(indexValue), generation(generationValue)
    {
    }
    constexpr GpuEnvironmentMapId(u32 ownerValue, u32 indexValue, u32 generationValue) noexcept
        : owner(ownerValue), index(indexValue), generation(generationValue)
    {
    }

    [[nodiscard]] constexpr bool hasValue() const noexcept
    {
        return owner != 0 && index != InvalidIndex && generation != 0;
    }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return hasValue(); }
    [[nodiscard]] friend constexpr bool operator==(const GpuEnvironmentMapId&,
                                                   const GpuEnvironmentMapId&) = default;
};

// Backend-owned handle for a custom fragment shader linked against an engine-owned vertex stage.
// Owner rejects cross-device use, generation rejects stale slot reuse.
struct GpuShaderId final {
    inline static constexpr u32 InvalidIndex = (std::numeric_limits<u32>::max)();
    inline static constexpr u32 UnscopedOwner = (std::numeric_limits<u32>::max)();

    u32 owner = 0;
    u32 index = InvalidIndex;
    u32 generation = 0;

    constexpr GpuShaderId() noexcept = default;
    constexpr GpuShaderId(u32 indexValue, u32 generationValue) noexcept
        : owner(UnscopedOwner), index(indexValue), generation(generationValue)
    {
    }
    constexpr GpuShaderId(u32 ownerValue, u32 indexValue, u32 generationValue) noexcept
        : owner(ownerValue), index(indexValue), generation(generationValue)
    {
    }

    [[nodiscard]] constexpr bool hasValue() const noexcept
    {
        return owner != 0 && index != InvalidIndex && generation != 0;
    }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return hasValue(); }
    [[nodiscard]] friend constexpr bool operator==(const GpuShaderId&, const GpuShaderId&) = default;
};

// Backend-owned GPU mesh handle. Owner rejects cross-device use,
// generation rejects stale slot reuse. Product-3D path (M11-E2).
struct GpuMeshId final {
    inline static constexpr u32 InvalidIndex = (std::numeric_limits<u32>::max)();
    inline static constexpr u32 UnscopedOwner = (std::numeric_limits<u32>::max)();

    u32 owner = 0;
    u32 index = InvalidIndex;
    u32 generation = 0;

    constexpr GpuMeshId() noexcept = default;
    // Reserved unscoped namespace for deterministic backend test doubles. Real
    // devices issue the three-part owner/index/generation form and reject this owner.
    constexpr GpuMeshId(u32 indexValue, u32 generationValue) noexcept
        : owner(UnscopedOwner), index(indexValue), generation(generationValue)
    {
    }
    constexpr GpuMeshId(u32 ownerValue, u32 indexValue, u32 generationValue) noexcept
        : owner(ownerValue), index(indexValue), generation(generationValue)
    {
    }

    [[nodiscard]] constexpr bool hasValue() const noexcept
    {
        return owner != 0 && index != InvalidIndex && generation != 0;
    }
    [[nodiscard]] constexpr explicit operator bool() const noexcept
    {
        return hasValue();
    }
    [[nodiscard]] friend constexpr bool operator==(const GpuMeshId&, const GpuMeshId&) = default;
};

// Texture vocabulary is declared here rather than reused from AssetFormat because
// Render depends only on Core; a cooked-asset type in this header would invert the
// dependency. Asset owns the translation between the two.
enum class GpuTextureFormat : u8 {
    Invalid = 0,
    Rgba8Unorm = 1,
    Bc1Rgba = 2,
    Bc3Rgba = 3,
    Bc7Rgba = 4,
    Astc4x4Rgba = 5,
};

// Whether the stored bytes are gamma encoded. A backend must tell the sampler, or
// an sRGB texture read as linear double-applies gamma.
enum class GpuTextureColorSpace : u8 {
    Invalid = 0,
    Linear = 1,
    Srgb = 2,
};

enum class GpuTextureWrapMode : u8 {
    Invalid = 0,
    Repeat = 1,
    Mirror = 2,
    Clamp = 3,
    Border = 4,
};

enum class GpuTextureFilterMode : u8 {
    Invalid = 0,
    Point = 1,
    Linear = 2,
    Anisotropic = 3,
};

enum class GpuTextureMipFilterMode : u8 {
    None = 0,
    Point = 1,
    Linear = 2,
};

struct GpuTextureSamplerDesc final {
    GpuTextureWrapMode wrapU = GpuTextureWrapMode::Repeat;
    GpuTextureWrapMode wrapV = GpuTextureWrapMode::Repeat;
    GpuTextureFilterMode minFilter = GpuTextureFilterMode::Linear;
    GpuTextureFilterMode magFilter = GpuTextureFilterMode::Linear;
    GpuTextureMipFilterMode mipFilter = GpuTextureMipFilterMode::None;

    friend constexpr bool operator==(const GpuTextureSamplerDesc&,
                                     const GpuTextureSamplerDesc&) noexcept = default;
};

struct Texture2DUploadLevel final {
    u16 width = 0;
    u16 height = 0;
    std::span<const std::byte> bytes{};
};

struct Texture2DUploadDesc final {
    static constexpr u8 MaximumLevelCount = 15;
    static constexpr u16 MaximumDimension = 16384;

    GpuTextureFormat format = GpuTextureFormat::Rgba8Unorm;
    GpuTextureColorSpace colorSpace = GpuTextureColorSpace::Srgb;
    GpuTextureSamplerDesc sampler{};
    // Level 0 first. The backend uploads these as given and never generates mips:
    // generating them here would make one asset produce different pixels depending
    // on which backend loaded it.
    std::span<const Texture2DUploadLevel> levels{};

    [[nodiscard]] u16 baseWidth() const noexcept
    {
        return levels.empty() ? u16{0} : levels.front().width;
    }
    [[nodiscard]] u16 baseHeight() const noexcept
    {
        return levels.empty() ? u16{0} : levels.front().height;
    }
};

// Video vocabulary is declared here rather than reused from AssetFormat for the same
// reason the texture vocabulary is: a device must be describable without an asset
// pipeline. Cooked video payloads map onto these at the extraction boundary.
enum class VideoCodec : u8 {
    H264 = 0,
    H265,
    Av1,
};

enum class VideoChromaSubsampling : u8 {
    Yuv420 = 0,
    Yuv422,
    Yuv444,
};

// What this device can hardware decode. Every field is false/empty when the backend
// has no video decoder at all, which is the OpenGL and Null case.
struct VideoDecodeCapabilities final {
    static constexpr usize CodecCount = 3;

    struct CodecSupport final {
        bool bitDepth8 = false;
        bool bitDepth10 = false;
        bool bitDepth12 = false;
        bool yuv420 = false;
        bool yuv422 = false;
        bool yuv444 = false;

        [[nodiscard]] constexpr bool anySupport() const noexcept
        {
            return bitDepth8 || bitDepth10 || bitDepth12;
        }

        friend constexpr bool operator==(const CodecSupport&, const CodecSupport&) noexcept = default;
    };

    // False when the device cannot decode video regardless of codec. The per-codec
    // entries are only meaningful while this is true.
    bool supported = false;
    // A decoded picture lands in a sampleable colour texture, so the destination
    // format must itself be usable as a decode target. A device may advertise a
    // codec and still be unusable because of this.
    bool destinationFormatSupported = false;
    std::array<CodecSupport, CodecCount> codecs{};

    [[nodiscard]] constexpr const CodecSupport& codec(VideoCodec value) const noexcept
    {
        return codecs[static_cast<usize>(value)];
    }

    friend constexpr bool operator==(const VideoDecodeCapabilities&,
                                     const VideoDecodeCapabilities&) noexcept = default;
};

// A decode target is created once per clip and rewritten every frame, so it carries
// the whole-stream description: the codec parameter sets plus the picture-buffer
// shape the stream needs. Coded extents are the macroblock/CTU-aligned dimensions,
// which may exceed the displayed extent.
struct VideoDecodeTextureDesc final {
    static constexpr u16 MaximumDimension = 8192;

    VideoCodec codec = VideoCodec::H264;
    VideoChromaSubsampling chroma = VideoChromaSubsampling::Yuv420;
    u8 bitDepth = 8;
    u16 codedWidth = 0;
    u16 codedHeight = 0;
    // Decoded-picture-buffer shape. A stream needing more slots than the device
    // allows fails at creation rather than corrupting reference handling later.
    u8 maxDpbSlots = 0;
    u8 maxActiveReferences = 0;
    // Annex B for H.264/H.265, OBUs for AV1. The backend parses chroma format, bit
    // depth, profile and level out of these, so they must describe the same stream
    // the fields above do.
    std::span<const std::byte> parameterSets{};
};

// One access unit inside a submission batch. `byteSize` slices the submission's
// bitstream span; entries are stored back to back in decode order.
struct VideoDecodeAccessUnit final {
    u32 byteSize = 0;
    i64 presentationTimeUs = 0;
};

// Per-frame decode work. A submission either advances the presentation clock,
// enqueues access units, or both: an empty `accessUnits` with a valid
// `presentationTimeUs` is a clock-only tick, which is how a paused-but-live
// decoder keeps presenting the same picture.
struct VideoDecodeSubmission final {
    // Concatenation of every entry in `accessUnits`, in decode order.
    std::span<const std::byte> bitstream{};
    std::span<const VideoDecodeAccessUnit> accessUnits{};
    // Playback clock. The device presents whichever decoded picture best matches.
    // Must not move backwards between submissions unless `isSeekDiscontinuity`.
    i64 presentationTimeUs = 0;
    // First submission after a seek. The first access unit must be a clean IDR:
    // the device flushes its picture buffer and reorder pool before decoding, which
    // is what makes a backwards jump in `presentationTimeUs` legal here.
    bool isSeekDiscontinuity = false;
    // Decode without presenting. Used while pre-rolling so the visible picture does
    // not churn through intermediate frames.
    bool suppressPresentation = false;
    // Last access unit of the clip. Lets the device finish without waiting for
    // lookahead that will never arrive.
    bool isFinalAccessUnit = false;
};

// Shared validation so Null and bgfx cannot drift on what they accept.
//
// The stream shape and the parameter sets are validated separately because
// isVideoDecodeSupported answers a question about the device, not about a
// particular stream's headers: requiring parameter sets there would force a caller
// asking "can this machine decode 1080p H.264 at all" to fabricate a header first.
[[nodiscard]] Core::Status validateVideoDecodeTextureDesc(const VideoDecodeTextureDesc& desc) noexcept;
[[nodiscard]] Core::Status validateVideoDecodeTextureCreation(const VideoDecodeTextureDesc& desc) noexcept;
[[nodiscard]] Core::Status validateVideoDecodeSubmission(const VideoDecodeSubmission& submission) noexcept;

// Bytes one level occupies, accounting for 4x4 block compression. Zero means the
// extent or format is invalid.
[[nodiscard]] u32 gpuTextureLevelByteSize(GpuTextureFormat format, u16 width, u16 height) noexcept;

// Shared upload validation so Null and bgfx cannot drift on what they accept. Checks
// format/colour space/sampler vocabulary, level count, the halving chain, and each
// level's byte count against its extent.
[[nodiscard]] Core::Status validateTexture2DUploadDesc(const Texture2DUploadDesc& desc) noexcept;

struct EnvironmentMapUploadDesc final {
    u16 diffuseFaceSize = 0;
    u16 specularFaceSize = 0;
    u16 specularMipCount = 0;
    u16 brdfWidth = 0;
    u16 brdfHeight = 0;
    // RGBA16F cube faces use +X, -X, +Y, -Y, +Z, -Z order. Diffuse has one
    // level. Specular is mip-major and must contain the complete chain to 1x1.
    std::span<const std::byte> diffuseRgba16FloatPixels{};
    std::span<const std::byte> specularRgba16FloatPixels{};
    // Row-major RG16F split-sum BRDF integration LUT.
    std::span<const std::byte> brdfRg16FloatPixels{};
};

[[nodiscard]] Core::Status
validateEnvironmentMapUploadDesc(const EnvironmentMapUploadDesc& desc) noexcept;

// Which engine program a custom shader plugs into. It selects the varying contract and the
// engine-owned vertex stage the fragment binary is linked against, so a Sprite2D binary bound to a
// Mesh3D draw fails closed instead of linking against varyings its source never declared.
//
// Declared here rather than reused from AssetFormat::ShaderKind for the reason the texture and video
// vocabularies are: a device must be describable without an asset pipeline. Cooked shader payloads
// map onto these at the upload boundary.
enum class GpuShaderKind : u8 {
    Invalid = 0,
    Sprite2D = 1,
    Mesh3D = 2,
    PostProcess = 3,
};

// Renderer binary flavour. A cooked shader carries one blob per flavour and the backend picks the
// one matching its live renderer type, because only the backend knows what that is.
enum class GpuShaderBinaryProfile : u8 {
    Invalid = 0,
    Glsl330 = 1,
    SpirV = 2,
    Dxbc50 = 3,
    Essl300 = 4,
    // Metal Shading Language. The cooked blob carries MSL *source*, not a compiled library: shaderc
    // routes GLSL through SPIR-V-Cross and the Metal runtime compiles it on the device, which is why
    // a Metal blob can be cooked on a non-Apple host.
    Metal = 5,
};

struct GpuShaderBinary final {
    GpuShaderBinaryProfile profile = GpuShaderBinaryProfile::Invalid;
    std::span<const std::byte> bytes{};
};

// One custom fragment shader, in every profile the cook produced. Every blob is handed to the
// device and the backend selects among them; a caller cannot pre-select, since the renderer type is
// only known once a device exists.
//
// Fragment is the only replaceable stage, so there is no stage field: the vertex stage produces the
// varying contract, the vertex layout, and the batching assumptions, and stays engine-owned.
struct GpuShaderUploadDesc final {
    static constexpr u8 MaximumBinaryCount = 8;

    GpuShaderKind shaderKind = GpuShaderKind::Invalid;
    // Strictly ascending by profile, which rules out duplicates and gives the backend a table it can
    // search without first sorting a caller-supplied order.
    std::span<const GpuShaderBinary> binaries{};
};

// Shared upload validation so Null and bgfx cannot drift on what they accept. Checks the kind and
// profile vocabulary, the binary count, strict profile ordering, and that no binary is empty.
[[nodiscard]] Core::Status validateShaderUploadDesc(const GpuShaderUploadDesc& desc) noexcept;

// One value for a uniform the author declared beyond the engine set. Names are carried rather than
// indices because the cooked binary's uniform order is a compiler detail: a shaderc upgrade can
// reorder it while the source is unchanged, and an index-keyed value would then land on the wrong
// uniform without any error.
//
// vec4 is the only shape: it is what a scalar, a colour and a pair all fit into, and it keeps the
// per-batch publish a fixed-size copy. Matrices and arrays are engine-owned and stay out.
struct GpuShaderUniformValue final {
    static constexpr u8 MaximumNameBytes = 63;

    // Not a std::string_view: values are stored in the device and re-published every batch, so the
    // name must outlive the caller's buffer.
    std::array<char, MaximumNameBytes + 1> name{};
    std::array<float, 4> value{};

    [[nodiscard]] friend constexpr bool operator==(const GpuShaderUniformValue&,
                                                   const GpuShaderUniformValue&) = default;
};

// Values published under a caller-chosen non-zero key, exactly like a texture or mesh binding. A
// draw names the key, not the values, so a value change is one setShaderUniformBinding call rather
// than a scene rebuild.
struct GpuShaderUniformBindingDesc final {
    static constexpr u8 MaximumValueCount = 16;

    std::span<const GpuShaderUniformValue> values{};
};

// Rejects an empty or unterminated name, a non-finite component, and a duplicate name. Duplicates
// are rejected rather than last-wins because two entries for one uniform means the caller believes
// something the device cannot honour.
[[nodiscard]] Core::Status
validateShaderUniformBindingDesc(const GpuShaderUniformBindingDesc& desc) noexcept;

// One texture for a sampler the author declared beyond the engine set. Kept separate from
// GpuShaderUniformValue rather than folded into it because the two differ in every respect that
// matters: a texture occupies a hardware stage that must be assigned once at upload, it names a
// resource with its own lifetime, and rebinding one must not force the caller to republish the whole
// vec4 table.
struct GpuShaderTextureValue final {
    // Same budget as a uniform name for the same reason: it is what a cooked sampler declaration can
    // be, and it keeps the device-side entry a fixed-size copy.
    static constexpr u8 MaximumNameBytes = GpuShaderUniformValue::MaximumNameBytes;

    std::array<char, MaximumNameBytes + 1> name{};
    GpuTextureId texture{};

    [[nodiscard]] friend constexpr bool operator==(const GpuShaderTextureValue&,
                                                   const GpuShaderTextureValue&) = default;
};

// Textures published under a caller-chosen non-zero key, in the same namespace as the value binding
// above so one shader's numbers and textures travel under one key.
//
// The maximum is what the more permissive of the two shader kinds can physically bind, not what both
// can: bgfx allows 16 texture stages per draw, of which the Sprite2D engine set occupies 2 and the
// Mesh3D set occupies 15. A single limit would either waste Sprite2D's headroom or promise Mesh3D
// something the hardware cannot do, so the per-kind ceiling is enforced at upload where the kind is
// known -- see GpuShaderTextureStages::maximumAuthorCount below.
struct GpuShaderTextureBindingDesc final {
    static constexpr u8 MaximumValueCount = 8;

    std::span<const GpuShaderTextureValue> values{};
};

// Rejects an empty or unterminated name, an invalid texture id, and a duplicate name, for the same
// reasons as the value binding above. Does not check that the texture id is *live*: that is device
// state, so it is the backend's own binding table that decides it.
[[nodiscard]] Core::Status
validateShaderTextureBindingDesc(const GpuShaderTextureBindingDesc& desc) noexcept;

// Which hardware texture stage an author's sampler occupies.
//
// This is not a convention the engine is free to choose: on D3D11 and Vulkan the stage index *is* the
// register the shader samples from, baked into the compiled binary by the sampler's declaration
// (`SAMPLER2D(name, N)` expands to `register(tN)`). The engine binds with setTexture(stage, ...) and
// the backend feeds that stage straight to PSSetShaderResources, so a stage that disagrees with the
// declared register samples a different slot -- silently, and with no error anywhere.
//
// OpenGL is the reason this has to be pinned rather than read back: its SAMPLER2D macro discards the
// register entirely and bgfx assigns units by stage instead, so a shader whose numbers are wrong
// draws correctly there and wrongly on D3D11. Cooked binaries cannot arbitrate either -- the GLSL
// backend writes regIndex 0 for every sampler, and SPIR-V writes a shifted binding.
//
// So the numbers below are the single source of truth, shared by the cooker (which rejects a source
// whose declarations disagree) and the backend (which assigns these stages at upload). They live in
// this public header rather than beside the backend because the cooker must agree with them without
// depending on a renderer.
namespace GpuShaderTextureStages {
// bgfx binds at most this many textures per draw (BGFX_CONFIG_MAX_TEXTURE_SAMPLERS).
inline constexpr u8 MaximumCount = 16;

// Stages the engine's own programs bind on each path, and therefore the first stage an author's
// sampler may occupy. Sprite2D binds s_tex and s_normalTex; Mesh3D binds base colour,
// metallic-roughness, normal, the CSM atlas, three IBL maps, the spot shadow map and six
// point-shadow faces, followed by emissive at stage 14.
//
// These are not derived from the setTexture call sites. A new engine sampler must be added here too,
// and getting it wrong is not a compile error: the author's texture would overwrite the engine's
// stage while the engine's sampler read the author's texture.
inline constexpr u8 Sprite2DEngineCount = 2;
inline constexpr u8 Mesh3DEngineCount = 15;
inline constexpr u8 PostProcessEngineCount = 2;

// The first stage available to an author, per kind. An author's Nth declared sampler must be
// declared with register N + firstAuthorStage(kind).
[[nodiscard]] constexpr u8 firstAuthorStage(GpuShaderKind kind) noexcept
{
    switch (kind)
    {
    case GpuShaderKind::Sprite2D: return Sprite2DEngineCount;
    case GpuShaderKind::Mesh3D: return Mesh3DEngineCount;
    case GpuShaderKind::PostProcess: return PostProcessEngineCount;
    case GpuShaderKind::Invalid: break;
    }
    return MaximumCount;
}

// What each kind can offer an author. Sprite2D is capped by the binding table rather than by the
// hardware: 14 stages are free but a desc carries 8, and advertising more than a caller can express
// would make the surplus unbindable.
[[nodiscard]] constexpr u8 maximumAuthorCount(GpuShaderKind kind) noexcept
{
    const u8 free = static_cast<u8>(MaximumCount - firstAuthorStage(kind));
    return free < GpuShaderTextureBindingDesc::MaximumValueCount
               ? free
               : GpuShaderTextureBindingDesc::MaximumValueCount;
}

static_assert(Sprite2DEngineCount < MaximumCount);
static_assert(Mesh3DEngineCount < MaximumCount);
static_assert(PostProcessEngineCount < MaximumCount);
static_assert(maximumAuthorCount(GpuShaderKind::Sprite2D) == 8);
static_assert(maximumAuthorCount(GpuShaderKind::Mesh3D) == 1);
static_assert(maximumAuthorCount(GpuShaderKind::PostProcess) == 8);
static_assert(maximumAuthorCount(GpuShaderKind::Invalid) == 0);

// The engine's own sampler names, in stage order: index i is the stage that name must be declared
// with. Carried here so the cooker can tell an engine sampler from an author's one without parsing
// the engine include, and so a source that redeclares an engine sampler at the wrong register is
// rejected instead of silently stealing the stage.
inline constexpr std::array<std::string_view, Sprite2DEngineCount> Sprite2DEngineNames{
    "s_tex", "s_normalTex"};
inline constexpr std::array<std::string_view, Mesh3DEngineCount> Mesh3DEngineNames{
    "s_texColor",        "s_texMR",           "s_texNormal",       "s_csmAtlas",
    "s_iblDiffuse",      "s_iblSpecular",     "s_iblBrdf",         "s_spotShadowMap",
    "s_pointShadowPosX", "s_pointShadowNegX", "s_pointShadowPosY", "s_pointShadowNegY",
    "s_pointShadowPosZ", "s_pointShadowNegZ", "s_texEmissive"};
inline constexpr std::array<std::string_view, PostProcessEngineCount> PostProcessEngineNames{
    "s_postSource", "s_postAuxiliary"};

[[nodiscard]] constexpr std::span<const std::string_view>
engineSamplerNames(GpuShaderKind kind) noexcept
{
    switch (kind)
    {
    case GpuShaderKind::Sprite2D: return Sprite2DEngineNames;
    case GpuShaderKind::Mesh3D: return Mesh3DEngineNames;
    case GpuShaderKind::PostProcess: return PostProcessEngineNames;
    case GpuShaderKind::Invalid: break;
    }
    return {};
}
} // namespace GpuShaderTextureStages

// One sampler declaration recovered from a shader's *source*, in declaration order.
//
// Source and not the cooked binary: bgfx::UniformInfo carries no register, the GLSL backend writes
// regIndex 0 for every sampler and the SPIR-V one writes a shifted binding, so the compiled artefact
// cannot say which register the author asked for. The source can.
struct GpuShaderSamplerDeclaration final {
    std::array<char, GpuShaderTextureValue::MaximumNameBytes + 1> name{};
    u8 stage = 0;
    // Whether the name appears anywhere in the source besides its own declaration.
    //
    // Load-bearing, not diagnostic: every shader compiler drops a sampler that is never sampled, and
    // the backend assigns stages by walking what reflection reports. A declared-but-unused sampler
    // therefore shifts every sampler after it down one stage, so the shader samples the wrong slot
    // while its declarations look perfectly consecutive.
    bool referenced = false;

    [[nodiscard]] friend constexpr bool operator==(const GpuShaderSamplerDeclaration&,
                                                  const GpuShaderSamplerDeclaration&) = default;
};

struct GpuShaderSamplerDeclarationTable final {
    static constexpr u8 MaximumCount = GpuShaderTextureStages::MaximumCount;

    std::array<GpuShaderSamplerDeclaration, MaximumCount> declarations{};
    u8 count = 0;
};

// Scans `SAMPLER*(name, register)` out of shader source, skipping line and block comments and any
// preprocessor line. Includes are *not* expanded: the engine set is known from
// GpuShaderTextureStages, so a source that only `#include`s the engine header yields an empty table
// and passes, while one that declares its own samplers has them all in its own text.
//
// A sampler whose register is not a decimal literal (a macro, say) fails rather than being skipped:
// an unreadable register is exactly the case where the engine cannot prove the stage agrees.
[[nodiscard]] Core::Result<GpuShaderSamplerDeclarationTable>
parseShaderSamplerDeclarations(std::string_view source) noexcept;

// Rejects a declaration table whose registers disagree with the stages the backend will assign: an
// engine sampler must sit at its own index, and the author's Nth sampler at
// firstAuthorStage(kind) + N. Failure messages name the register the source should have used,
// because the author's only other way to find it is to read the backend.
[[nodiscard]] Core::Status
validateAuthorSamplerRegisters(GpuShaderKind kind,
                               const GpuShaderSamplerDeclarationTable& declarations) noexcept;

// Interleaved P3_N3_T4_UV2 floats (12 per vertex) + U32 triangle indices.
// tangent.xyz is non-zero and tangent.w is exactly -1 or +1.
struct StaticMeshUploadDesc final {
    u32 vertexCount = 0;
    u32 indexCount = 0;
    std::span<const float> vertices{}; // size == vertexCount * 12
    std::span<const u32> indices{};    // size == indexCount, multiple of 3
};

// SkinnedMesh v1 GPU upload: the StaticMesh P3N3T4UV2 stream
// plus a parallel skin stream of four joint influences per vertex. Weights are
// the cooked fixed-point values and must sum to exactly 0xFFFF per vertex;
// joint indices must stay below jointCount (at most 256). Backends convert the
// skin stream to their native attribute formats during upload.
struct SkinnedMeshUploadDesc final {
    u32 vertexCount = 0;
    u32 indexCount = 0;
    u16 jointCount = 0;
    std::span<const float> vertices{};   // size == vertexCount * 12
    std::span<const u16> jointIndices{}; // size == vertexCount * 4, each < jointCount
    std::span<const u16> jointWeights{}; // size == vertexCount * 4, per-vertex sum == 0xFFFF
    std::span<const u32> indices{};      // size == indexCount, multiple of 3
};

struct Mesh3DMaterialBindingDesc final {
    GpuTextureId baseColorTexture{};
    GpuTextureId metallicRoughnessTexture{};
    GpuTextureId normalTexture{};
    GpuTextureId emissiveTexture{};
    float metallicFactor = 0.0F;
    float roughnessFactor = 1.0F;
    // Radiance the material emits on its own, added after direct and ambient lighting and
    // not scaled by either (ADR 0043). Zero leaves a material purely lit, which is why the
    // default changes nothing. Finite and non-negative, but deliberately unbounded above:
    // this is on the same scale as Mesh3DDirectionalLight::colorR, not a [0,1] BRDF
    // parameter like the two factors above. There is no tone mapping, so anything past 1
    // clamps to white at sRGB encode.
    float emissiveFactorR = 0.0F;
    float emissiveFactorG = 0.0F;
    float emissiveFactorB = 0.0F;
    Mesh3DAlphaMode alphaMode = Mesh3DAlphaMode::Opaque;
    // Mask uses texture alpha * per-instance baseColor alpha and discards below
    // this threshold in both colour and shadow passes. Finite, non-negative.
    float alphaCutoff = 0.5F;

    [[nodiscard]] friend constexpr bool operator==(const Mesh3DMaterialBindingDesc&,
                                                   const Mesh3DMaterialBindingDesc&) = default;
};

struct Mesh3DImageBasedLightingDesc final {
    GpuEnvironmentMapId environmentMap{};
    float intensity = 1.0F;
    float rotationRadians = 0.0F;

    [[nodiscard]] friend constexpr bool operator==(const Mesh3DImageBasedLightingDesc&,
                                                   const Mesh3DImageBasedLightingDesc&) = default;
};

enum class RenderFrameSubmissionKind : u8 {
    Submitted,
    SkippedSuspendedSurface,
};

struct RenderFrameSubmission final {
    RenderFrameSubmissionKind kind = RenderFrameSubmissionKind::SkippedSuspendedSurface;
    u64 submissionIndex = 0;

    [[nodiscard]] static constexpr RenderFrameSubmission Submitted(u64 index) noexcept
    {
        return RenderFrameSubmission{RenderFrameSubmissionKind::Submitted, index};
    }

    [[nodiscard]] static constexpr RenderFrameSubmission SkippedSuspendedSurface() noexcept
    {
        return RenderFrameSubmission{};
    }

    [[nodiscard]] constexpr bool requiresPresent() const noexcept
    {
        return kind == RenderFrameSubmissionKind::Submitted;
    }
};

class IRenderDevice {
  public:
    virtual ~IRenderDevice() = default;

    IRenderDevice(const IRenderDevice&) = delete;
    IRenderDevice& operator=(const IRenderDevice&) = delete;
    IRenderDevice(IRenderDevice&&) = delete;
    IRenderDevice& operator=(IRenderDevice&&) = delete;

    // Every borrowed view carried by frame is valid only for this call. The
    // implementation must synchronously consume it and retain no view, span,
    // or element pointer after returning.
    [[nodiscard]] virtual Core::Result<RenderFrameSubmission> submitFrame(const RenderFrame& frame) = 0;
    [[nodiscard]] virtual Core::Status present() = 0;
    [[nodiscard]] virtual RenderStatistics statistics() const noexcept = 0;
    virtual void shutdown() noexcept = 0;

    // Vertical sync is the one device setting that may change after creation,
    // because a player-facing display option must not require a restart. The
    // backend applies it no later than the next present(); it is not required to
    // take effect within the frame that requested it. Devices that cannot
    // present (null/headless) accept and record the request. Callers must not
    // assume the value survives a device recreate: it is re-seeded from
    // RenderDeviceCreateParams::vsync.
    virtual void setVsyncEnabled(bool enabled) noexcept
    {
        static_cast<void>(enabled);
    }
    [[nodiscard]] virtual bool vsyncEnabled() const noexcept
    {
        return true;
    }

    // Optional offscreen render-target path. Default implementations return
    // Unsupported, so a backend that cannot honour a post-process chain fails
    // closed instead of accepting the frame and rendering nothing.
    //
    // Binding key 0 is reserved for the primary window surface and is never
    // assignable, which is what lets RenderPostProcessChainView treat 0 as
    // "target the surface" without a separate flag.
    [[nodiscard]] virtual Core::Result<GpuRenderTextureId> createRenderTexture(
        const RenderTextureDesc& desc)
    {
        static_cast<void>(desc);
        return Core::failure(RenderErrorCode::RenderTextureUnsupported,
                             "This render device does not support offscreen render textures");
    }
    [[nodiscard]] virtual Core::Status destroyRenderTexture(GpuRenderTextureId target) noexcept
    {
        static_cast<void>(target);
        return Core::failure(RenderErrorCode::RenderTextureUnsupported,
                             "This render device does not support offscreen render textures");
    }
    // Publishes target under a caller-chosen non-zero key. The key is what a
    // RenderPostProcessChainView references, so binding must happen before the
    // frame that uses it.
    [[nodiscard]] virtual Core::Status setRenderTextureBinding(u32 deviceBindingKey,
                                                               GpuRenderTextureId target) noexcept
    {
        static_cast<void>(deviceBindingKey);
        static_cast<void>(target);
        return Core::failure(RenderErrorCode::RenderTextureUnsupported,
                             "This render device does not support render texture bindings");
    }
    [[nodiscard]] virtual Core::Status clearRenderTextureBinding(u32 deviceBindingKey) noexcept
    {
        static_cast<void>(deviceBindingKey);
        return Core::failure(RenderErrorCode::RenderTextureUnsupported,
                             "This render device does not support render texture bindings");
    }

    [[nodiscard]] Core::Result<u32> createRenderTextureBinding(GpuRenderTextureId target) noexcept
    {
        if (!target)
        {
            return Core::failure(RenderErrorCode::RenderTextureNotFound,
                                 "Render texture binding requires a live target");
        }
        u32 key = m_nextRenderTextureBindingKey;
        while (key != 0U && isRenderTextureBindingKeyInUse(key))
        {
            key = key == (std::numeric_limits<u32>::max)() ? 0U : key + 1U;
        }
        if (key == 0U)
        {
            return Core::failure(RenderErrorCode::RenderTextureBindingKeyExhausted,
                                 "Render texture binding keys are exhausted");
        }
        if (auto status = setRenderTextureBinding(key, target); !status)
        {
            return Core::failure(std::move(status.error()));
        }
        m_nextRenderTextureBindingKey = key == (std::numeric_limits<u32>::max)() ? 0U : key + 1U;
        return key;
    }

    [[nodiscard]] virtual bool isRenderTextureBindingKeyInUse(u32 key) const noexcept
    {
        static_cast<void>(key);
        return false;
    }

    // Optional GPU texture path (M10-A23). Default implementations return Unsupported.
    // Null records logical textures; bgfx creates real GPU textures.
    [[nodiscard]] virtual Core::Result<GpuTextureId> createTexture2D(const Texture2DUploadDesc& desc)
    {
        static_cast<void>(desc);
        return Core::failure(RenderErrorCode::TextureUploadUnsupported,
                             "This render device does not support Texture2D upload");
    }
    // Non-consuming ownership check. Success proves texture is currently live on
    // this device; failure leaves the candidate and backend state unchanged.
    [[nodiscard]] virtual Core::Status validateTexture2D(GpuTextureId texture) const noexcept
    {
        static_cast<void>(texture);
        return Core::failure(RenderErrorCode::TextureUploadUnsupported,
                             "This render device does not support Texture2D validation");
    }
    [[nodiscard]] virtual Core::Status destroyTexture2D(GpuTextureId texture) noexcept
    {
        static_cast<void>(texture);
        return Core::failure(RenderErrorCode::TextureUploadUnsupported,
                             "This render device does not support Texture2D destroy");
    }
    // On success, logically invalidates texture and clears every device binding
    // that references it before returning. completionPin is released only after
    // the backend can safely hand the native resource to its destroy path. On
    // failure, texture, bindings, and completionPin are unchanged. Null/default
    // paths complete synchronously; real backends may retain the pin until a GPU
    // completion marker.
    [[nodiscard]] virtual Core::Status retireTexture2D(GpuTextureId texture,
                                                       FramePin& completionPin) noexcept
    {
        auto status = destroyTexture2D(texture);
        if (status)
        {
            completionPin.release();
        }
        return status;
    }
    [[nodiscard]] virtual Core::Result<GpuEnvironmentMapId>
    createEnvironmentMap(const EnvironmentMapUploadDesc& desc)
    {
        static_cast<void>(desc);
        return Core::failure(RenderErrorCode::EnvironmentMapUploadUnsupported,
                             "This render device does not support EnvironmentMap upload");
    }
    [[nodiscard]] virtual Core::Status
    validateEnvironmentMap(GpuEnvironmentMapId environmentMap) const noexcept
    {
        static_cast<void>(environmentMap);
        return Core::failure(RenderErrorCode::EnvironmentMapUploadUnsupported,
                             "This render device does not support EnvironmentMap validation");
    }
    [[nodiscard]] virtual Core::Status
    destroyEnvironmentMap(GpuEnvironmentMapId environmentMap) noexcept
    {
        static_cast<void>(environmentMap);
        return Core::failure(RenderErrorCode::EnvironmentMapUploadUnsupported,
                             "This render device does not support EnvironmentMap destroy");
    }
    [[nodiscard]] virtual Core::Status retireEnvironmentMap(
        GpuEnvironmentMapId environmentMap, FramePin& completionPin) noexcept
    {
        auto status = destroyEnvironmentMap(environmentMap);
        if (status)
        {
            completionPin.release();
        }
        return status;
    }
    // Bind a GPU texture for Texture2D frame-resource descriptors with a
    // matching non-zero deviceBindingKey.
    // An invalid GpuTextureId clears the binding.
    [[nodiscard]] virtual Core::Status setTexture2DBinding(u32 deviceBindingKey,
                                                           GpuTextureId texture) noexcept
    {
        static_cast<void>(deviceBindingKey);
        static_cast<void>(texture);
        return Core::failure(RenderErrorCode::TextureUploadUnsupported,
                             "This render device does not support Texture2D binding");
    }
    // Optional custom fragment shader path. Default implementations return Unsupported, so a
    // backend that cannot link a user fragment stage fails closed rather than accepting the upload
    // and silently drawing with the engine shader.
    [[nodiscard]] virtual Core::Result<GpuShaderId> createShader(const GpuShaderUploadDesc& desc)
    {
        static_cast<void>(desc);
        return Core::failure(RenderErrorCode::ShaderUploadUnsupported,
                             "This render device does not support custom shader upload");
    }
    [[nodiscard]] virtual Core::Status validateShader(GpuShaderId shader) const noexcept
    {
        static_cast<void>(shader);
        return Core::failure(RenderErrorCode::ShaderUploadUnsupported,
                             "This render device does not support custom shader validation");
    }
    [[nodiscard]] virtual Core::Status destroyShader(GpuShaderId shader) noexcept
    {
        static_cast<void>(shader);
        return Core::failure(RenderErrorCode::ShaderUploadUnsupported,
                             "This render device does not support custom shader destroy");
    }
    // On success, logically invalidates shader and clears every device binding that references it
    // before returning. completionPin is released only once the backend can safely hand the native
    // program to its destroy path, which matters more here than for a texture: a program in flight
    // is still referenced by submitted draws.
    [[nodiscard]] virtual Core::Status retireShader(GpuShaderId shader,
                                                    FramePin& completionPin) noexcept
    {
        auto status = destroyShader(shader);
        if (status)
        {
            completionPin.release();
        }
        return status;
    }
    // Publishes shader under a caller-chosen non-zero key, which is what a Shader frame-resource
    // descriptor references. An invalid GpuShaderId clears the binding.
    [[nodiscard]] virtual Core::Status setShaderBinding(u32 deviceBindingKey,
                                                        GpuShaderId shader) noexcept
    {
        static_cast<void>(deviceBindingKey);
        static_cast<void>(shader);
        return Core::failure(RenderErrorCode::ShaderUploadUnsupported,
                             "This render device does not support custom shader bindings");
    }
    // Publishes values for a custom shader's author-declared uniforms under a caller-chosen non-zero
    // key. An empty value table clears the binding.
    //
    // The key is independent of the shader binding key so one shader can be drawn with many value
    // sets in a single frame, which is the whole point of a material.
    [[nodiscard]] virtual Core::Status
    setShaderUniformBinding(u32 deviceBindingKey, const GpuShaderUniformBindingDesc& desc) noexcept
    {
        static_cast<void>(deviceBindingKey);
        static_cast<void>(desc);
        return Core::failure(RenderErrorCode::ShaderUploadUnsupported,
                             "This render device does not support custom shader uniform bindings");
    }
    // Publishes textures for a custom shader's author-declared samplers under a key in the same
    // namespace as setShaderUniformBinding, so one material's numbers and textures share one key. An
    // empty table clears the texture half of that key and leaves its values alone.
    //
    // Kept separate from setShaderUniformBinding rather than added to its desc so that rebinding a
    // texture does not require republishing the values, and so a caller that uses only one of the two
    // is not forced to model the other.
    [[nodiscard]] virtual Core::Status
    setShaderTextureBinding(u32 deviceBindingKey, const GpuShaderTextureBindingDesc& desc) noexcept
    {
        static_cast<void>(deviceBindingKey);
        static_cast<void>(desc);
        return Core::failure(RenderErrorCode::ShaderUploadUnsupported,
                             "This render device does not support custom shader texture bindings");
    }
    [[nodiscard]] Core::Result<u32> createShaderBinding(GpuShaderId shader) noexcept
    {
        if (!shader)
        {
            return Core::failure(RenderErrorCode::InvalidShaderUpload,
                                 "Shader binding requires a live GPU shader");
        }
        if (m_nextShaderBindingKey == 0)
        {
            return Core::failure(RenderErrorCode::ShaderBindingKeyExhausted,
                                 "Render device exhausted non-zero Shader binding keys");
        }

        const u32 candidateKey = m_nextShaderBindingKey;
        if (auto status = setShaderBinding(candidateKey, shader); !status)
        {
            return Core::failure(std::move(status.error()));
        }
        m_nextShaderBindingKey =
            candidateKey == (std::numeric_limits<u32>::max)() ? 0U : candidateKey + 1U;
        return candidateKey;
    }
    // Allocates a non-zero key in the ShaderUniforms namespace and publishes desc.
    // An empty value table still consumes a key: the draw names the slot, and a later
    // setShaderUniformBinding fills it. Caller-selected keys passed to
    // setShaderUniformBinding share this namespace and must not be mixed with
    // allocator-managed bindings. Independent of createShaderBinding so one program
    // can have many materials.
    [[nodiscard]] Core::Result<u32>
    createShaderUniformBinding(const GpuShaderUniformBindingDesc& desc = {}) noexcept
    {
        if (m_nextShaderUniformBindingKey == 0)
        {
            return Core::failure(RenderErrorCode::ShaderUniformBindingKeyExhausted,
                                 "Render device exhausted non-zero ShaderUniforms binding keys");
        }

        const u32 candidateKey = m_nextShaderUniformBindingKey;
        if (auto status = setShaderUniformBinding(candidateKey, desc); !status)
        {
            return Core::failure(std::move(status.error()));
        }
        m_nextShaderUniformBindingKey =
            candidateKey == (std::numeric_limits<u32>::max)() ? 0U : candidateKey + 1U;
        return candidateKey;
    }
    // What this device can hardware decode. Always answerable: a device with no
    // decoder reports an all-false capability set rather than failing, so a caller
    // can choose a still-image fallback without treating absence as an error.
    [[nodiscard]] virtual VideoDecodeCapabilities videoDecodeCapabilities() const noexcept
    {
        return VideoDecodeCapabilities{};
    }
    // Whether this exact stream shape can be decoded. Coarse capability reporting
    // cannot answer this: a device may support the codec and bit depth and still
    // reject a specific extent or picture-buffer layout.
    [[nodiscard]] virtual bool isVideoDecodeSupported(
        const VideoDecodeTextureDesc& desc) const noexcept
    {
        static_cast<void>(desc);
        return false;
    }
    // Creates a decode destination. The result is an ordinary sampleable texture:
    // colour conversion happens inside the device, so callers bind and sample it
    // exactly like an uploaded Texture2D and destroy it with destroyTexture2D.
    [[nodiscard]] virtual Core::Result<GpuTextureId> createVideoDecodeTexture(
        const VideoDecodeTextureDesc& desc)
    {
        static_cast<void>(desc);
        return Core::failure(RenderErrorCode::VideoDecodeUnsupported,
                             "This render device does not support hardware video decoding");
    }
    // Advances one decode target: enqueues access units, moves the presentation
    // clock, or both. Called once per frame per live clip.
    [[nodiscard]] virtual Core::Status submitVideoDecodeFrame(
        GpuTextureId texture, const VideoDecodeSubmission& submission) noexcept
    {
        static_cast<void>(texture);
        static_cast<void>(submission);
        return Core::failure(RenderErrorCode::VideoDecodeUnsupported,
                             "This render device does not support hardware video decoding");
    }
    // Transactionally allocates a non-zero key from this device's Texture2D key
    // namespace and binds texture. Backend failure does not consume the key.
    // Caller-selected keys passed directly to setTexture2DBinding share the
    // namespace and must not be mixed with allocator-managed bindings.
    [[nodiscard]] Core::Result<u32> createTexture2DBinding(GpuTextureId texture) noexcept
    {
        if (!texture)
        {
            return Core::failure(RenderErrorCode::InvalidTextureUpload,
                                 "Texture2D binding requires a live GPU texture");
        }
        if (m_nextTexture2DBindingKey == 0)
        {
            return Core::failure(RenderErrorCode::TextureBindingKeyExhausted,
                                 "Render device exhausted non-zero Texture2D binding keys");
        }

        const u32 candidateKey = m_nextTexture2DBindingKey;
        if (auto status = setTexture2DBinding(candidateKey, texture); !status)
        {
            return Core::failure(std::move(status.error()));
        }
        m_nextTexture2DBindingKey =
            candidateKey == (std::numeric_limits<u32>::max)() ? 0U : candidateKey + 1U;
        return candidateKey;
    }

    // M11-D1: capture primary backbuffer as RGBA8 (top-left origin) after present.
    // Default Unsupported; Null returns Unsupported; bgfx implements via requestScreenShot.
    // Must not be called while a frame is open (between submit and present).
    //
    // This reads back *after* the frame it is called between has already been handed to
    // the backend, so the pixels it returns are whatever the surface held before that
    // point, not the frame the caller just submitted. Use the arm/collect pair below to
    // read back a specific frame's own pixels.
    [[nodiscard]] virtual Core::Result<Rgba8FrameCapture> capturePrimaryFrameRgba8()
    {
        return Core::failure(RenderErrorCode::FrameCaptureUnsupported,
                             "This render device does not support primary frame capture");
    }

    // Arms a read-back of the next presented frame. The request must reach the backend
    // before that frame is dispatched, which is why this cannot be expressed as a single
    // call: by the time a caller could ask, the frame is already gone. Call this before
    // submitFrame, then collectPrimaryFrameCapture after the following present.
    //
    // Arming twice without collecting keeps the first request and is not an error: the
    // capture belongs to the next presented frame either way.
    [[nodiscard]] virtual Core::Status requestPrimaryFrameCaptureOnNextPresent()
    {
        return Core::failure(RenderErrorCode::FrameCaptureUnsupported,
                             "This render device does not support primary frame capture");
    }

    // Takes the armed capture. Fails if none was armed, or if the backend did not
    // deliver one within its bounded wait; an empty result is never returned as success.
    [[nodiscard]] virtual Core::Result<Rgba8FrameCapture> collectPrimaryFrameCapture()
    {
        return Core::failure(RenderErrorCode::FrameCaptureUnsupported,
                             "This render device does not support primary frame capture");
    }

    // Optional StaticMesh GPU path (M11-E2 / RENDER-001-VERTEX-TANGENTS).
    // Null records logical meshes; bgfx creates a P3N3T4UV2 VB and U32 IB.
    [[nodiscard]] virtual Core::Result<GpuMeshId> createStaticMesh(const StaticMeshUploadDesc& desc)
    {
        static_cast<void>(desc);
        return Core::failure(RenderErrorCode::MeshUploadUnsupported,
                             "This render device does not support StaticMesh upload");
    }
    // Optional SkinnedMesh GPU path. Returned ids share the
    // GPU mesh slot/binding-key namespace and retire through
    // destroyGpuMesh()/retireGpuMesh(), but the slot remembers its skin
    // stream and joint count: only skinned draw items may consume it, and
    // static batches referencing a skinned binding fail closed.
    [[nodiscard]] virtual Core::Result<GpuMeshId> createSkinnedMesh(const SkinnedMeshUploadDesc& desc)
    {
        static_cast<void>(desc);
        return Core::failure(RenderErrorCode::MeshUploadUnsupported,
                             "This render device does not support SkinnedMesh upload");
    }
    [[nodiscard]] virtual Core::Status destroyGpuMesh(GpuMeshId mesh) noexcept
    {
        static_cast<void>(mesh);
        return Core::failure(RenderErrorCode::MeshUploadUnsupported,
                             "This render device does not support GPU mesh destroy");
    }
    // Same ownership contract as retireTexture2D().
    [[nodiscard]] virtual Core::Status retireGpuMesh(GpuMeshId mesh,
                                                     FramePin& completionPin) noexcept
    {
        auto status = destroyGpuMesh(mesh);
        if (status)
        {
            completionPin.release();
        }
        return status;
    }

    // Advances already-submitted retirement completion without fabricating a
    // GPU fence. The default/Null path is already complete. A backend may
    // return GpuRetirementUnsupported when only shutdown can provide a drain.
    [[nodiscard]] virtual Core::Status drainGpuRetirements() noexcept
    {
        return Core::success();
    }
    // Bind a GPU mesh for Mesh3D descriptors with a matching device binding key
    // (0 clears binding). Key 1 remains the built-in procedural cube fixture when unbound.
    [[nodiscard]] virtual Core::Status setMesh3DBinding(u32 meshKey, GpuMeshId mesh) noexcept
    {
        static_cast<void>(meshKey);
        static_cast<void>(mesh);
        return Core::failure(RenderErrorCode::MeshUploadUnsupported,
                             "This render device does not support Mesh3D mesh binding");
    }
    // Transactionally allocates a key from this device's Mesh3D mesh namespace.
    // Key 1 remains reserved for the built-in procedural cube fixture. Failed
    // bindings do not consume a key; a cleared binding returns its key to the
    // allocator's reusable range.
    // Caller-selected keys passed to setMesh3DBinding share this namespace and
    // must not be mixed with allocator-managed bindings.
    [[nodiscard]] Core::Result<u32> createMesh3DBinding(GpuMeshId mesh) noexcept
    {
        if (!mesh)
        {
            return Core::failure(RenderErrorCode::InvalidMeshUpload,
                                 "Mesh3D binding requires a live GPU mesh");
        }
        if (m_nextMesh3DBindingKey == 0)
        {
            return Core::failure(RenderErrorCode::Mesh3DBindingKeyExhausted,
                                 "Render device exhausted Mesh3D mesh binding keys");
        }

        u32 candidateKey = m_nextMesh3DBindingKey;
        while (candidateKey != 0U && isMesh3DBindingKeyInUse(candidateKey))
        {
            candidateKey = candidateKey == (std::numeric_limits<u32>::max)()
                               ? 0U
                               : candidateKey + 1U;
        }
        if (candidateKey == 0U)
        {
            return Core::failure(RenderErrorCode::Mesh3DBindingKeyExhausted,
                                 "Render device exhausted Mesh3D mesh binding keys");
        }
        if (auto status = setMesh3DBinding(candidateKey, mesh); !status)
        {
            return Core::failure(std::move(status.error()));
        }
        m_nextMesh3DBindingKey =
            candidateKey == (std::numeric_limits<u32>::max)() ? 0U : candidateKey + 1U;
        return candidateKey;
    }
    // Atomically replaces all texture and scalar state for one material key.
    // Invalid texture handles clear their corresponding optional binding.
    [[nodiscard]] virtual Core::Status setMesh3DMaterialBinding(
        u32 materialKey, const Mesh3DMaterialBindingDesc& desc) noexcept
    {
        static_cast<void>(materialKey);
        static_cast<void>(desc);
        return Core::failure(RenderErrorCode::TextureUploadUnsupported,
                             "This render device does not support Mesh3D material binding");
    }
    // Erases every texture and scalar state for materialKey. Supporting backends
    // treat an already-clear non-zero key as success.
    [[nodiscard]] virtual Core::Status clearMesh3DMaterialBinding(u32 materialKey) noexcept
    {
        static_cast<void>(materialKey);
        return Core::failure(RenderErrorCode::TextureUploadUnsupported,
                             "This render device does not support clearing Mesh3D material bindings");
    }
    // Transactionally allocates a key from this device's independent Mesh3D
    // material namespace. Failed bindings do not consume a key; a cleared
    // binding returns its key to the allocator's reusable range.
    // Caller-selected keys passed to the material setters share this namespace
    // and must not be mixed with allocator-managed bindings.
    [[nodiscard]] Core::Result<u32> createMesh3DMaterialBinding(
        const Mesh3DMaterialBindingDesc& desc) noexcept
    {
        if (m_nextMesh3DMaterialBindingKey == 0)
        {
            return Core::failure(RenderErrorCode::Mesh3DMaterialBindingKeyExhausted,
                                 "Render device exhausted Mesh3D material binding keys");
        }

        u32 candidateKey = m_nextMesh3DMaterialBindingKey;
        while (candidateKey != 0U && isMesh3DMaterialBindingKeyInUse(candidateKey))
        {
            candidateKey = candidateKey == (std::numeric_limits<u32>::max)()
                               ? 0U
                               : candidateKey + 1U;
        }
        if (candidateKey == 0U)
        {
            return Core::failure(RenderErrorCode::Mesh3DMaterialBindingKeyExhausted,
                                 "Render device exhausted Mesh3D material binding keys");
        }
        if (auto status = setMesh3DMaterialBinding(candidateKey, desc); !status)
        {
            return Core::failure(std::move(status.error()));
        }
        m_nextMesh3DMaterialBindingKey =
            candidateKey == (std::numeric_limits<u32>::max)() ? 0U : candidateKey + 1U;
        return candidateKey;
    }
    // M11-E5: bind baseColor texture for Mesh3D batches with matching materialKey
    // (0 clears). Unbound materialKey samples the default 1x1 white texture.
    [[nodiscard]] virtual Core::Status setMesh3DMaterialTextureBinding(u32 materialKey,
                                                                       GpuTextureId texture) noexcept
    {
        static_cast<void>(materialKey);
        static_cast<void>(texture);
        return Core::failure(RenderErrorCode::TextureUploadUnsupported,
                             "This render device does not support Mesh3D material texture binding");
    }
    // RENDER-001: bind optional glTF metallic-roughness texture (G=roughness, B=metallic)
    // for Mesh3D batches with matching materialKey (invalid texture clears). Unbound uses
    // device defaults (or setMesh3DMaterialFactors) without sampling a map.
    [[nodiscard]] virtual Core::Status setMesh3DMaterialMetallicRoughnessTextureBinding(
        u32 materialKey, GpuTextureId texture) noexcept
    {
        static_cast<void>(materialKey);
        static_cast<void>(texture);
        return Core::failure(
            RenderErrorCode::TextureUploadUnsupported,
            "This render device does not support Mesh3D metallic-roughness texture binding");
    }
    // RENDER-001: per-materialKey metallic/roughness factors from Cooked Material v3.
    // Values must be in [0,1]. materialKey 0 is invalid.
    // Unset keys use device defaults metallic=0, roughness=1 (dielectric matte).
    // Cooked glTF defaults are often metallic=1; callers should setMesh3DMaterialFactors
    // from parseMaterialFromCooked (sample_3d does).
    [[nodiscard]] virtual Core::Status setMesh3DMaterialFactors(u32 materialKey, float metallic,
                                                                float roughness) noexcept
    {
        static_cast<void>(materialKey);
        static_cast<void>(metallic);
        static_cast<void>(roughness);
        return Core::failure(RenderErrorCode::TextureUploadUnsupported,
                             "This render device does not support Mesh3D material factors");
    }
    // RENDER-001: optional tangent-space normal map for Mesh3D materialKey (invalid clears).
    // Unbound uses geometric normals only (no map sample).
    [[nodiscard]] virtual Core::Status setMesh3DMaterialNormalTextureBinding(u32 materialKey,
                                                                             GpuTextureId texture) noexcept
    {
        static_cast<void>(materialKey);
        static_cast<void>(texture);
        return Core::failure(RenderErrorCode::TextureUploadUnsupported,
                             "This render device does not support Mesh3D normal texture binding");
    }
    // RENDER-001: one direct-light submission model for Opaque3D
    // Cook-Torrance GGX.
    // CPU descriptors carry dynamic light lists; each backend validates its actual
    // GPU slots. Ambient is non-negative; directions are normalized. Point/spot
    // positions and influence radii are world-space; spot cones use ordered cosines.
    // IBL is configured independently through setMesh3DImageBasedLighting().
    // Directional shadow authoring belongs to the frame snapshot and pass scheduler.
    [[nodiscard]] virtual Core::Status setMesh3DLighting(const Mesh3DLightingDesc& lighting) noexcept
    {
        static_cast<void>(lighting);
        return Core::failure(RenderErrorCode::TextureUploadUnsupported,
                             "This render device does not support Mesh3D lighting");
    }
    [[nodiscard]] virtual Core::Status setMesh3DImageBasedLighting(
        const Mesh3DImageBasedLightingDesc& lighting) noexcept
    {
        static_cast<void>(lighting);
        return Core::failure(RenderErrorCode::EnvironmentMapUploadUnsupported,
                             "This render device does not support Mesh3D image-based lighting");
    }
    [[nodiscard]] virtual Core::Status clearMesh3DImageBasedLighting() noexcept
    {
        return Core::failure(RenderErrorCode::EnvironmentMapUploadUnsupported,
                             "This render device does not support clearing Mesh3D image-based lighting");
    }

  protected:
    IRenderDevice() noexcept = default;

    [[nodiscard]] u32 resourceOwnerId() const noexcept { return m_resourceOwnerId; }

    [[nodiscard]] virtual bool isMesh3DBindingKeyInUse(u32 key) const noexcept
    {
        static_cast<void>(key);
        return false;
    }

    [[nodiscard]] virtual bool isMesh3DMaterialBindingKeyInUse(u32 key) const noexcept
    {
        static_cast<void>(key);
        return false;
    }

    // Binding keys are device-local and become reusable once the backend has
    // removed the corresponding binding. A low-water mark is sufficient here:
    // the allocator walks upward from the smallest released key without adding
    // a second allocation-owning data structure. Key 1 is reserved for the
    // procedural cube/material fixtures and is never returned.
    void recycleMesh3DBindingKey(u32 key) noexcept
    {
        if (key >= 2U && (m_nextMesh3DBindingKey == 0U || key < m_nextMesh3DBindingKey))
        {
            m_nextMesh3DBindingKey = key;
        }
    }

    void recycleMesh3DMaterialBindingKey(u32 key) noexcept
    {
        if (key >= 2U &&
            (m_nextMesh3DMaterialBindingKey == 0U || key < m_nextMesh3DMaterialBindingKey))
        {
            m_nextMesh3DMaterialBindingKey = key;
        }
    }

  private:
    [[nodiscard]] static u32 allocateResourceOwnerId() noexcept
    {
        static std::atomic<u64> nextOwner{1};
        constexpr u64 MaximumOwner = static_cast<u64>((std::numeric_limits<u32>::max)()) - 1U;

        u64 candidate = nextOwner.load(std::memory_order_relaxed);
        while (candidate <= MaximumOwner)
        {
            if (nextOwner.compare_exchange_weak(candidate, candidate + 1,
                                                std::memory_order_relaxed,
                                                std::memory_order_relaxed))
            {
                return static_cast<u32>(candidate);
            }
        }
        std::terminate();
    }

    u32 m_resourceOwnerId = allocateResourceOwnerId();
    u32 m_nextTexture2DBindingKey = 1;
    u32 m_nextRenderTextureBindingKey = 1;
    u32 m_nextShaderBindingKey = 1;
    u32 m_nextShaderUniformBindingKey = 1;
    u32 m_nextMesh3DBindingKey = 2;
    // Key 1 is reserved for the built-in opaque 3D fixture material.
    u32 m_nextMesh3DMaterialBindingKey = 2;
};

using RenderDeviceFactory =
    Core::MoveOnlyFunction<Core::Result<std::unique_ptr<IRenderDevice>>(const RenderDeviceCreateParams&)>;

} // namespace Tina::Render
