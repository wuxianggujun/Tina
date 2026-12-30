#include <tina/runtime/EngineHost.hpp>
#include <tina/core/base/Types.hpp>

#include <tina/platform/PlatformBackend.hpp>
#include <tina/render/FramePin.hpp>
#include <tina/render/RenderDevice.hpp>
#include <tina/render/RenderFramePacket.hpp>
#include <tina/render/RenderScene.hpp>
#include <tina/runtime/GameApplication.hpp>
#include <tina/runtime/GameStateCommands.hpp>
#include <tina/runtime/PhaseContexts.hpp>
#include <tina/runtime/RuntimeErrors.hpp>
#include <tina/audio/AudioEngine.hpp>
#include <tina/audio/AudioErrors.hpp>
#include <tina/runtime/spi/EngineCompositionFactories.hpp>
#include <tina/runtime/spi/PlatformEventDispatcher.hpp>
#include <tina/task/TaskErrors.hpp>
#include <tina/task/TaskSystem.hpp>
#include <tina/ui/UIPublicationPipeline.hpp>

#include <tina/core/base/ScopeExit.hpp>
#include <tina/core/diagnostics/Diagnostics.hpp>
#include <tina/core/diagnostics/Log.hpp>
#include <tina/core/io/UserPaths.hpp>
#include <tina/core/memory/FrameArena.hpp>
#include <tina/core/trace/Trace.hpp>

#include "input/ActionMapper.hpp"
#include "PrimaryPostProcess.hpp"
#include "input/LastPresentedCamera2DLatch.hpp"
#include "input/UIInputRouteProducer.hpp"
#include "ui/PrimaryWindowUICapabilityState.hpp"
#include "ui/PrimaryWindowUIColorSchemeCoordinator.hpp"
#include "ui/PrimaryWindowUIContextOwner.hpp"
#include "ui/PrimaryWindowUIDisplayCoordinator.hpp"
#include "ui/PrimaryWindowUILayoutCoordinator.hpp"
#include "ui/PrimaryWindowTextInputPlacementCoordinator.hpp"
#include "ui/PrimaryWindowSoftKeyboardCoordinator.hpp"

#include "integration/WindowSurfaceLeaseAccess.hpp"

#if defined(TINA_HAS_UI_UIA)
#include "WindowsUiaHostBridge.hpp"
#include <tina/ui/UIAccessibility.hpp>
#include <Windows.h>
#endif

#include <algorithm>
#include <cmath>
#include <concepts>
#include <functional>
#include <limits>
#include <memory>
#include <memory_resource>
#include <new>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <utility>
#include <variant>

namespace Tina {
namespace {

[[nodiscard]] std::string safeExceptionDetail(const std::exception& exception)
{
    constexpr Tina::Core::usize maximumLength = 256;
    const std::string_view source =
        exception.what() != nullptr ? std::string_view(exception.what()) : std::string_view{};

    std::string result;
    result.reserve((std::min)(source.size(), maximumLength));
    Tina::Core::usize index = 0;
    while (index < source.size() && result.size() < maximumLength)
    {
        const auto first = static_cast<unsigned char>(source[index]);
        if (first <= 0x7FU)
        {
            result.push_back(first >= 0x20U && first != 0x7FU ? static_cast<char>(first) : '?');
            ++index;
            continue;
        }

        Tina::Core::usize encodedLength = 0;
        char32_t codePoint = 0;
        char32_t minimumCodePoint = 0;
        if ((first & 0xE0U) == 0xC0U)
        {
            encodedLength = 2;
            codePoint = first & 0x1FU;
            minimumCodePoint = 0x80U;
        } else if ((first & 0xF0U) == 0xE0U)
        {
            encodedLength = 3;
            codePoint = first & 0x0FU;
            minimumCodePoint = 0x800U;
        } else if ((first & 0xF8U) == 0xF0U)
        {
            encodedLength = 4;
            codePoint = first & 0x07U;
            minimumCodePoint = 0x10000U;
        }

        bool valid = encodedLength != 0 && encodedLength <= source.size() - index;
        for (Tina::Core::usize offset = 1; valid && offset < encodedLength; ++offset)
        {
            const auto continuation = static_cast<unsigned char>(source[index + offset]);
            valid = (continuation & 0xC0U) == 0x80U;
            if (valid)
            {
                codePoint = (codePoint << 6U) | (continuation & 0x3FU);
            }
        }
        valid = valid && codePoint >= minimumCodePoint && codePoint <= 0x10FFFFU &&
                !(codePoint >= 0xD800U && codePoint <= 0xDFFFU);

        if (!valid)
        {
            result.push_back('?');
            ++index;
            continue;
        }
        if (encodedLength > maximumLength - result.size())
        {
            break;
        }
        result.append(source.substr(index, encodedLength));
        index += encodedLength;
    }
    return result;
}

[[nodiscard]] Core::Error boundaryException(Core::ErrorCode errorCode, std::string_view operation,
                                            std::string_view detail = {})
{
    Core::Error error{errorCode, "An exception crossed a Tina module boundary"};
    error.addContext(operation, detail);
    return error;
}

template <typename Function>
[[nodiscard]] auto invokeResultBoundary(std::string_view operation, Core::ErrorCode exceptionCode,
                                        Function&& function) -> std::invoke_result_t<Function&>
{
    using ResultType = std::invoke_result_t<Function&>;
    try
    {
        ResultType result = std::invoke(function);
        if (!result)
        {
            auto error = std::move(result.error());
            error.addContext(operation);
            return Core::failure(std::move(error));
        }
        return result;
    } catch (const std::bad_alloc&)
    {
        return Core::failure(boundaryException(Core::CoreErrorCode::OutOfMemory, operation));
    } catch (const std::exception& exception)
    {
        return Core::failure(boundaryException(exceptionCode, operation, safeExceptionDetail(exception)));
    } catch (...)
    {
        return Core::failure(boundaryException(exceptionCode, operation, "non-standard exception"));
    }
}

[[nodiscard]] Core::Error factoryReturnedNull(std::string_view factoryName)
{
    Core::Error error{RuntimeErrorCode::EngineFactoryReturnedNull,
                      "An Engine factory returned success with a null product"};
    error.addContext("EngineHost::Create", factoryName);
    return error;
}

[[nodiscard]] Core::Error initialStateWasNull()
{
    Core::Error error{RuntimeErrorCode::InitialGameStateWasNull,
                      "IGameApplication returned success with a null initial state"};
    error.addContext("EngineHost::run", "IGameApplication::createInitialState");
    return error;
}

[[nodiscard]] std::string framePosition(u64 frameIndex, u64 simulationTick)
{
    return "frame=" + std::to_string(frameIndex) + ", simulationTick=" + std::to_string(simulationTick);
}

template <typename Transition, typename IsReset>
[[nodiscard]] Core::Status validateBoundedBatchShape(std::span<const Transition> batch, u32 configuredCapacity,
                                                     IsReset&& isReset, std::string_view batchName)
{
    const usize maximumStoredCount = static_cast<usize>(configuredCapacity) + 1U;
    if (batch.size() > maximumStoredCount)
    {
        Core::Error error{RuntimeErrorCode::LifecycleInvariantViolation,
                          "A Platform backend exceeded its configured frame capacity"};
        error.addContext("EngineHost::run", batchName);
        return Core::failure(std::move(error));
    }

    bool hasReset = false;
    for (usize index = 0; index < batch.size(); ++index)
    {
        if (!std::invoke(isReset, batch[index]))
        {
            continue;
        }
        if (hasReset || index + 1U != batch.size())
        {
            Core::Error error{RuntimeErrorCode::LifecycleInvariantViolation,
                              "A Platform stream reset must be the final and only reset in its batch"};
            error.addContext("EngineHost::run", batchName);
            return Core::failure(std::move(error));
        }
        hasReset = true;
    }

    if (batch.size() > configuredCapacity && !hasReset)
    {
        Core::Error error{RuntimeErrorCode::LifecycleInvariantViolation,
                          "The reserved Platform overflow slot must contain a stream reset"};
        error.addContext("EngineHost::run", batchName);
        return Core::failure(std::move(error));
    }
    return Core::success();
}

[[nodiscard]] Core::Status validatePlatformBatchShape(const Platform::PlatformFrameView& frame,
                                                      const Platform::PlatformFrameCapacityConfig& frameCapacities)
{
    const auto inputTransitions = frame.inputTransitions();
    if (auto status = validateBoundedBatchShape(
            inputTransitions, frameCapacities.inputTransitionCapacity,
            [](const Platform::InputTransition& transition) noexcept {
                return std::holds_alternative<Platform::InputStreamReset>(transition.payload);
            },
            "input transition batch");
        !status)
    {
        return status;
    }

    const usize inputTextByteCapacity = frameCapacities.inputTextByteCapacity;
    usize inputTextByteCount = 0;
    for (const Platform::InputTransition& transition : inputTransitions)
    {
        usize transitionTextByteCount = 0;
        if (const auto* text = std::get_if<Platform::TextInputTransition>(&transition.payload); text != nullptr)
        {
            transitionTextByteCount = text->committedUtf8.size();
        } else if (const auto* composition = std::get_if<Platform::TextCompositionTransition>(&transition.payload);
                   composition != nullptr)
        {
            transitionTextByteCount = composition->preeditUtf8.size();
        }
        if (inputTextByteCount > inputTextByteCapacity ||
            transitionTextByteCount > inputTextByteCapacity - inputTextByteCount)
        {
            return Core::failure(RuntimeErrorCode::LifecycleInvariantViolation,
                                 "Platform input text exceeded its configured frame byte capacity");
        }
        inputTextByteCount += transitionTextByteCount;
    }

    const auto platformEvents = frame.platformEvents();
    usize fileDropPathCount = 0;
    usize fileDropByteCount = 0;
    for (const Platform::PlatformEvent& event : platformEvents)
    {
        const auto* fileDrop = std::get_if<Platform::FileDropEvent>(&event.payload);
        if (fileDrop == nullptr)
        {
            continue;
        }
        const Platform::WindowFrameSnapshot* primaryWindow = frame.primaryWindow();
        if (primaryWindow == nullptr || frame.windows().size() != 1 ||
            fileDrop->window != primaryWindow->metrics.window || !std::isfinite(fileDrop->logicalX) ||
            !std::isfinite(fileDrop->logicalY) || fileDrop->paths.empty())
        {
            return Core::failure(RuntimeErrorCode::LifecycleInvariantViolation,
                                 "A file-drop event is not routed to the committed primary window");
        }
        if (fileDropPathCount > static_cast<usize>(frameCapacities.fileDropPathCapacity) ||
            fileDrop->paths.size() > static_cast<usize>(frameCapacities.fileDropPathCapacity) - fileDropPathCount)
        {
            return Core::failure(RuntimeErrorCode::LifecycleInvariantViolation,
                                 "Platform file-drop paths exceeded their configured frame capacity");
        }
        fileDropPathCount += fileDrop->paths.size();
        for (const std::string_view path : fileDrop->paths)
        {
            if (path.empty() || !Core::isStrictUtf8WithoutNul(path) ||
                fileDropByteCount > static_cast<usize>(frameCapacities.fileDropByteCapacity) ||
                path.size() > static_cast<usize>(frameCapacities.fileDropByteCapacity) - fileDropByteCount)
            {
                return Core::failure(RuntimeErrorCode::LifecycleInvariantViolation,
                                     "Platform file-drop text exceeded its configured frame byte capacity");
            }
            fileDropByteCount += path.size();
        }
    }

    return validateBoundedBatchShape(
        platformEvents, frameCapacities.platformEventCapacity,
        [](const Platform::PlatformEvent& event) noexcept {
            return std::holds_alternative<Platform::PlatformEventStreamReset>(event.payload);
        },
        "platform event batch");
}

[[nodiscard]] Core::Status validatePlatformSourceSequence(const Platform::PlatformFrameView& frame,
                                                          std::optional<u64>& lastAcceptedSequence)
{
    const auto inputs = frame.inputTransitions();
    const auto events = frame.platformEvents();
    usize inputIndex = 0;
    usize eventIndex = 0;
    u64 previous = lastAcceptedSequence.value_or(0);

    while (inputIndex < inputs.size() || eventIndex < events.size())
    {
        const bool takeInput =
            eventIndex == events.size() ||
            (inputIndex < inputs.size() && inputs[inputIndex].sequence <= events[eventIndex].sequence);
        const u64 current = takeInput ? inputs[inputIndex++].sequence : events[eventIndex++].sequence;
        if (current == 0 || current <= previous)
        {
            return Core::failure(RuntimeErrorCode::LifecycleInvariantViolation,
                                 "Platform input and event sequences must be globally strictly increasing");
        }
        previous = current;
    }

    if (previous != lastAcceptedSequence.value_or(0))
    {
        lastAcceptedSequence = previous;
    }
    return Core::success();
}

[[nodiscard]] Core::Status validateWindowSurfaceSnapshotStructure(const Integration::WindowSurfaceSnapshot& snapshot)
{
    if (!snapshot.surface.hasValue() || !snapshot.sourceWindow.hasValue() || snapshot.sourceMetricsRevision == 0 ||
        snapshot.surfaceRevision == 0)
    {
        return Core::failure(RuntimeErrorCode::LifecycleInvariantViolation,
                             "A WindowSurface snapshot contains an invalid identity or revision");
    }
    if (!std::isfinite(snapshot.contentScale.x) || !std::isfinite(snapshot.contentScale.y) ||
        snapshot.contentScale.x <= 0.0F || snapshot.contentScale.y <= 0.0F)
    {
        return Core::failure(RuntimeErrorCode::LifecycleInvariantViolation,
                             "A WindowSurface snapshot contains an invalid content scale");
    }
    const bool zeroExtent = snapshot.framebufferExtent.width == 0 || snapshot.framebufferExtent.height == 0;
    if (zeroExtent && !snapshot.suspended)
    {
        return Core::failure(RuntimeErrorCode::LifecycleInvariantViolation,
                             "A zero-sized WindowSurface must be suspended");
    }
    return Core::success();
}

[[nodiscard]] Core::Status
validateWindowSurfaceSnapshotForFrame(const Integration::WindowSurfaceSnapshot& snapshot,
                                      const Platform::PlatformFrameView& frame,
                                      const std::optional<Integration::WindowSurfaceSnapshot>& previous)
{
    if (auto status = validateWindowSurfaceSnapshotStructure(snapshot); !status)
    {
        return status;
    }

    const Platform::WindowFrameSnapshot* primaryWindow = frame.primaryWindow();
    if (primaryWindow == nullptr || frame.windows().size() != 1)
    {
        return Core::failure(RuntimeErrorCode::LifecycleInvariantViolation,
                             "A WindowSurface composition requires exactly one committed primary window");
    }

    const Platform::WindowMetricsSnapshot& metrics = primaryWindow->metrics;
    const bool expectedSuspended =
        metrics.minimized || metrics.framebufferExtent.width == 0 || metrics.framebufferExtent.height == 0;
    if (snapshot.sourceWindow != metrics.window || snapshot.sourceMetricsRevision != metrics.revision ||
        snapshot.framebufferExtent != metrics.framebufferExtent || snapshot.contentScale != metrics.contentScale ||
        snapshot.suspended != expectedSuspended)
    {
        return Core::failure(RuntimeErrorCode::LifecycleInvariantViolation,
                             "WindowSurface state does not match the committed Platform metrics");
    }

    if (!previous.has_value())
    {
        return Core::success();
    }
    if (snapshot.surface != previous->surface || snapshot.surfaceRevision < previous->surfaceRevision)
    {
        return Core::failure(RuntimeErrorCode::LifecycleInvariantViolation,
                             "WindowSurface identity changed or its revision moved backward");
    }
    if (snapshot.sourceWindow != previous->sourceWindow)
    {
        return Core::failure(RuntimeErrorCode::LifecycleInvariantViolation,
                             "WindowSurface source window identity changed");
    }
    if (snapshot.sourceMetricsRevision < previous->sourceMetricsRevision)
    {
        return Core::failure(RuntimeErrorCode::LifecycleInvariantViolation,
                             "WindowSurface source metrics revision moved backward");
    }

    if (snapshot.nativeBindingRevision < previous->nativeBindingRevision)
    {
        return Core::failure(RuntimeErrorCode::LifecycleInvariantViolation,
                             "WindowSurface native binding revision moved backward");
    }

    // A replaced native window counts as a facts change even when the geometry is identical, which is
    // exactly what Android delivers when an activity returns to the foreground at the same size.
    // Without this term the revision advanced while this check still saw "no change" and rejected the
    // frame -- measured on a device: every frame after a background/foreground cycle failed with
    // "revision must advance exactly once". RenderSurfaceStateTracker already folds the binding into
    // its own facts comparison; the two must agree or a rebind is valid for one and invalid for the
    // other.
    const bool nativeBindingChanged = snapshot.nativeBindingRevision != previous->nativeBindingRevision;
    const bool surfaceFactsChanged = snapshot.framebufferExtent != previous->framebufferExtent ||
                                     snapshot.contentScale != previous->contentScale ||
                                     snapshot.suspended != previous->suspended || nativeBindingChanged;
    if (surfaceFactsChanged && snapshot.sourceMetricsRevision == previous->sourceMetricsRevision)
    {
        return Core::failure(RuntimeErrorCode::LifecycleInvariantViolation,
                             "WindowSurface facts changed without a new source metrics revision");
    }

    const bool canAdvanceSurfaceRevision = previous->surfaceRevision != (std::numeric_limits<u64>::max)();
    const bool surfaceRevisionAdvancedExactlyOnce =
        canAdvanceSurfaceRevision && snapshot.surfaceRevision == previous->surfaceRevision + 1;
    if ((surfaceFactsChanged && !surfaceRevisionAdvancedExactlyOnce) ||
        (!surfaceFactsChanged && snapshot.surfaceRevision != previous->surfaceRevision))
    {
        return Core::failure(RuntimeErrorCode::LifecycleInvariantViolation,
                             "WindowSurface revision must advance exactly once for each committed state change");
    }
    return Core::success();
}

[[nodiscard]] Render::RenderSurfaceState
toRenderSurfaceState(const Integration::WindowSurfaceSnapshot& snapshot) noexcept
{
    return Render::RenderSurfaceState{
        .surface =
            {
                .owner = snapshot.surface.owner().value(),
                .index = snapshot.surface.index(),
                .generation = snapshot.surface.generation(),
            },
        .framebufferExtent =
            {
                .width = snapshot.framebufferExtent.width,
                .height = snapshot.framebufferExtent.height,
            },
        .contentScale =
            {
                .x = snapshot.contentScale.x,
                .y = snapshot.contentScale.y,
            },
        .sourceMetricsRevision = snapshot.sourceMetricsRevision,
        .surfaceRevision = snapshot.surfaceRevision,
        // Forwarded, not defaulted. Omitting it left RenderSurfaceState pinned at 1 forever, so
        // the ADR 0034 rebind path was reachable only from tests -- a published contract with no
        // production producer.
        .nativeBindingRevision = snapshot.nativeBindingRevision,
        .availability = snapshot.suspended ? Render::RenderSurfaceAvailability::Suspended
                                           : Render::RenderSurfaceAvailability::Active,
    };
}

[[nodiscard]] Render::RenderSceneFrameParameters
renderSceneFrameParameters(const Platform::PlatformFrameView& frame) noexcept
{
    const Platform::WindowFrameSnapshot* const primaryWindow = frame.primaryWindow();
    if (primaryWindow == nullptr)
    {
        return {};
    }

    const Platform::WindowMetricsSnapshot& metrics = primaryWindow->metrics;
    const bool hasFramebufferExtent =
        metrics.framebufferExtent.width != 0 && metrics.framebufferExtent.height != 0;
    const u32 width = hasFramebufferExtent ? metrics.framebufferExtent.width : metrics.logicalExtent.width;
    const u32 height = hasFramebufferExtent ? metrics.framebufferExtent.height : metrics.logicalExtent.height;
    if (width == 0 || height == 0)
    {
        return {};
    }
    return Render::RenderSceneFrameParameters{
        .primarySurfaceAspectRatio = static_cast<float>(static_cast<double>(width) / height),
    };
}

struct EngineModules final {
    // Created first, destroyed last (docs/runtime.md module order).
    Core::Duration shutdownDeadline;
    std::unique_ptr<Core::Diagnostics::Diagnostics> diagnostics;
    std::unique_ptr<Core::IMonotonicClock> monotonicClock;
    std::unique_ptr<Platform::IPlatformBackend> platform;
    std::unique_ptr<Task::ITaskSystem> taskSystem;
    std::unique_ptr<Render::IRenderDevice> renderDevice;
    // Optional (M11-A14). Null when createAudioEngine factory was empty.
    std::optional<Audio::AudioEngine> audioEngine;
    Integration::IPrimaryWindowSurfaceProvider* windowSurfaceProvider = nullptr;
    bool tasksJoined = false;

    explicit EngineModules(Core::Duration configuredShutdownDeadline) noexcept
        : shutdownDeadline(configuredShutdownDeadline)
    {
    }
    EngineModules(const EngineModules&) = delete;
    EngineModules& operator=(const EngineModules&) = delete;
    EngineModules(EngineModules&&) noexcept = default;
    EngineModules& operator=(EngineModules&&) noexcept = default;

    ~EngineModules() noexcept
    {
        shutdown();
    }

    [[nodiscard]] Core::Status shutdownFor(Core::Duration deadline) noexcept
    {
        const auto started = Core::MonotonicNativeClock::now();
        const auto remaining = [&] {
            return (std::max)(Core::Duration::zero(), deadline -
                Core::Duration{Core::MonotonicNativeClock::now() - started});
        };
        // The caller already passed its current remaining budget. Preserve that
        // exact value for the first owner; only subsequent owners consume elapsed
        // time from the shared deadline.
        if (auto status = joinTasksFor(deadline); !status)
        {
            return status;
        }
        if (audioEngine.has_value())
        {
            const Core::Duration audioDeadline = remaining();
            if (audioDeadline <= Core::Duration::zero())
            {
                return Core::failure(RuntimeErrorCode::ShutdownDeadlineExceeded,
                                     "AudioEngine shutdown has no remaining time budget");
            }
            if (auto status = audioEngine->shutdownFor(audioDeadline); !status)
            {
                auto error = std::move(status.error());
                if (error.code == Audio::AudioErrorCode::ShutdownDeadlineExceeded)
                {
                    error.code = RuntimeErrorCode::ShutdownDeadlineExceeded;
                    error.addContext("EngineModules::shutdownFor",
                                     "Audio owner retained; retry EngineHost::stop");
                }
                return Core::failure(std::move(error));
            }
            audioEngine.reset();
        }
        if (renderDevice != nullptr)
        {
            renderDevice->shutdown();
            renderDevice.reset();
        }
        if (taskSystem != nullptr)
        {
            taskSystem.reset();
        }
        if (platform != nullptr)
        {
            windowSurfaceProvider = nullptr;
            platform->shutdown();
            platform.reset();
        }
        monotonicClock.reset();
        if (diagnostics != nullptr)
        {
            // Unpublish before destroying: the macros resolve through a process-wide
            // pointer, so clearing it after the reset would leave a window where a
            // write on any thread dereferences freed storage.
            Core::Diagnostics::setDefaultDiagnostics(nullptr);
            diagnostics->shutdown();
            diagnostics.reset();
        }
        return Core::success();
    }

    void shutdown() noexcept
    {
        if (auto status = shutdownFor(shutdownDeadline); !status)
        {
            // Destruction cannot return a retryable owner to the caller.
            std::terminate();
        }
    }

    [[nodiscard]] Audio::AudioEngine* audioEnginePtr() noexcept
    {
        return audioEngine.has_value() ? &(*audioEngine) : nullptr;
    }

    [[nodiscard]] Core::Status joinTasksFor(Core::Duration deadline) noexcept
    {
        if (taskSystem == nullptr || tasksJoined)
        {
            return Core::success();
        }
        Core::Status shutdownStatus = deadline > Core::Duration::zero()
            ? taskSystem->shutdownAndJoinFor(deadline)
            : Core::Status{Core::failure(Task::TaskErrorCode::WaitTimeout,
                                         "TaskSystem shutdown has no remaining time budget")};
        if (!shutdownStatus)
        {
            const Core::ErrorCode runtimeErrorCode =
                shutdownStatus.error().code == Task::TaskErrorCode::WaitTimeout
                    ? RuntimeErrorCode::ShutdownDeadlineExceeded
                    : RuntimeErrorCode::LifecycleInvariantViolation;
            const std::string_view diagnosticMessage =
                runtimeErrorCode == RuntimeErrorCode::ShutdownDeadlineExceeded
                    ? "ShutdownDeadlineExceeded: TaskSystem shutdown exceeded EngineConfig::shutdownDeadline"
                    : "LifecycleInvariantViolation: TaskSystem shutdown failed unexpectedly";
            if (diagnostics != nullptr)
            {
                TINA_LOG_TO(
                    diagnostics->channel(),
                    Core::Diagnostics::LogLevel::Error,
                    "runtime.lifecycle",
                    "{}",
                    diagnosticMessage);
            }
            auto error = std::move(shutdownStatus.error());
            error.code = runtimeErrorCode;
            return Core::failure(std::move(error));
        }
        tasksJoined = true;
        return Core::success();
    }
};

enum class LifecycleState : u8 {
    Ready,
    Starting,
    Running,
    Stopping,
    Stopped,
    Failed,
};

} // namespace

namespace Detail {

class EngineHostImplementation final {
  public:
    EngineHostImplementation(
        EngineConfig config, Core::FixedStepAccumulator fixedStepAccumulator,
        PlatformEventDispatcher platformEventDispatcher,
        std::unique_ptr<Runtime::Input::ActionMapper> actionMapper,
        std::unique_ptr<Runtime::Input::UIInputRouteProducer> uiInputRouteProducer,
        Runtime::Detail::PrimaryWindowUIDisplayCoordinator primaryWindowUIDisplay,
        Core::FrameArena frameArena,
        Render::RenderSceneBuilder renderSceneBuilder, EngineModules modules,
        std::optional<Integration::WindowSurfaceSnapshot> initialWindowSurface,
        PrimaryWindowUIContextFactory createPrimaryWindowUIContext = {},
        std::optional<Tina::Core::uintptr> primaryWin32Hwnd = {},
        std::unique_ptr<Render::ISubmissionCompletionLedger> submissionCompletionLedger = {})
        : m_config(std::move(config)), m_gameplayTimeScale(m_config.gameplayTimeScale),
          m_pointerCaptureMode(m_config.primaryWindow.pointerCapture),
          m_fixedStepAccumulator(std::move(fixedStepAccumulator)),
          m_platformEventDispatcher(std::move(platformEventDispatcher)), m_actionMapper(std::move(actionMapper)),
          m_uiInputRouteProducer(std::move(uiInputRouteProducer)), m_modules(std::move(modules)),
          m_primaryWindowUi(m_config.primaryWindowUICapacities, *std::pmr::get_default_resource(),
                            std::move(createPrimaryWindowUIContext)),
          m_primaryWindowUICapability(m_config.primaryWindowUICapacities.rootCapacity),
          m_primaryWindowUIDisplay(std::move(primaryWindowUIDisplay)),
          m_frameArena(std::move(frameArena)),
          m_renderSceneBuilder(std::move(renderSceneBuilder)), m_ownerThread(std::this_thread::get_id()),
          m_submissionCompletionLedger(submissionCompletionLedger != nullptr
                                           ? std::move(submissionCompletionLedger)
                                           : std::unique_ptr<Render::ISubmissionCompletionLedger>(
                                                  std::make_unique<Render::CpuSubmissionCompletionLedger>())),
          m_renderFramePacket(Render::RenderFramePacketConfig{
              .resourceCapacity = m_config.renderFrameResourceCapacity}),
          m_lastWindowSurface(std::move(initialWindowSurface))
#if defined(TINA_HAS_UI_UIA)
          ,
          m_primaryWin32Hwnd(primaryWin32Hwnd)
#endif
    {
#if !defined(TINA_HAS_UI_UIA)
        static_cast<void>(primaryWin32Hwnd);
#endif
    }

    ~EngineHostImplementation() noexcept
    {
        if (std::this_thread::get_id() != m_ownerThread)
        {
            std::terminate();
        }
        if (m_entryActive || m_lifecycleState == LifecycleState::Running || m_lifecycleState == LifecycleState::Starting ||
            m_lifecycleState == LifecycleState::Stopping)
        {
            // A running host still owns state/task callbacks and requires the
            // application reference for ordered teardown.
            std::terminate();
        }
        if (m_lifecycleState == LifecycleState::Ready)
        {
            m_lifecycleState = LifecycleState::Stopping;
            detachPrimaryWindowUia();
            m_primaryWindowUi.shutdown();
            m_platformEventDispatcher.shutdown();
            m_modules.shutdown();
            m_lifecycleState = LifecycleState::Stopped;
        } else
        {
            detachPrimaryWindowUia();
            m_primaryWindowUi.shutdown();
            m_platformEventDispatcher.shutdown();
            m_modules.shutdown();
        }
    }

    // A failed startup either rolls back fully or retains its owners in Stopping.
    [[nodiscard]] Core::Status startForExternalDriver(IGameApplication& gameApplication)
    {
        if (std::this_thread::get_id() != m_ownerThread)
        {
            return Core::failure(RuntimeErrorCode::WrongOwnerThread,
                                 "EngineHost::start must execute on the thread that created the host");
        }
        if (m_lifecycleState != LifecycleState::Ready)
        {
            return Core::failure(RuntimeErrorCode::EngineRunAlreadyStarted,
                                 "EngineHost::start may be called only once, and not after run()");
        }
        auto startup = guardRunBoundary(gameApplication, [&] { return startUnchecked(gameApplication); });
        if (!startup)
        {
            return Core::failure(std::move(startup.error()));
        }
        m_externallyDriven = true;
        return Core::success();
    }

    // nullopt continues the run; a failure can require an explicit stop() retry.
    [[nodiscard]] Core::Result<std::optional<RunExitReason>> tick(IGameApplication& gameApplication)
    {
        if (std::this_thread::get_id() != m_ownerThread)
        {
            return Core::failure(RuntimeErrorCode::WrongOwnerThread,
                                 "EngineHost::tick must execute on the thread that created the host");
        }
        if (!m_externallyDriven || m_lifecycleState != LifecycleState::Running)
        {
            return Core::failure(RuntimeErrorCode::EngineRunAlreadyStarted,
                                 "EngineHost::tick requires a successful start() and a run that has not ended");
        }
        if (m_gameApplication != &gameApplication)
        {
            return Core::failure(RuntimeErrorCode::WrongGameApplication,
                                 "EngineHost::tick requires the application passed to start");
        }
        auto outcome = guardRunBoundary(gameApplication, [&] {
            std::optional<Core::Result<RunExitReason>> frame = tickOnce(gameApplication);
            // Keep the two failure shapes distinct: a frame that simply continues is
            // success-with-no-exit, not an error.
            if (!frame.has_value())
            {
                return Core::Result<std::optional<RunExitReason>>{std::optional<RunExitReason>{}};
            }
            if (!*frame)
            {
                return Core::Result<std::optional<RunExitReason>>{
                    Core::failure(std::move(frame->error()))};
            }
            return Core::Result<std::optional<RunExitReason>>{std::optional<RunExitReason>{**frame}};
        });
        return outcome;
    }

    [[nodiscard]] Core::Status stopForExternalDriver(IGameApplication& gameApplication)
    {
        if (std::this_thread::get_id() != m_ownerThread)
        {
            return Core::failure(RuntimeErrorCode::WrongOwnerThread,
                                 "EngineHost::stop must execute on the thread that created the host");
        }
        if ((!m_externallyDriven || m_lifecycleState != LifecycleState::Running) &&
            m_lifecycleState != LifecycleState::Stopping)
        {
            return Core::failure(RuntimeErrorCode::EngineRunAlreadyStarted,
                                 "EngineHost::stop requires an external run or a pending shutdown");
        }
        if (m_gameApplication != &gameApplication)
        {
            return Core::failure(RuntimeErrorCode::WrongGameApplication,
                                 "EngineHost::stop requires the application passed to start");
        }
        return guardRunBoundary(gameApplication, [&]() -> Core::Status {
            beginStop(RunStopCause::ExplicitStop);
            return finishStop(gameApplication);
        });
    }

    [[nodiscard]] bool isStopping() const noexcept
    {
        return m_lifecycleState == LifecycleState::Stopping;
    }

    [[nodiscard]] Audio::AudioEngine* audioEngine() noexcept
    {
        if (std::this_thread::get_id() != m_ownerThread)
        {
            return nullptr;
        }
        return m_modules.audioEnginePtr();
    }

    [[nodiscard]] Core::Result<RunExitReason> run(IGameApplication& gameApplication)
    {
        if (std::this_thread::get_id() != m_ownerThread)
        {
            return Core::failure(RuntimeErrorCode::WrongOwnerThread,
                                 "EngineHost::run must execute on the thread that created the host");
        }
        if (m_lifecycleState != LifecycleState::Ready)
        {
            return Core::failure(RuntimeErrorCode::EngineRunAlreadyStarted, "EngineHost::run may be called only once");
        }

        return guardRunBoundary(gameApplication, [&] { return runUnchecked(gameApplication); });
    }

  private:
    // Every entry point that can reach game code shares one boundary: an exception must
    // become a Result and must not leave a half-torn-down host, whether the frame was
    // reached through run() or through an external tick().
    template <typename Body>
    [[nodiscard]] auto guardRunBoundary(IGameApplication& gameApplication, Body&& body)
        -> decltype(body())
    {
        using Outcome = decltype(body());
        if (m_entryActive)
        {
            return Outcome{Core::failure(RuntimeErrorCode::ReentrantLifecycleCall,
                                         "EngineHost lifecycle calls cannot reenter")};
        }
        m_entryActive = true;
        auto entryGuard = Core::makeScopeExit([this]() noexcept { m_entryActive = false; });
        try
        {
            return std::forward<Body>(body)();
        } catch (const std::bad_alloc&)
        {
            return Outcome{Core::failure(failUnexpectedRunException(
                gameApplication, boundaryException(Core::CoreErrorCode::OutOfMemory, "EngineHost::run")))};
        } catch (const std::exception& exception)
        {
            return Outcome{Core::failure(failUnexpectedRunException(
                gameApplication, boundaryException(RuntimeErrorCode::LifecycleInvariantViolation, "EngineHost::run",
                                                   safeExceptionDetail(exception))))};
        } catch (...)
        {
            return Outcome{Core::failure(failUnexpectedRunException(
                gameApplication, boundaryException(RuntimeErrorCode::LifecycleInvariantViolation, "EngineHost::run",
                                                   "non-standard exception")))};
        }
    }

    [[nodiscard]] Core::Result<std::unique_ptr<StateTaskScope>> createStateTaskScope()
    {
        if (m_modules.taskSystem == nullptr)
        {
            return Core::failure(RuntimeErrorCode::LifecycleInvariantViolation,
                                 "State task scope requires an initialized TaskSystem");
        }
        try
        {
            return std::make_unique<StateTaskScope>(*m_modules.taskSystem, m_ownerThread,
                StateTaskScope::DefaultCompletionCapacity, m_config.shutdownDeadline);
        } catch (const std::bad_alloc&)
        {
            return Core::failure(Core::CoreErrorCode::OutOfMemory,
                                 "State task scope allocation failed");
        } catch (...)
        {
            return Core::failure(Core::CoreErrorCode::Internal,
                                 "State task scope construction failed");
        }
    }

    // The startup transaction, up to and including committing the first game state.
    // Split from the frame loop so an external driver can start the host and then own
    // the frame cadence (ADR 0032 D3). Failure teardown is unchanged: every path here
    // still goes through failBeforeStartupCommit.
    [[nodiscard]] Core::Status startUnchecked(IGameApplication& gameApplication)
    {

        m_lifecycleState = LifecycleState::Starting;
        m_gameApplication = &gameApplication;
        GameStartupContext startupContext{m_config, m_platformEventDispatcher};
        auto initialStateResult =
            invokeResultBoundary("IGameApplication::createInitialState", RuntimeErrorCode::GameCallbackThrewException,
                                 [&] { return gameApplication.createInitialState(startupContext); });
        if (!initialStateResult)
        {
            return failBeforeStartupCommit(std::move(initialStateResult.error()));
        }

        auto& candidate = m_enteringState.state;
        candidate = std::move(*initialStateResult);
        if (candidate == nullptr)
        {
            return failBeforeStartupCommit(initialStateWasNull());
        }

        auto taskScopeResult = createStateTaskScope();
        if (!taskScopeResult)
        {
            candidate.reset();
            return failBeforeStartupCommit(std::move(taskScopeResult.error()));
        }
        auto& taskScope = m_enteringState.taskScope;
        taskScope = std::move(*taskScopeResult);
        auto failStartup = [this](Core::Error error) -> Core::Status {
            return failBeforeStartupCommit(std::move(error));
        };

        auto initialMetricsResult = invokeResultBoundary(
            "IPlatformBackend::initialPrimaryWindowMetrics", RuntimeErrorCode::LifecycleInvariantViolation,
            [&] { return m_modules.platform->initialPrimaryWindowMetrics(); });
        if (!initialMetricsResult)
        {
            return failStartup(std::move(initialMetricsResult.error()));
        }
        const std::optional<Platform::WindowMetricsSnapshot> initialMetrics = std::move(*initialMetricsResult);
        m_primaryWindowMetrics = initialMetrics;

        auto uiContextResult = m_primaryWindowUi.bindForStartup(initialMetrics);
        if (!uiContextResult)
        {
            auto error = std::move(uiContextResult.error());
            error.addContext("PrimaryWindowUIContextOwner::bindForStartup");
            return failStartup(std::move(error));
        }

        auto enterUIPhase = m_primaryWindowUICapability.beginGameStateEnterPhase(*uiContextResult);
        if (!enterUIPhase)
        {
            return failStartup(std::move(enterUIPhase.error()));
        }
        auto enterUIPhaseGuard = Core::makeScopeExit([this, epoch = *enterUIPhase]() noexcept {
            m_primaryWindowUICapability.abortPhase(epoch, Runtime::Detail::PrimaryWindowUIPhase::GameStateEnter);
        });

        GameStateEnterContext enterContext{m_config, *m_modules.renderDevice, m_platformEventDispatcher,
                                           m_primaryWindowUICapability, *enterUIPhase,
                                           m_modules.platform.get(), &m_pointerCaptureMode,
                                           taskScope.get(), m_primaryWindowMetrics};
        auto enterResult = invokeResultBoundary("IGameState::onEnter", RuntimeErrorCode::GameCallbackThrewException,
                                                [&] { return candidate->onEnter(enterContext); });
        Core::Status enterUIPhaseStatus = m_primaryWindowUICapability.finishPhase(
            *enterUIPhase, Runtime::Detail::PrimaryWindowUIPhase::GameStateEnter);
        if (!enterUIPhaseStatus)
        {
            auto error = std::move(enterUIPhaseStatus.error());
            error.addContext("IGameState::onEnter", "primary-window UI capability");
            return failStartup(std::move(error));
        }
        enterUIPhaseGuard.release();
        if (!enterResult)
        {
            return failStartup(std::move(enterResult.error()));
        }

        const GameStatePolicy initialPolicy = candidate->initialPolicy();
        if (Core::Status layoutStatus = m_primaryWindowUILayout.commitForStartup(*uiContextResult, initialMetrics, *m_modules.platform);
            !layoutStatus)
        {
            return failStartup(std::move(layoutStatus.error()));
        }
        if (Core::Status placementStatus =
                m_primaryWindowTextInputPlacement.publish(*uiContextResult, *m_modules.platform);
            !placementStatus)
        {
            return failStartup(std::move(placementStatus.error()));
        }
        if (Core::Status softKeyboardStatus =
                m_primaryWindowSoftKeyboard.publish(*uiContextResult, *m_modules.platform);
            !softKeyboardStatus)
        {
            return failStartup(std::move(softKeyboardStatus.error()));
        }
        if (auto uiaStatus = publishPrimaryWindowUia(*uiContextResult); !uiaStatus)
        {
            return failStartup(std::move(uiaStatus.error()));
        }
        if (Core::Status pushStatus =
                m_gameStateStack.pushCommitted(std::move(candidate), initialPolicy, std::move(taskScope));
            !pushStatus)
        {
            // pushCommitted is preflighted above, but keep startup rollback
            // ordering correct if the stack implementation ever rejects the
            // final insertion: cancel any moved scope before TaskSystem shutdown.
            m_gameStateStack.clear();
            return failBeforeStartupCommit(std::move(pushStatus.error()));
        }
        m_committedPolicy = initialPolicy;
        m_pendingCommands.clearAll();
        m_lifecycleState = LifecycleState::Running;
        m_shutdownApplicationPending = true;

        m_frameLoop = FrameLoopState{.previousFrameTime = m_modules.monotonicClock->now()};
        return Core::success();
    }

    [[nodiscard]] Core::Result<RunExitReason> runUnchecked(IGameApplication& gameApplication)
    {
        if (Core::Status startup = startUnchecked(gameApplication); !startup)
        {
            // startUnchecked already ran the failure teardown for its own stage.
            return Core::failure(std::move(startup.error()));
        }
        for (;;)
        {
            std::optional<Core::Result<RunExitReason>> outcome = tickOnce(gameApplication);
            if (outcome.has_value())
            {
                return std::move(*outcome);
            }
        }
    }

    // One frame. nullopt continues the run; a terminal result stops frame dispatch.
    // If shutdown times out, ownership remains in Stopping for an explicit retry.
    //
    // Split out of runUnchecked so the frame can be driven from outside the engine:
    // iOS delivers frames through a CADisplayLink callback rather than letting the
    // caller own a loop, and ADR 0032 D3 chose to make the driver external instead of
    // inverting that inside the iOS backend, which would have needed a second thread
    // plus a per-frame handoff and would have contradicted the poll-thread ==
    // render-thread contract it was meant to preserve.
    //
    // The carried state lives in m_frameLoop and is aliased below so the body reads as
    // the loop-local state it was: this extraction is deliberately byte-identical
    // otherwise, so the existing suites are a real regression net for it.
    [[nodiscard]] std::optional<Core::Result<RunExitReason>> tickOnce(IGameApplication& gameApplication)
    {
        Core::MonotonicTimePoint& previousFrameTime = m_frameLoop.previousFrameTime;
        u64& frameIndex = m_frameLoop.frameIndex;
        u64& simulationTick = m_frameLoop.simulationTick;
        std::optional<Platform::PlatformFrameId>& lastPlatformFrameId = m_frameLoop.lastPlatformFrameId;
        std::optional<u64>& lastPlatformSourceSequence = m_frameLoop.lastPlatformSourceSequence;
        {
            TINA_TRACE_ZONE("Runtime.Frame");
            auto pollResult =
                invokeResultBoundary("IPlatformBackend::pollFrame", RuntimeErrorCode::LifecycleInvariantViolation,
                                     [&] {
                                         TINA_TRACE_ZONE("Runtime.Platform.Poll");
                                         return m_modules.platform->pollFrame();
                                     });
            if (!pollResult)
            {
                return failAfterStartupCommit(gameApplication, std::move(pollResult.error()), frameIndex,
                                              simulationTick);
            }
            if (pollResult->isExitRequested())
            {
                return stopNormally(gameApplication, RunExitReason::PrimaryWindowRequestedClose,
                                    RunStopCause::PrimaryWindowRequestedClose);
            }

            const Platform::PlatformFrameView* platformFrame = pollResult->frame();
            if (platformFrame == nullptr)
            {
                return failAfterStartupCommit(gameApplication,
                                              Core::Error{RuntimeErrorCode::LifecycleInvariantViolation,
                                                          "Platform ContinueFrame did not contain a frame view"},
                                              frameIndex, simulationTick);
            }
            if (!platformFrame->id().hasValue() ||
                (lastPlatformFrameId.has_value() && platformFrame->id() <= *lastPlatformFrameId))
            {
                return failAfterStartupCommit(
                    gameApplication,
                    Core::Error{RuntimeErrorCode::LifecycleInvariantViolation,
                                "Platform frame identity must be non-zero and strictly increasing"},
                    frameIndex, simulationTick);
            }
            lastPlatformFrameId = platformFrame->id();
            if (auto batchStatus = validatePlatformBatchShape(*platformFrame, m_config.platformFrameCapacities);
                !batchStatus)
            {
                return failAfterStartupCommit(gameApplication, std::move(batchStatus.error()), frameIndex,
                                              simulationTick);
            }
            if (auto sequenceStatus = validatePlatformSourceSequence(*platformFrame, lastPlatformSourceSequence);
                !sequenceStatus)
            {
                auto error = std::move(sequenceStatus.error());
                error.addContext("EngineHost::run", "PlatformFrame sequence validation");
                return failAfterStartupCommit(gameApplication, std::move(error), frameIndex, simulationTick);
            }

            std::optional<Render::RenderSurfaceState> primaryWindowSurface;
            if (m_modules.windowSurfaceProvider != nullptr)
            {
                auto surfaceResult =
                    invokeResultBoundary("IPrimaryWindowSurfaceProvider::primaryWindowSurfaceSnapshot",
                                         RuntimeErrorCode::LifecycleInvariantViolation, [&] {
                                             return m_modules.windowSurfaceProvider->primaryWindowSurfaceSnapshot();
                                         });
                if (!surfaceResult)
                {
                    return failAfterStartupCommit(gameApplication, std::move(surfaceResult.error()), frameIndex,
                                                  simulationTick);
                }
                if (auto surfaceStatus =
                        validateWindowSurfaceSnapshotForFrame(*surfaceResult, *platformFrame, m_lastWindowSurface);
                    !surfaceStatus)
                {
                    auto error = std::move(surfaceStatus.error());
                    error.addContext("EngineHost::run", "WindowSurface snapshot validation");
                    return failAfterStartupCommit(gameApplication, std::move(error), frameIndex, simulationTick);
                }
                m_lastWindowSurface = *surfaceResult;
                primaryWindowSurface = toRenderSurfaceState(*surfaceResult);
            }

            const auto* primaryWindow = platformFrame->primaryWindow();
            m_primaryWindowMetrics = primaryWindow != nullptr
                ? std::optional<Platform::WindowMetricsSnapshot>{primaryWindow->metrics}
                : std::nullopt;

            const Core::MonotonicTimePoint currentFrameTime = m_modules.monotonicClock->now();
            if (currentFrameTime < previousFrameTime)
            {
                Core::Error error{RuntimeErrorCode::MonotonicClockMovedBackward, "The monotonic clock moved backward"};
                error.addContext("EngineHost::run", framePosition(frameIndex, simulationTick));
                return failAfterStartupCommit(gameApplication, std::move(error), frameIndex, simulationTick);
            }

            const Core::Duration realDelta = Core::durationBetween(previousFrameTime, currentFrameTime);
            // Seeded from EngineConfig, then owned by the top GameState through
            // TimeScaleSettings, so slow motion and pause are runtime decisions.
            auto framePlanResult = m_fixedStepAccumulator.advance(realDelta, m_gameplayTimeScale);
            if (!framePlanResult)
            {
                auto error = std::move(framePlanResult.error());
                error.addContext("FixedStepAccumulator::advance", framePosition(frameIndex, simulationTick));
                return failAfterStartupCommit(gameApplication, std::move(error), frameIndex, simulationTick);
            }
            previousFrameTime = currentFrameTime;

            const Core::FixedStepFramePlan& framePlan = *framePlanResult;
            FrameTiming frameTiming{
                .realDelta = framePlan.realDelta,
                .acceptedRealDelta = framePlan.acceptedRealDelta,
                .rejectedRealDelta = framePlan.rejectedRealDelta,
                .updateDelta = framePlan.updateDelta,
                .discardedSimulationDelta = framePlan.discardedSimulationDelta,
                .fixedDelta = framePlan.fixedDelta,
                .interpolation = framePlan.interpolation,
                .frameIndex = frameIndex,
                .completedSimulationTicks = simulationTick,
                .fixedStepCount = framePlan.stepCount,
            };

            {
                TINA_TRACE_ZONE("Runtime.Platform.DispatchEvents");
                if (auto eventStatus = m_platformEventDispatcher.dispatch(
                        platformFrame->platformEvents(), platformFrame->windows(), platformFrame->gamepads());
                    !eventStatus)
                {
                    auto error = std::move(eventStatus.error());
                    error.addContext("PlatformEventDispatcher::dispatch");
                    return failAfterStartupCommit(gameApplication, std::move(error), frameIndex, simulationTick);
                }
            }

            auto uiContextResult = m_primaryWindowUi.selectForFrame(*platformFrame);
            if (!uiContextResult)
            {
                auto error = std::move(uiContextResult.error());
                error.addContext("PrimaryWindowUIContextOwner::selectForFrame");
                return failAfterStartupCommit(gameApplication, std::move(error), frameIndex, simulationTick);
            }
            m_primaryWindowUIColorScheme.observe(platformFrame->platformEvents());

            Runtime::Input::TextEditShortcuts textShortcuts{};
            {
                TINA_TRACE_ZONE("Runtime.Input.RouteAndMap");
                // Resolved per frame rather than cached: the backend owns the
                // clipboard and is destroyed before the producer, so nothing here
                // may outlive the call.
                auto uiRouteResult = m_uiInputRouteProducer->produce(
                    *uiContextResult, *platformFrame,
                    m_modules.platform == nullptr ? nullptr : m_modules.platform->clipboard());
                if (!uiRouteResult)
                {
                    auto error = std::move(uiRouteResult.error());
                    error.addContext("UIInputRouteProducer::produce");
                    return failAfterStartupCommit(gameApplication, std::move(error), frameIndex, simulationTick);
                }
                textShortcuts = uiRouteResult->textShortcuts;
                if (auto mappingStatus = m_actionMapper->mapFrame(*platformFrame, uiRouteResult->consumption,
                                                                  uiRouteResult->claims, frameIndex, simulationTick,
                                                                  &m_lastPresentedCamera2D);
                    !mappingStatus)
                {
                    auto error = std::move(mappingStatus.error());
                    error.addContext("ActionMapper::mapFrame");
                    return failAfterStartupCommit(gameApplication, std::move(error), frameIndex, simulationTick);
                }
            }

            // State completions are owned by their state scope. Pump them on the
            // owner thread before fixed simulation so a callback can update the
            // state without racing a later phase; stale generations are dropped
            // by the scope itself.
            if (auto taskCompletionStatus = m_gameStateStack.pumpTaskCompletions();
                !taskCompletionStatus)
            {
                auto error = std::move(taskCompletionStatus.error());
                error.addContext("EngineHost::run", "GameState task completion pump");
                return failAfterStartupCommit(gameApplication, std::move(error), frameIndex, simulationTick);
            }

            for (u32 fixedStepIndex = 0; fixedStepIndex < framePlan.stepCount; ++fixedStepIndex)
            {
                if (simulationTick == (std::numeric_limits<u64>::max)())
                {
                    Core::Error error{Core::CoreErrorCode::CapacityExceeded,
                                      "The simulation tick counter is exhausted"};
                    error.addContext("EngineHost::run", framePosition(frameIndex, simulationTick));
                    return failAfterStartupCommit(gameApplication, std::move(error), frameIndex, simulationTick);
                }

                const FixedUpdateTiming fixedTiming{
                    .fixedDelta = framePlan.fixedDelta,
                    .simulationTickIndex = simulationTick,
                    .fixedStepIndexInFrame = fixedStepIndex,
                    .fixedStepCountInFrame = framePlan.stepCount,
                };
                auto simulationActionsResult = m_actionMapper->simulationActionsForTick(simulationTick);
                if (!simulationActionsResult)
                {
                    auto error = std::move(simulationActionsResult.error());
                    error.addContext("ActionMapper::simulationActionsForTick");
                    return failAfterStartupCommit(gameApplication, std::move(error), frameIndex, simulationTick);
                }
                const SimulationActionSnapshot& simulationActions = *simulationActionsResult;
                if (m_gameStateStack.empty())
                {
                    return failAfterStartupCommit(
                        gameApplication,
                        Core::Error{RuntimeErrorCode::LifecycleInvariantViolation, "GameStateStack is empty during fixedUpdate"},
                        frameIndex, simulationTick);
                }
                auto fixedDispatch = m_gameStateStack.forEachDispatch(
                    GameStateDispatchPhase::FixedUpdate,
                    [&](IGameState& state, const GameStatePolicy&, usize depthFromTop) -> Core::Status {
                        TINA_TRACE_ZONE("Runtime.GameState.FixedUpdate");
                        // ADR 0014: blocksGameplayInputBelow suppresses action state for layers below.
                        const SimulationActionSnapshot& actionsForState =
                            m_gameStateStack.gameplayInputBlockedForDepth(depthFromTop)
                                ? SimulationActionSnapshot::suppressed(simulationTick)
                                : simulationActions;
                        FixedUpdateContext fixedContext{frameTiming, fixedTiming, actionsForState,
                                                        m_modules.audioEnginePtr()};
                        return invokeResultBoundary("IGameState::fixedUpdate",
                                                    RuntimeErrorCode::GameCallbackThrewException,
                                                    [&] { return state.fixedUpdate(fixedContext); });
                    });
                if (!fixedDispatch)
                {
                    return failAfterStartupCommit(gameApplication, std::move(fixedDispatch.error()), frameIndex,
                                                  simulationTick);
                }
                if (auto completeStatus = m_actionMapper->completeSimulationTick(simulationTick); !completeStatus)
                {
                    auto error = std::move(completeStatus.error());
                    error.addContext("ActionMapper::completeSimulationTick");
                    return failAfterStartupCommit(gameApplication, std::move(error), frameIndex, simulationTick);
                }
                ++simulationTick;
            }
            frameTiming.completedSimulationTicks = simulationTick;

            bool exitAfterFrame = false;
            m_pendingCommands.clearAll();
            const FrameActionSnapshot frameActions = m_actionMapper->frameActions();
            if (m_gameStateStack.empty())
            {
                return failAfterStartupCommit(
                    gameApplication,
                    Core::Error{RuntimeErrorCode::LifecycleInvariantViolation, "GameStateStack is empty during updateFrame"},
                    frameIndex, simulationTick);
            }
            // Only the stack top may queue structural commands (ADR 0014).
            // blocksGameplayInputBelow: layers below see empty frame actions (no held/edge).
            // blocksUIUpdateBelow still only gates updateUI dispatch (not UI route this frame).
            const FrameActionSnapshot suppressedFrameActions =
                FrameActionSnapshot::suppressed(frameIndex);
            auto updateResult = m_gameStateStack.forEachDispatch(
                GameStateDispatchPhase::FrameUpdate,
                [&](IGameState& state, const GameStatePolicy&, usize depthFromTop) -> Core::Status {
                    TINA_TRACE_ZONE("Runtime.GameState.UpdateFrame");
                    const bool suppressGameplay =
                        m_gameStateStack.gameplayInputBlockedForDepth(depthFromTop);
                    const FrameActionSnapshot& actionsForState =
                        suppressGameplay ? suppressedFrameActions : frameActions;
                    // Top alone may queue push/pop/replace; below never gets pendingCommands.
                    // Display settings, like Action rebinding, are a top-state
                    // authority: a paused menu below the top must not retune the
                    // device out from under whatever is running above it.
                    FrameUpdateContext ctx{frameTiming, actionsForState, exitAfterFrame,
                                           depthFromTop == 0 ? &m_pendingCommands : nullptr,
                                           m_modules.audioEnginePtr(),
                                           depthFromTop == 0 ? m_actionMapper.get() : nullptr,
                                           depthFromTop == 0 ? m_modules.renderDevice.get()
                                                             : nullptr,
                                           depthFromTop == 0 ? &m_gameplayTimeScale : nullptr,
                                           depthFromTop == 0 ? m_modules.platform.get() : nullptr,
                                           depthFromTop == 0 ? &m_pointerCaptureMode : nullptr,
                                           m_gameStateStack.taskScopeForDepth(depthFromTop), m_primaryWindowMetrics};
                    return invokeResultBoundary("IGameState::updateFrame",
                                                RuntimeErrorCode::GameCallbackThrewException,
                                                [&] { return state.updateFrame(ctx); });
                });
            if (!updateResult)
            {
                m_pendingCommands.clearAll();
                return failAfterStartupCommit(gameApplication, std::move(updateResult.error()), frameIndex,
                                              simulationTick);
            }

            // State Transition Commit (ADR 0014): after Frame Update, before extractRenderScene.
            auto transitionResult = commitPendingGameStateCommands(*uiContextResult);
            if (!transitionResult)
            {
                m_pendingCommands.clearAll();
                return failAfterStartupCommit(gameApplication, std::move(transitionResult.error()), frameIndex,
                                              simulationTick);
            }
            if (transitionResult->kind == GameStateCommitKind::EnterFailed)
            {
                // A candidate enter failure is an explicit transaction outcome:
                // the candidate was discarded, the previous stack remains live,
                // and the frame continues.  It must not be confused with the
                // no-command case.
                if (m_modules.diagnostics != nullptr && transitionResult->error.has_value())
                {
                    const Core::Error& error = *transitionResult->error;
                    TINA_LOG_TO(
                        m_modules.diagnostics->channel(),
                        Core::Diagnostics::LogLevel::Error,
                        "runtime.lifecycle",
                        "GameStateEnterFailed command={} structuralSequence={} policySequence={} "
                        "errorDomain={} errorValue={} message={}",
                        static_cast<unsigned>(transitionResult->command),
                        static_cast<unsigned long long>(transitionResult->structuralSequence),
                        static_cast<unsigned long long>(transitionResult->policySequence),
                        static_cast<unsigned>(error.code.domain),
                        static_cast<unsigned>(error.code.value),
                        error.message);
                }
                m_pendingCommands.clearAll();
            }
            else if (transitionResult->kind == GameStateCommitKind::Applied)
            {
                // Pop emptied the stack: finish the current frame phases only if a state remains.
                // Empty stack means normal exit after this frame's render is skipped.
                if (m_gameStateStack.empty())
                {
                    m_pendingCommands.clearAll();
                    // The two enums are deliberately parallel: RunExitReason tells
                    // run()'s caller why the loop ended, RunStopCause tells the game.
                    // This site reported the reason correctly but told the game
                    // "GameRequestedExitAfterCurrentFrame", so a game that persists
                    // differently for "the player popped the last state" could not
                    // tell the two apart from inside onShutdown -- and
                    // RunStopCause::GameStateStackBecameEmpty existed but was never
                    // delivered anywhere.
                    return stopNormally(gameApplication, RunExitReason::GameStateStackBecameEmpty,
                                        RunStopCause::GameStateStackBecameEmpty);
                }
            }
            m_pendingCommands.clearAll();

            if (m_gameStateStack.empty())
            {
                return failAfterStartupCommit(
                    gameApplication,
                    Core::Error{RuntimeErrorCode::LifecycleInvariantViolation, "GameStateStack empty after transition commit"},
                    frameIndex, simulationTick);
            }

            // Drain audio completions after gameplay may have enqueued Play/Stop.
            if (Audio::AudioEngine* audio = m_modules.audioEnginePtr(); audio != nullptr)
            {
                auto audioPump =
                    invokeResultBoundary("AudioEngine::pumpCompletions", RuntimeErrorCode::LifecycleInvariantViolation,
                                         [&] {
                                             TINA_TRACE_ZONE("Runtime.Audio.PumpCompletions");
                                             return audio->pumpCompletions(/*budget=*/0);
                                         });
                if (!audioPump)
                {
                    return failAfterStartupCommit(gameApplication, std::move(audioPump.error()), frameIndex,
                                                  simulationTick);
                }
            }

            // Open the owning packet before any frame extraction. Every later phase may
            // register frame-local resources and is covered by the same rollback guard.
            if (auto packetBegin = m_renderFramePacket.beginFrame(frameIndex); !packetBegin)
            {
                return failAfterStartupCommit(gameApplication, std::move(packetBegin.error()), frameIndex,
                                              simulationTick);
            }
            auto packetRollback = Core::makeScopeExit([this]() noexcept {
                abandonRenderFramePacketOrTerminate();
            });

            auto renderSceneBeginStatus =
                m_renderSceneBuilder.beginFrame(renderSceneFrameParameters(*platformFrame));
            if (!renderSceneBeginStatus)
            {
                return failAfterStartupCommit(gameApplication, std::move(renderSceneBeginStatus.error()), frameIndex,
                                              simulationTick);
            }
            m_frameArena.reset();
            auto renderSceneRollback = Core::makeScopeExit([this]() noexcept { m_renderSceneBuilder.rollback(); });
            Render::RenderSceneWriter renderSceneWriter = m_renderSceneBuilder.writer();
            std::optional<Render::PrimaryPostProcessSettings> postProcessSettings;
            RenderSceneExtractionContext extractionContext{
                frameTiming, renderSceneWriter, m_renderFramePacket.resourceSink(), postProcessSettings,
                m_primaryWindowMetrics};
            auto extractionResult = m_gameStateStack.forEachDispatch(
                GameStateDispatchPhase::RenderExtract,
                [&](IGameState& state, const GameStatePolicy&, usize) -> Core::Status {
                    TINA_TRACE_ZONE("Runtime.GameState.ExtractRenderScene");
                    return invokeResultBoundary("IGameState::extractRenderScene",
                                                RuntimeErrorCode::GameCallbackThrewException,
                                                [&] { return state.extractRenderScene(extractionContext); });
                });
            if (!extractionResult)
            {
                return failAfterStartupCommit(gameApplication, std::move(extractionResult.error()), frameIndex,
                                              simulationTick);
            }
            auto renderSceneResult = m_renderSceneBuilder.commit();
            if (!renderSceneResult)
            {
                return failAfterStartupCommit(gameApplication, std::move(renderSceneResult.error()), frameIndex,
                                              simulationTick);
            }
            renderSceneRollback.release();

            auto updateUIPhase = m_primaryWindowUICapability.beginUIUpdatePhase(*uiContextResult, textShortcuts);
            if (!updateUIPhase)
            {
                return failAfterStartupCommit(gameApplication, std::move(updateUIPhase.error()), frameIndex,
                                              simulationTick);
            }
            auto updateUIPhaseGuard = Core::makeScopeExit([this, epoch = *updateUIPhase]() noexcept {
                m_primaryWindowUICapability.abortPhase(epoch, Runtime::Detail::PrimaryWindowUIPhase::UIUpdate);
            });
            if (Core::Status colorSchemeStatus =
                    m_primaryWindowUIColorScheme.apply(*uiContextResult);
                !colorSchemeStatus)
            {
                auto error = std::move(colorSchemeStatus.error());
                error.addContext("EngineHost::run", "primary-window system color scheme");
                return failAfterStartupCommit(gameApplication, std::move(error), frameIndex,
                                              simulationTick);
            }
            UIUpdateContext uiContext{frameTiming, m_primaryWindowUICapability, *updateUIPhase,
                                      m_primaryWindowMetrics};
            auto uiResult = m_gameStateStack.forEachDispatch(
                GameStateDispatchPhase::UIUpdate,
                [&](IGameState& state, const GameStatePolicy&, usize) -> Core::Status {
                    TINA_TRACE_ZONE("Runtime.GameState.UpdateUI");
                    return invokeResultBoundary("IGameState::updateUI", RuntimeErrorCode::GameCallbackThrewException,
                                                [&] { return state.updateUI(uiContext); });
                });
            Core::Status updateUIPhaseStatus = m_primaryWindowUICapability.finishPhase(
                *updateUIPhase, Runtime::Detail::PrimaryWindowUIPhase::UIUpdate);
            if (!updateUIPhaseStatus)
            {
                auto error = std::move(updateUIPhaseStatus.error());
                error.addContext("IGameState::updateUI", "primary-window UI capability");
                return failAfterStartupCommit(gameApplication, std::move(error), frameIndex, simulationTick);
            }
            updateUIPhaseGuard.release();
            if (!uiResult)
            {
                return failAfterStartupCommit(gameApplication, std::move(uiResult.error()), frameIndex, simulationTick);
            }

            {
                TINA_TRACE_ZONE("Runtime.UI.CommitLayout");
                if (auto layoutStatus = m_primaryWindowUILayout.commitForFrame(*uiContextResult, *platformFrame, *m_modules.platform);
                    !layoutStatus)
                {
                    return failAfterStartupCommit(gameApplication, std::move(layoutStatus.error()), frameIndex,
                                                  simulationTick);
                }
            }
            if (Core::Status placementStatus =
                    m_primaryWindowTextInputPlacement.publish(*uiContextResult, *m_modules.platform);
                !placementStatus)
            {
                return failAfterStartupCommit(gameApplication, std::move(placementStatus.error()), frameIndex,
                                              simulationTick);
            }
            if (Core::Status softKeyboardStatus =
                    m_primaryWindowSoftKeyboard.publish(*uiContextResult, *m_modules.platform);
                !softKeyboardStatus)
            {
                return failAfterStartupCommit(gameApplication, std::move(softKeyboardStatus.error()), frameIndex,
                                              simulationTick);
            }
            if (auto uiaStatus = publishPrimaryWindowUia(*uiContextResult); !uiaStatus)
            {
                return failAfterStartupCommit(gameApplication, std::move(uiaStatus.error()), frameIndex,
                                              simulationTick);
            }

            Render::UIDisplayListView primaryWindowUIDisplayList{};
            {
                TINA_TRACE_ZONE("Runtime.UI.BuildDisplayList");
                auto uiDisplayResult = m_primaryWindowUIDisplay.buildForFrame(
                    *uiContextResult, *platformFrame, primaryWindowSurface,
                    m_primaryWindowUICapability, m_renderFramePacket.resourceSink());
                if (!uiDisplayResult)
                {
                    return failAfterStartupCommit(gameApplication, std::move(uiDisplayResult.error()), frameIndex,
                                                  simulationTick);
                }
                primaryWindowUIDisplayList = uiDisplayResult->displayList;
            }

            std::optional<Render::UIGlyphAtlasPageView> glyphAtlasPage;
            if (*uiContextResult != nullptr)
            {
                UI::UIContext& uiContext = **uiContextResult;
                const auto pixels = uiContext.publication().glyphAtlasPixels();
                if (!pixels.empty() && uiContext.publication().glyphAtlasWidth() > 0
                    && uiContext.publication().glyphAtlasHeight() > 0)
                {
                    glyphAtlasPage = Render::UIGlyphAtlasPageView{
                        .width = uiContext.publication().glyphAtlasWidth(),
                        .height = uiContext.publication().glyphAtlasHeight(),
                        .pixels = pixels,
                        .pageRevision = uiContext.publication().glyphAtlasPageRevision(),
                    };
                }
            }

            // Surface pin: keep surface snapshot facts alive for this submission epoch.
            if (primaryWindowSurface.has_value())
            {
                struct SurfacePinCookie final {
                    u64 surfaceRevision = 0;
                    bool released = false;
                };
                // Cookie is owned by the pin release callback lifetime for this frame only.
                // Static thread-local last-revision probe for failure-injection tests.
                static thread_local u64 s_lastReleasedSurfaceRevision = 0;
                auto* cookie = new SurfacePinCookie{
                    .surfaceRevision = primaryWindowSurface->surfaceRevision,
                    .released = false,
                };
                Render::FramePin surfacePin{
                    Render::FramePinKind::Surface,
                    primaryWindowSurface->surfaceRevision,
                    cookie,
                    [](void* userData) noexcept {
                        auto* pinCookie = static_cast<SurfacePinCookie*>(userData);
                        if (pinCookie != nullptr && !pinCookie->released)
                        {
                            s_lastReleasedSurfaceRevision = pinCookie->surfaceRevision;
                            pinCookie->released = true;
                        }
                        delete pinCookie;
                    },
                };
                if (auto pinStatus =
                        m_renderFramePacket.add(Render::FramePinKind::Surface, std::move(surfacePin));
                    !pinStatus)
                {
                    return failAfterStartupCommit(gameApplication, std::move(pinStatus.error()), frameIndex,
                                                  simulationTick);
                }
                (void)s_lastReleasedSurfaceRevision;
            }

            // Glyph atlas pin: UI owner payload must remain valid through sync submit.
            if (glyphAtlasPage.has_value() && !glyphAtlasPage->pixels.empty())
            {
                struct AtlasPinCookie final {
                    u32 width = 0;
                    u32 height = 0;
                    bool released = false;
                };
                auto* cookie = new AtlasPinCookie{
                    .width = glyphAtlasPage->width,
                    .height = glyphAtlasPage->height,
                    .released = false,
                };
                Render::FramePin atlasPin{
                    Render::FramePinKind::GlyphAtlas,
                    (static_cast<u64>(glyphAtlasPage->width) << 32) | glyphAtlasPage->height,
                    cookie,
                    [](void* userData) noexcept {
                        auto* pinCookie = static_cast<AtlasPinCookie*>(userData);
                        if (pinCookie != nullptr)
                        {
                            pinCookie->released = true;
                        }
                        delete pinCookie;
                    },
                };
                if (auto pinStatus =
                        m_renderFramePacket.add(Render::FramePinKind::GlyphAtlas, std::move(atlasPin));
                    !pinStatus)
                {
                    return failAfterStartupCommit(gameApplication, std::move(pinStatus.error()), frameIndex,
                                                  simulationTick);
                }
            }

            auto postProcess = m_primaryPostProcess.prepare(
                *m_modules.renderDevice, primaryWindowSurface,
                postProcessSettings.value_or(Render::PrimaryPostProcessSettings{}),
                m_renderFramePacket.resourceTableView());
            if (!postProcess)
            {
                return failAfterStartupCommit(gameApplication, std::move(postProcess.error()), frameIndex,
                                              simulationTick);
            }
            const Render::RenderFrame renderFrame{
                .frameIndex = frameIndex,
                .interpolation = frameTiming.interpolation,
                .primaryWindowSurface = primaryWindowSurface,
                .resources = m_renderFramePacket.resourceTableView(),
                .primaryWindowUIDisplayList = primaryWindowUIDisplayList,
                .primaryWindowUIGlyphAtlas = glyphAtlasPage,
                .primaryWorldScene = *renderSceneResult,
                .postProcess = *postProcess,
            };
            auto submitResult =
                invokeResultBoundary("IRenderDevice::submitFrame", RuntimeErrorCode::LifecycleInvariantViolation,
                                     [&] {
                                         TINA_TRACE_ZONE("Runtime.Render.Submit");
                                         return m_modules.renderDevice->submitFrame(renderFrame);
                                     });
            if (!submitResult)
            {
                return failAfterStartupCommit(gameApplication, std::move(submitResult.error()), frameIndex,
                                              simulationTick);
            }

            const bool surfaceSuspended =
                primaryWindowSurface.has_value() &&
                primaryWindowSurface->availability == Render::RenderSurfaceAvailability::Suspended;
            if (submitResult->requiresPresent() == surfaceSuspended)
            {
                Core::Error error{RuntimeErrorCode::LifecycleInvariantViolation,
                                  "Render submission outcome contradicts the current WindowSurface state"};
                error.addContext("EngineHost::run", framePosition(frameIndex, simulationTick));
                return failAfterStartupCommit(gameApplication, std::move(error), frameIndex, simulationTick);
            }

            if (submitResult->requiresPresent())
            {
                auto& ledger = *m_submissionCompletionLedger;
                auto ticketResult = ledger.beginSubmitted(submitResult->submissionIndex);
                if (!ticketResult)
                {
                    return failAfterStartupCommit(gameApplication, std::move(ticketResult.error()), frameIndex,
                                                  simulationTick);
                }
                if (auto attachStatus =
                        m_renderFramePacket.attachSubmission(ledger, std::move(*ticketResult));
                    !attachStatus)
                {
                    (void)ledger.abandon(*ticketResult);
                    return failAfterStartupCommit(gameApplication, std::move(attachStatus.error()), frameIndex,
                                                  simulationTick);
                }

                auto presentResult =
                    invokeResultBoundary("IRenderDevice::present", RuntimeErrorCode::LifecycleInvariantViolation,
                                         [&] {
                                             TINA_TRACE_ZONE("Runtime.Render.Present");
                                             return m_modules.renderDevice->present();
                                         });
                if (!presentResult)
                {
                    return failAfterStartupCommit(gameApplication, std::move(presentResult.error()), frameIndex,
                                                  simulationTick);
                }

                // submitFrame() synchronously consumes every borrowed view. Once present()
                // returns, Host can close the CPU submission ticket and release frame pins.
                // GPU resource retirement remains backend-owned and is not represented here.
                if (auto completeStatus = m_renderFramePacket.complete(); !completeStatus)
                {
                    return failAfterStartupCommit(gameApplication, std::move(completeStatus.error()),
                                                  frameIndex, simulationTick);
                }
                packetRollback.release();
                // Latch the presented Camera2D for next-frame world pointer picks.
                // Extraction-only camera moves do not update the latch until present.
                const u64 surfaceRevision =
                    primaryWindowSurface.has_value() ? primaryWindowSurface->surfaceRevision : 0;
                m_lastPresentedCamera2D.notePresented(*renderSceneResult, surfaceRevision);
            }
            else
            {
                // Suspended / skipped: no submission ticket; still release pins.
                if (auto completeStatus = m_renderFramePacket.completeSkipped(); !completeStatus)
                {
                    return failAfterStartupCommit(gameApplication, std::move(completeStatus.error()), frameIndex,
                                                  simulationTick);
                }
                packetRollback.release();
            }

            if (frameIndex == (std::numeric_limits<u64>::max)())
            {
                Core::Error error{Core::CoreErrorCode::CapacityExceeded, "The render frame counter is exhausted"};
                error.addContext("EngineHost::run", framePosition(frameIndex, simulationTick));
                return failAfterStartupCommit(gameApplication, std::move(error), frameIndex, simulationTick);
            }
            ++frameIndex;

            if (exitAfterFrame)
            {
                return stopNormally(gameApplication, RunExitReason::GameRequestedExitAfterCurrentFrame,
                                    RunStopCause::GameRequestedExitAfterCurrentFrame);
            }
        }
        // The frame completed and the run continues.
        return std::nullopt;
    }

    // Returns the bare Error so guardRunBoundary can put it into whichever Result the
    // guarded body returns: run() yields RunExitReason, tick() yields optional<...>,
    // start() yields void, and all three must report the same teardown.
    [[nodiscard]] Core::Error failUnexpectedRunException(IGameApplication& gameApplication, Core::Error error)
    {
        beginStop(RunStopCause::RuntimeFailure, std::move(error));
        if (auto status = finishStop(gameApplication); !status)
        {
            return std::move(status.error());
        }
        return std::move(*m_stopFailure);
    }

    // Returns Status rather than Result<RunExitReason> because a startup rollback never
    // produces an exit reason, and startUnchecked's callers want the plain failure.
    [[nodiscard]] Core::Status failBeforeStartupCommit(Core::Error error)
    {
        error.addContext("EngineHost::run", "startup transaction was rolled back");
        beginStop(RunStopCause::RuntimeFailure, std::move(error));
        if (auto status = finishStop(*m_gameApplication); !status)
        {
            return status;
        }
        return Core::failure(std::move(*m_stopFailure));
    }

    [[nodiscard]] Core::Result<RunExitReason>
    failAfterStartupCommit(IGameApplication& gameApplication, Core::Error error, u64 frameIndex, u64 simulationTick)
    {
        error.addContext("EngineHost::run", framePosition(frameIndex, simulationTick));
        beginStop(RunStopCause::RuntimeFailure, std::move(error));
        if (auto status = finishStop(gameApplication); !status)
        {
            return Core::failure(std::move(status.error()));
        }
        return Core::failure(std::move(*m_stopFailure));
    }

    [[nodiscard]] Core::Result<RunExitReason> stopNormally(IGameApplication& gameApplication, RunExitReason exitReason,
                                                           RunStopCause stopCause)
    {
        beginStop(stopCause);
        if (auto status = finishStop(gameApplication); !status)
        {
            return Core::failure(std::move(status.error()));
        }
        return exitReason;
    }

    void abandonRenderFramePacketOrTerminate() noexcept
    {
        if (auto status = m_renderFramePacket.abandon(); !status)
        {
            if (m_modules.diagnostics != nullptr)
            {
                TINA_LOG_TO(
                    m_modules.diagnostics->channel(),
                    Core::Diagnostics::LogLevel::Error,
                    "runtime.lifecycle",
                    "FramePacketAbandonFailed: refusing State teardown with live frame ownership");
            }
            std::terminate();
        }
    }

    void beginStop(RunStopCause cause, std::optional<Core::Error> failure = {}) noexcept
    {
        if (m_lifecycleState == LifecycleState::Stopping)
        {
            if (failure && !m_stopFailure)
            {
                m_stopFailure = std::move(failure);
                m_stopCause = RunStopCause::RuntimeFailure;
            }
            return;
        }
        m_stopCause = cause;
        m_stopFailure = std::move(failure);
        m_lifecycleState = LifecycleState::Stopping;
    }

    [[nodiscard]] Core::Status finishStop(IGameApplication& gameApplication)
    {
        const auto started = Core::MonotonicNativeClock::now();
        const auto remaining = [&] {
            return (std::max)(Core::Duration::zero(), m_config.shutdownDeadline -
                Core::Duration{Core::MonotonicNativeClock::now() - started});
        };
        m_pendingCommands.clearAll();
        abandonRenderFramePacketOrTerminate();

        // Cancel every generation before waiting, including an uncommitted enter.
        if (m_enteringState.taskScope)
        {
            if (auto status = m_enteringState.taskScope->requestCancellation(); !status) { return status; }
        }
        for (usize depth = 0; depth < m_gameStateStack.size(); ++depth)
        {
            if (auto* scope = m_gameStateStack.taskScopeForDepth(depth))
            {
                if (auto status = scope->requestCancellation(); !status) { return status; }
            }
        }
        const auto joinScope = [&](StateTaskScope* scope) -> Core::Status {
            if (scope == nullptr) { return Core::success(); }
            auto status = scope->cancelAndJoinFor(remaining());
            if (!status && status.error().code == Task::TaskErrorCode::WaitTimeout)
            {
                status.error().code = RuntimeErrorCode::ShutdownDeadlineExceeded;
                status.error().addContext("EngineHost::stop", "State owner retained; retry stop()");
            }
            return status;
        };
        if (auto status = joinScope(m_enteringState.taskScope.get()); !status) { return status; }
        for (usize depth = 0; depth < m_gameStateStack.size(); ++depth)
        {
            if (auto status = joinScope(m_gameStateStack.taskScopeForDepth(depth)); !status) { return status; }
        }
        if (auto status = m_modules.joinTasksFor(remaining()); !status) { return status; }
        if (auto status = m_primaryPostProcess.shutdown(*m_modules.renderDevice); !status) { return status; }

        // No worker can reference a State or backend beyond this point.
        m_enteringState.state.reset();
        m_enteringState.taskScope.reset();
        const Core::Error* runtimeFailure = m_stopFailure ? &*m_stopFailure : nullptr;
        while (!m_gameStateStack.empty())
        {
            GameStateStackEntry entry = m_gameStateStack.popCommittedEntry();
            if (entry.state != nullptr)
            {
                GameStateExitContext exitContext{m_stopCause, runtimeFailure, *m_modules.renderDevice};
                entry.state->onExit(exitContext);
            }
        }

        if (m_shutdownApplicationPending)
        {
            m_shutdownApplicationPending = false;
            GameShutdownContext shutdownContext{m_stopCause, runtimeFailure};
            gameApplication.onShutdown(shutdownContext);
        }
        detachPrimaryWindowUia();
        m_primaryWindowUi.shutdown();
        m_platformEventDispatcher.shutdown();
        if (auto status = m_modules.shutdownFor(remaining()); !status) { return status; }
        m_gameApplication = nullptr;
        m_externallyDriven = false;
        m_lifecycleState = m_stopFailure ? LifecycleState::Failed : LifecycleState::Stopped;
        return Core::success();
    }

    enum class GameStateCommitKind : u8 {
        NoCommand = 0,
        PolicyOnly = 1,
        Applied = 2,
        EnterFailed = 3,
    };

    struct GameStateCommitOutcome final {
        GameStateCommitKind kind = GameStateCommitKind::NoCommand;
        GameStateStructuralCommandKind command = GameStateStructuralCommandKind::None;
        u64 structuralSequence = 0;
        u64 policySequence = 0;
        std::optional<Core::Error> error{};
    };

    // Commits at most one structural command and reports its exact outcome.
    // Enter failure discards only the candidate and leaves the current stack
    // untouched; callers can therefore distinguish it from no work.
    [[nodiscard]] Core::Result<GameStateCommitOutcome>
    commitPendingGameStateCommands(UI::UIContext* uiContext)
    {
        TINA_TRACE_ZONE("Runtime.GameState.CommitCommands");
        const u64 structuralSequence = m_pendingCommands.structuralSequence;
        const u64 policySequence = m_pendingCommands.policySequence;
        const bool policyChanged = m_pendingCommands.policyChangeRequested;
        const GameStatePolicy requestedPolicy = m_pendingCommands.requestedPolicy;

        if (!m_pendingCommands.hasStructural())
        {
            if (policyChanged)
            {
                if (m_gameStateStack.empty())
                {
                    return Core::failure(RuntimeErrorCode::GameStateCommandRejected,
                                         "policy change requires a committed top GameState");
                }
                // Policy-only commits have no fallible work. Publish the new
                // policy and clear the pending slot as one owner-thread step.
                m_gameStateStack.setTopPolicy(requestedPolicy);
                m_committedPolicy = requestedPolicy;
                m_pendingCommands.clearPolicy();
            }
            return GameStateCommitOutcome{
                .kind = policyChanged ? GameStateCommitKind::PolicyOnly : GameStateCommitKind::NoCommand,
                .command = GameStateStructuralCommandKind::None,
                .structuralSequence = structuralSequence,
                .policySequence = policySequence,
            };
        }

        const GameStateStructuralCommandKind kind = m_pendingCommands.structural;
        if (policyChanged && (kind == GameStateStructuralCommandKind::Pop ||
                              kind == GameStateStructuralCommandKind::Replace))
        {
            // The public request methods reject this combination. Keep the
            // commit boundary defensive as pending commands can also be built
            // by runtime-owned integrations.
            return Core::failure(RuntimeErrorCode::GameStateCommandRejected,
                                 "a policy change cannot accompany Pop or Replace");
        }
        auto& candidate = m_enteringState.state;
        candidate = std::move(m_pendingCommands.candidate);
        m_pendingCommands.clearStructural();

        if (kind == GameStateStructuralCommandKind::Pop)
        {
            if (m_gameStateStack.empty())
            {
                return Core::failure(RuntimeErrorCode::GameStateCommandRejected, "GameStateStack is already empty");
            }
            if (auto* scope = m_gameStateStack.taskScopeForDepth(0); scope != nullptr)
            {
                if (auto status = scope->cancelAndJoinFor(m_config.shutdownDeadline); !status)
                {
                    return Core::failure(std::move(status.error()));
                }
            }
            GameStateStackEntry leaving = m_gameStateStack.popCommittedEntry();
            if (leaving.state != nullptr)
            {
                GameStateExitContext exitContext{RunStopCause::GameRequestedExitAfterCurrentFrame, nullptr,
                                                 *m_modules.renderDevice};
                leaving.state->onExit(exitContext);
            }
            if (!m_gameStateStack.empty())
            {
                m_committedPolicy = m_gameStateStack.topPolicy();
            }
            else
            {
                m_committedPolicy = {};
            }
            return GameStateCommitOutcome{
                .kind = GameStateCommitKind::Applied,
                .command = kind,
                .structuralSequence = structuralSequence,
                .policySequence = policySequence,
            };
        }

        if (kind == GameStateStructuralCommandKind::Push || kind == GameStateStructuralCommandKind::Replace)
        {
            if (candidate == nullptr)
            {
                return Core::failure(RuntimeErrorCode::InitialGameStateWasNull, "transition candidate is null");
            }
            if (kind == GameStateStructuralCommandKind::Push && m_gameStateStack.full())
            {
                return Core::failure(RuntimeErrorCode::GameStateStackCapacityExceeded,
                                     "GameStateStack cannot push beyond MaxStackDepth");
            }
            if (kind == GameStateStructuralCommandKind::Push && policyChanged &&
                m_gameStateStack.empty())
            {
                return Core::failure(RuntimeErrorCode::GameStateCommandRejected,
                                     "a push policy change requires an existing state to retune");
            }
            if (kind == GameStateStructuralCommandKind::Replace && m_gameStateStack.empty())
            {
                return Core::failure(RuntimeErrorCode::GameStateCommandRejected,
                                     "GameStateStack replace requires a current state");
            }

            auto taskScopeResult = createStateTaskScope();
            if (!taskScopeResult)
            {
                return Core::failure(std::move(taskScopeResult.error()));
            }
            auto& taskScope = m_enteringState.taskScope;
            taskScope = std::move(*taskScopeResult);

            auto enterUIPhase = m_primaryWindowUICapability.beginGameStateEnterPhase(uiContext);
            if (!enterUIPhase)
            {
                return Core::failure(std::move(enterUIPhase.error()));
            }
            auto enterUIPhaseGuard = Core::makeScopeExit([this, epoch = *enterUIPhase]() noexcept {
                m_primaryWindowUICapability.abortPhase(epoch, Runtime::Detail::PrimaryWindowUIPhase::GameStateEnter);
            });
            const auto previousCapture = m_pointerCaptureMode;
            GameStateEnterContext enterContext{m_config, *m_modules.renderDevice, m_platformEventDispatcher,
                                               m_primaryWindowUICapability, *enterUIPhase,
                                               m_modules.platform.get(), &m_pointerCaptureMode,
                                               taskScope.get(), m_primaryWindowMetrics};
            auto enterResult = invokeResultBoundary("IGameState::onEnter", RuntimeErrorCode::GameCallbackThrewException,
                                                    [&] { return candidate->onEnter(enterContext); });
            Core::Status enterUIPhaseStatus = m_primaryWindowUICapability.finishPhase(
                *enterUIPhase, Runtime::Detail::PrimaryWindowUIPhase::GameStateEnter);
            if ((!enterResult || !enterUIPhaseStatus) && m_pointerCaptureMode != previousCapture)
            {
                // A rejected candidate gets no onExit. Restore its platform side effect here.
                if (auto restored = m_modules.platform->setPointerCaptureMode(previousCapture); !restored)
                {
                    auto error = std::move(restored.error());
                    error.addContext("IGameState::onEnter", "pointer capture rollback");
                    return Core::failure(std::move(error));
                }
                m_pointerCaptureMode = previousCapture;
            }
            if (!enterUIPhaseStatus)
            {
                // Capability failure is a runtime fault; discard candidate without onExit.
                auto error = std::move(enterUIPhaseStatus.error());
                error.addContext("IGameState::onEnter", "primary-window UI capability");
                return Core::failure(std::move(error));
            }
            enterUIPhaseGuard.release();
            if (!enterResult)
            {
                // ADR 0014: enter failure rolls back candidate only (no onExit), keep stack.
                //
                // The rollback is right, but the error used to be destroyed unread.
                // This function returns false both here and for "no structural
                // command was pending", so the caller cannot tell a dropped push
                // from nothing to do -- and from the outside a failed push is an
                // unresponsive button with no log line, while the diagnosed cause
                // existed one line earlier. Reported before the candidate dies.
                Core::Error enterError = std::move(enterResult.error());
                if (auto status = taskScope->cancelAndJoinFor(m_config.shutdownDeadline); !status)
                {
                    beginStop(RunStopCause::RuntimeFailure, std::move(enterError));
                    return Core::failure(std::move(status.error()));
                }
                candidate.reset();
                taskScope.reset();
                return GameStateCommitOutcome{
                    .kind = GameStateCommitKind::EnterFailed,
                    .command = kind,
                    .structuralSequence = structuralSequence,
                    .policySequence = policySequence,
                    .error = std::move(enterError),
                };
            }

            const GameStatePolicy policy = candidate->initialPolicy();
            if (kind == GameStateStructuralCommandKind::Replace)
            {
                if (auto* scope = m_gameStateStack.taskScopeForDepth(0); scope != nullptr)
                {
                    if (auto status = scope->cancelAndJoinFor(m_config.shutdownDeadline); !status)
                    {
                        return Core::failure(std::move(status.error()));
                    }
                }
                GameStateStackEntry leaving = m_gameStateStack.popCommittedEntry();
                if (leaving.state != nullptr)
                {
                    GameStateExitContext exitContext{RunStopCause::GameRequestedExitAfterCurrentFrame, nullptr,
                                                     *m_modules.renderDevice};
                    leaving.state->onExit(exitContext);
                }
            }

            // A Push may carry a policy change for the state that requested
            // it. Apply that change only after candidate::onEnter succeeded;
            // otherwise an enter failure would retune a state that continues
            // running. Save the old value so an unexpected push rejection can
            // restore the exact pre-commit state.
            const GameStatePolicy previousTopPolicy = m_gameStateStack.topPolicy();
            if (kind == GameStateStructuralCommandKind::Push && policyChanged)
            {
                m_gameStateStack.setTopPolicy(requestedPolicy);
            }
            if (Core::Status pushStatus =
                    m_gameStateStack.pushCommitted(std::move(candidate), policy, std::move(taskScope));
                !pushStatus)
            {
                if (kind == GameStateStructuralCommandKind::Push && policyChanged &&
                    !m_gameStateStack.empty())
                {
                    m_gameStateStack.setTopPolicy(previousTopPolicy);
                }
                return Core::failure(std::move(pushStatus.error()));
            }
            m_committedPolicy = policy;
            m_pendingCommands.clearPolicy();
            return GameStateCommitOutcome{
                .kind = GameStateCommitKind::Applied,
                .command = kind,
                .structuralSequence = structuralSequence,
                .policySequence = policySequence,
            };
        }

        return GameStateCommitOutcome{
            .kind = GameStateCommitKind::NoCommand,
            .command = kind,
            .structuralSequence = structuralSequence,
            .policySequence = policySequence,
        };
    }

    EngineConfig m_config;
    // Live gameplay time scale. EngineConfig only seeds it; the top GameState
    // retunes it through TimeScaleSettings.
    double m_gameplayTimeScale = 1.0;
    // Mirrors the primary window's cursor mode so PointerCaptureSettings::mode() can
    // answer without a backend round trip. Seeded from the window config, then only
    // written by a successful setMode.
    Platform::PointerCaptureMode m_pointerCaptureMode = Platform::PointerCaptureMode::Free;
    Core::FixedStepAccumulator m_fixedStepAccumulator;
    PlatformEventDispatcher m_platformEventDispatcher;
    std::unique_ptr<Runtime::Input::ActionMapper> m_actionMapper;
    std::unique_ptr<Runtime::Input::UIInputRouteProducer> m_uiInputRouteProducer;
    EngineModules m_modules;
    std::optional<Platform::WindowMetricsSnapshot> m_primaryWindowMetrics;
    Runtime::Detail::PrimaryWindowUIContextOwner m_primaryWindowUi;
    Runtime::Detail::PrimaryWindowUICapabilityState m_primaryWindowUICapability;
    Runtime::Detail::PrimaryWindowUIColorSchemeCoordinator m_primaryWindowUIColorScheme;
    Runtime::Detail::PrimaryWindowUILayoutCoordinator m_primaryWindowUILayout;
    Runtime::Detail::PrimaryWindowTextInputPlacementCoordinator m_primaryWindowTextInputPlacement;
    Runtime::Detail::PrimaryWindowSoftKeyboardCoordinator m_primaryWindowSoftKeyboard;
    Runtime::Detail::PrimaryWindowUIDisplayCoordinator m_primaryWindowUIDisplay;
    Runtime::Input::LastPresentedCamera2DLatch m_lastPresentedCamera2D{};
    Core::FrameArena m_frameArena;
    Render::RenderSceneBuilder m_renderSceneBuilder;
    Runtime::Detail::PrimaryPostProcess m_primaryPostProcess;
    std::thread::id m_ownerThread;
    GameStateStack m_gameStateStack{};
    GameStateStackEntry m_enteringState{};
    GameStatePendingCommands m_pendingCommands{};
    GameStatePolicy m_committedPolicy{};
    // Owned CPU submission accounting SPI; completion is always present-return.
    std::unique_ptr<Render::ISubmissionCompletionLedger> m_submissionCompletionLedger{};
    Render::RenderFramePacket m_renderFramePacket{};
    LifecycleState m_lifecycleState = LifecycleState::Ready;
    // Frame-loop carry state. Was local to the loop in runUnchecked; it has to survive
    // between calls now that one frame is a callable unit (ADR 0032 D3). Reset once at
    // the start of the run, then only advanced by tickOnce().
    struct FrameLoopState final {
        Core::MonotonicTimePoint previousFrameTime{};
        u64 frameIndex = 0;
        u64 simulationTick = 0;
        std::optional<Platform::PlatformFrameId> lastPlatformFrameId{};
        std::optional<u64> lastPlatformSourceSequence{};
    };
    FrameLoopState m_frameLoop{};
    // Set once start() succeeds. Distinguishes an externally driven run from run(),
    // which owns its own loop and must never be mixed with tick().
    bool m_externallyDriven = false;
    bool m_entryActive = false;
    IGameApplication* m_gameApplication = nullptr;
    bool m_shutdownApplicationPending = false;
    RunStopCause m_stopCause = RunStopCause::ExplicitStop;
    std::optional<Core::Error> m_stopFailure;
    std::optional<Integration::WindowSurfaceSnapshot> m_lastWindowSurface;

#if defined(TINA_HAS_UI_UIA)
    std::optional<Tina::Core::uintptr> m_primaryWin32Hwnd{};
    std::unique_ptr<UI::WindowsUiaHostBridge> m_uiaHostBridge{};
    UI::UIAccessibilityTree m_uiaTree{};

    void detachPrimaryWindowUia() noexcept
    {
        if (m_uiaHostBridge)
        {
            m_uiaHostBridge->detach();
            m_uiaHostBridge.reset();
        }
        m_uiaTree = UI::UIAccessibilityTree{};
    }

    // UIA is optional product wiring: fake/test HWNDs and attach failures must not
    // fail EngineHost::run. Disable the optional path and continue.
    void disablePrimaryWindowUia() noexcept
    {
        detachPrimaryWindowUia();
        m_primaryWin32Hwnd.reset();
    }

    [[nodiscard]] Core::Status ensurePrimaryWindowUiaAttached()
    {
        if (!m_primaryWin32Hwnd.has_value() || *m_primaryWin32Hwnd == 0)
        {
            return Core::success();
        }
        if (m_uiaHostBridge && m_uiaHostBridge->isAttached())
        {
            return Core::success();
        }
        HWND hwnd = reinterpret_cast<HWND>(static_cast<Tina::Core::uintptr>(*m_primaryWin32Hwnd));
        if (!::IsWindow(hwnd))
        {
            disablePrimaryWindowUia();
            return Core::success();
        }
        auto bridgeResult = UI::createWindowsUiaHostBridge();
        if (!bridgeResult)
        {
            disablePrimaryWindowUia();
            return Core::success();
        }
        if (auto status = (*bridgeResult)->attach(hwnd); !status)
        {
            disablePrimaryWindowUia();
            return Core::success();
        }
        m_uiaHostBridge = std::move(*bridgeResult);
        return Core::success();
    }

    [[nodiscard]] Core::Status publishPrimaryWindowUia(UI::UIContext* context)
    {
        if (!m_primaryWin32Hwnd.has_value() || *m_primaryWin32Hwnd == 0)
        {
            return Core::success();
        }
        if (context == nullptr)
        {
            if (m_uiaHostBridge)
            {
                m_uiaHostBridge->clear();
            }
            return Core::success();
        }
        if (auto status = ensurePrimaryWindowUiaAttached(); !status)
        {
            return status;
        }
        if (m_uiaHostBridge == nullptr)
        {
            return Core::success();
        }
        const UI::UICommittedSemanticsView semantics = context->publication().committedSemantics();
        if (m_uiaHostBridge->hasPublishedTree() && m_uiaTree.matchesRevision(semantics.semanticsRevision()) &&
            m_uiaTree.structureRevision() == semantics.structureRevision() &&
            m_uiaTree.layoutRevision() == semantics.layoutRevision())
        {
            return Core::success();
        }
        if (auto status = m_uiaTree.rebuildFrom(semantics); !status)
        {
            // Semantics rebuild failure is a real UI invariant; keep hard.
            return status;
        }
        if (auto status = m_uiaHostBridge->publish(m_uiaTree, *context); !status)
        {
            disablePrimaryWindowUia();
            return Core::success();
        }
        return Core::success();
    }
#else
    void detachPrimaryWindowUia() noexcept {}
    [[nodiscard]] Core::Status publishPrimaryWindowUia(UI::UIContext*) { return Core::success(); }
#endif
};

} // namespace Detail

EngineHost::EngineHost(std::unique_ptr<Detail::EngineHostImplementation> implementation) noexcept
    : m_implementation(std::move(implementation))
{
}

EngineHost::~EngineHost() noexcept = default;

Core::Result<std::unique_ptr<EngineHost>> EngineHost::Create(const EngineConfig& config,
                                                             EngineCompositionFactories factories) noexcept
{
    try
    {
        if (auto configStatus = config.validate(); !configStatus)
        {
            auto error = std::move(configStatus.error());
            error.addContext("EngineHost::Create", "EngineConfig validation");
            return Core::failure(std::move(error));
        }

        const bool platformRenderComplete = std::visit(
            [](const auto& platformRender) noexcept {
                using Composition = std::remove_cvref_t<decltype(platformRender)>;
                if constexpr (std::same_as<Composition, IndependentPlatformRenderFactories>)
                {
                    return static_cast<bool>(platformRender.createPlatformBackend) &&
                           static_cast<bool>(platformRender.createRenderDevice);
                } else
                {
                    return static_cast<bool>(platformRender.createWindowSurfacePlatformBackend) &&
                           static_cast<bool>(platformRender.createWindowSurfaceRenderDevice);
                }
            },
            factories.platformRender);
        if (!factories.createMonotonicClock || !factories.createTaskSystem || !platformRenderComplete)
        {
            return Core::failure(ConfigurationErrorCode::IncompleteEngineFactoryBundle,
                                 "Every required Engine factory must be explicitly provided");
        }

        // The public noexcept boundary takes configuration by reference so a
        // potentially allocating string copy cannot occur before this try block.
        EngineConfig ownedConfig = config;

        auto accumulatorResult = Core::FixedStepAccumulator::Create(ownedConfig.fixedSimulation);
        if (!accumulatorResult)
        {
            auto error = std::move(accumulatorResult.error());
            error.addContext("EngineHost::Create", "FixedStepAccumulator construction");
            return Core::failure(std::move(error));
        }

        auto platformEventDispatcherResult = PlatformEventDispatcher::Create(ownedConfig.platformEventSubscriptions);
        if (!platformEventDispatcherResult)
        {
            auto error = std::move(platformEventDispatcherResult.error());
            error.addContext("EngineHost::Create", "PlatformEventDispatcher construction");
            return Core::failure(std::move(error));
        }

        const InputActionMapperCapacityConfig mapperCapacities{
            .rawInputTransitionCapacity = ownedConfig.platformFrameCapacities.inputTransitionCapacity,
            .continuousControlClaimCapacity = InputActionMapperCapacityConfig::DefaultContinuousControlClaimCapacity,
        };
        auto actionMapperResult = Runtime::Input::ActionMapper::Create(ownedConfig.inputActions,
                                                                       mapperCapacities);
        if (!actionMapperResult)
        {
            auto error = std::move(actionMapperResult.error());
            error.addContext("EngineHost::Create", "ActionMapper construction");
            return Core::failure(std::move(error));
        }

        auto uiInputRouteProducerResult =
            Runtime::Input::UIInputRouteProducer::Create(
                ownedConfig.platformFrameCapacities.inputTransitionCapacity,
                mapperCapacities.continuousControlClaimCapacity);
        if (!uiInputRouteProducerResult)
        {
            auto error = std::move(uiInputRouteProducerResult.error());
            error.addContext("EngineHost::Create", "UIInputRouteProducer construction");
            return Core::failure(std::move(error));
        }

        const PrimaryWindowUIDisplayListCapacityConfig& uiDisplayCapacities =
            ownedConfig.primaryWindowUIDisplayListCapacities;
        auto primaryWindowUIDisplayResult = Runtime::Detail::PrimaryWindowUIDisplayCoordinator::Create({
            .commandCount = uiDisplayCapacities.commandCapacity,
            .clipCount = uiDisplayCapacities.clipCapacity,
            .batchCount = uiDisplayCapacities.batchCapacity,
        });
        if (!primaryWindowUIDisplayResult)
        {
            auto error = std::move(primaryWindowUIDisplayResult.error());
            error.addContext("EngineHost::Create", "PrimaryWindowUIDisplayCoordinator construction");
            return Core::failure(std::move(error));
        }

        auto frameArenaResult = Core::FrameArena::Create(Core::FrameArenaConfig{.capacityBytes = 2'000'000});
        if (!frameArenaResult)
        {
            auto error = std::move(frameArenaResult.error());
            error.addContext("EngineHost::Create", "FrameArena construction");
            return Core::failure(std::move(error));
        }

        // Not the frame arena: the builder holds this storage for its whole life, while
        // the arena is reset every frame and its deallocate is a no-op. Allocating from
        // the arena here both exceeded its capacity and let a later reset hand the same
        // bytes out again while the builder was still using them.
        auto renderSceneBuilderResult =
            Render::RenderSceneBuilder::Create(ownedConfig.renderSceneCapacities,
                                               *std::pmr::get_default_resource());
        if (!renderSceneBuilderResult)
        {
            auto error = std::move(renderSceneBuilderResult.error());
            error.addContext("EngineHost::Create", "RenderSceneBuilder construction");
            return Core::failure(std::move(error));
        }

        EngineModules modules{ownedConfig.shutdownDeadline};
        {
            // A per-user log file, so a bug report from a player who never opened
            // a console still carries the run that produced it. NotFound is a real
            // condition on stripped service accounts, so a failure here leaves the
            // console sink alone rather than failing engine creation.
            std::string logFilePath;
            if (auto resolved = Core::userApplicationFilePath(
                    ownedConfig.applicationName, "tina.log", Core::UserDirectoryKind::State))
            {
                logFilePath = std::move(*resolved);
            }

            // Asynchronous here, unlike the synchronous default: a frame thread
            // must not pay for a sink, and 1024 records absorb a startup or
            // teardown burst without the queue refusing any.
            auto diagnosticsResult = Core::Diagnostics::Diagnostics::Create({
                .asyncQueueCapacity = 1024,
                .filePath = logFilePath,
                .fileRotateBytes = 8u * 1024u * 1024u,
            });
            if (!diagnosticsResult)
            {
                auto error = std::move(diagnosticsResult.error());
                error.addContext("EngineHost::Create", "Diagnostics construction");
                return Core::failure(std::move(error));
            }
            modules.diagnostics = std::move(*diagnosticsResult);
            // Publishes the channel the TINA_LOG_* macros resolve to. Cleared in
            // EngineModules teardown before the owner is destroyed, so a late
            // write finds a closed channel rather than a dangling pointer.
            Core::Diagnostics::setDefaultDiagnostics(modules.diagnostics.get());
        }

        auto clockResult = invokeResultBoundary("EngineCompositionFactories::createMonotonicClock",
                                                RuntimeErrorCode::EngineFactoryThrewException,
                                                [&] { return factories.createMonotonicClock(); });
        if (!clockResult)
        {
            return Core::failure(std::move(clockResult.error()));
        }
        modules.monotonicClock = std::move(*clockResult);
        if (modules.monotonicClock == nullptr)
        {
            return Core::failure(factoryReturnedNull("createMonotonicClock"));
        }

        const Platform::PlatformBackendCreateParams platformParams{
            .primaryWindow = ownedConfig.primaryWindow,
            .frameCapacities = ownedConfig.platformFrameCapacities,
        };
        Integration::IWindowSurfacePlatformBackend* windowSurfaceBackend = nullptr;
        if (auto* independent = std::get_if<IndependentPlatformRenderFactories>(&factories.platformRender);
            independent != nullptr)
        {
            auto platformResult = invokeResultBoundary("IndependentPlatformRenderFactories::createPlatformBackend",
                                                       RuntimeErrorCode::EngineFactoryThrewException, [&] {
                                                           return independent->createPlatformBackend(platformParams);
                                                       });
            if (!platformResult)
            {
                return Core::failure(std::move(platformResult.error()));
            }
            modules.platform = std::move(*platformResult);
            if (modules.platform == nullptr)
            {
                return Core::failure(factoryReturnedNull("createPlatformBackend"));
            }
        } else
        {
            auto& windowed = std::get<WindowSurfacePlatformRenderFactories>(factories.platformRender);
            auto platformResult =
                invokeResultBoundary("WindowSurfacePlatformRenderFactories::createWindowSurfacePlatformBackend",
                                     RuntimeErrorCode::EngineFactoryThrewException,
                                     [&] { return windowed.createWindowSurfacePlatformBackend(platformParams); });
            if (!platformResult)
            {
                return Core::failure(std::move(platformResult.error()));
            }
            if (*platformResult == nullptr)
            {
                return Core::failure(factoryReturnedNull("createWindowSurfacePlatformBackend"));
            }
            windowSurfaceBackend = platformResult->get();
            modules.windowSurfaceProvider = windowSurfaceBackend;
            modules.platform = std::move(*platformResult);
        }

        const Task::TaskSystemCreateParams taskParams{};
        auto taskResult = invokeResultBoundary("EngineCompositionFactories::createTaskSystem",
                                               RuntimeErrorCode::EngineFactoryThrewException,
                                               [&] { return factories.createTaskSystem(taskParams); });
        if (!taskResult)
        {
            return Core::failure(std::move(taskResult.error()));
        }
        modules.taskSystem = std::move(*taskResult);
        if (modules.taskSystem == nullptr)
        {
            return Core::failure(factoryReturnedNull("createTaskSystem"));
        }

        // Optional Audio (M11-A14). Empty factory keeps Runtime Null graphs free of audio.
        if (factories.createAudioEngine)
        {
            auto audioResult = invokeResultBoundary("EngineCompositionFactories::createAudioEngine",
                                                    RuntimeErrorCode::EngineFactoryThrewException,
                                                    [&] { return factories.createAudioEngine(); });
            if (!audioResult)
            {
                return Core::failure(std::move(audioResult.error()));
            }
            modules.audioEngine = std::move(*audioResult);
        }

        std::optional<Integration::WindowSurfaceSnapshot> initialWindowSurface;
        std::optional<Tina::Core::uintptr> primaryWin32Hwnd;
        if (auto* independent = std::get_if<IndependentPlatformRenderFactories>(&factories.platformRender);
            independent != nullptr)
        {
            const Render::RenderDeviceCreateParams renderParams{
                .shadowMapExtents = ownedConfig.shadowMapExtents,
                .rendererApi = ownedConfig.rendererApi,
                .drawCallCapacity = ownedConfig.renderDrawCallCapacity,
                .transientVertexBufferBytes = ownedConfig.renderTransientVertexBufferBytes,
                .transientIndexBufferBytes = ownedConfig.renderTransientIndexBufferBytes,
                .msaaSamples = ownedConfig.renderMsaaSamples,
                .vsync = ownedConfig.renderVsync,
                .androidVulkanFrameLatency = ownedConfig.androidVulkanFrameLatency,
            };
            auto renderResult = invokeResultBoundary("IndependentPlatformRenderFactories::createRenderDevice",
                                                     RuntimeErrorCode::EngineFactoryThrewException,
                                                     [&] { return independent->createRenderDevice(renderParams); });
            if (!renderResult)
            {
                return Core::failure(std::move(renderResult.error()));
            }
            modules.renderDevice = std::move(*renderResult);
            if (modules.renderDevice == nullptr)
            {
                return Core::failure(factoryReturnedNull("createRenderDevice"));
            }
        } else
        {
            auto& windowed = std::get<WindowSurfacePlatformRenderFactories>(factories.platformRender);
            auto leaseResult = invokeResultBoundary("IPrimaryWindowSurfaceProvider::acquirePrimaryWindowSurfaceLease",
                                                    RuntimeErrorCode::EngineFactoryThrewException, [&] {
                                                        return windowSurfaceBackend->acquirePrimaryWindowSurfaceLease();
                                                    });
            if (!leaseResult)
            {
                return Core::failure(std::move(leaseResult.error()));
            }
            if (!leaseResult->hasValue())
            {
                return Core::failure(factoryReturnedNull("acquirePrimaryWindowSurfaceLease"));
            }

            auto snapshotResult = invokeResultBoundary("IPrimaryWindowSurfaceProvider::primaryWindowSurfaceSnapshot",
                                                       RuntimeErrorCode::EngineFactoryThrewException, [&] {
                                                           return windowSurfaceBackend->primaryWindowSurfaceSnapshot();
                                                       });
            if (!snapshotResult)
            {
                return Core::failure(std::move(snapshotResult.error()));
            }
            if (auto status = validateWindowSurfaceSnapshotStructure(*snapshotResult); !status)
            {
                auto error = std::move(status.error());
                error.addContext("EngineHost::Create", "initial WindowSurface snapshot");
                return Core::failure(std::move(error));
            }
            if (leaseResult->surface() != snapshotResult->surface)
            {
                return Core::failure(RuntimeErrorCode::LifecycleInvariantViolation,
                                     "The WindowSurface lease and initial snapshot identify different surfaces");
            }

            // Decode Win32 HWND before the lease is moved into the render device (UI-002 product attach).
            if (auto bindingResult = Integration::Detail::NativeWindowSurfaceLeaseAccess::decode(*leaseResult);
                bindingResult)
            {
                if (bindingResult->kind == Integration::Detail::NativeWindowBindingKind::Win32
                    && bindingResult->nativeWindow != 0)
                {
                    primaryWin32Hwnd = bindingResult->nativeWindow;
                }
            }

            const Render::RenderDeviceCreateParams renderParams{
                .initialPrimaryWindowSurface = toRenderSurfaceState(*snapshotResult),
                .shadowMapExtents = ownedConfig.shadowMapExtents,
                .rendererApi = ownedConfig.rendererApi,
                .drawCallCapacity = ownedConfig.renderDrawCallCapacity,
                .transientVertexBufferBytes = ownedConfig.renderTransientVertexBufferBytes,
                .transientIndexBufferBytes = ownedConfig.renderTransientIndexBufferBytes,
                .msaaSamples = ownedConfig.renderMsaaSamples,
                .vsync = ownedConfig.renderVsync,
                .androidVulkanFrameLatency = ownedConfig.androidVulkanFrameLatency,
            };
            auto renderResult = invokeResultBoundary(
                "WindowSurfacePlatformRenderFactories::createWindowSurfaceRenderDevice",
                RuntimeErrorCode::EngineFactoryThrewException,
                [&] { return windowed.createWindowSurfaceRenderDevice(renderParams, std::move(*leaseResult)); });
            if (!renderResult)
            {
                return Core::failure(std::move(renderResult.error()));
            }
            modules.renderDevice = std::move(*renderResult);
            if (modules.renderDevice == nullptr)
            {
                return Core::failure(factoryReturnedNull("createWindowSurfaceRenderDevice"));
            }

            auto publishStatus = invokeResultBoundary("IWindowSurfacePlatformBackend::publishPrimaryWindow",
                                                      RuntimeErrorCode::EngineFactoryThrewException,
                                                      [&] { return windowSurfaceBackend->publishPrimaryWindow(); });
            if (!publishStatus)
            {
                return Core::failure(std::move(publishStatus.error()));
            }
            initialWindowSurface = *snapshotResult;
        }

        std::unique_ptr<Render::ISubmissionCompletionLedger> submissionCompletionLedger{};
        if (factories.createSubmissionCompletionLedger)
        {
            auto ledgerResult =
                invokeResultBoundary("EngineCompositionFactories::createSubmissionCompletionLedger",
                                     RuntimeErrorCode::EngineFactoryThrewException,
                                     [&] { return factories.createSubmissionCompletionLedger(); });
            if (!ledgerResult)
            {
                return Core::failure(std::move(ledgerResult.error()));
            }
            submissionCompletionLedger = std::move(*ledgerResult);
            if (submissionCompletionLedger == nullptr)
            {
                return Core::failure(factoryReturnedNull("createSubmissionCompletionLedger"));
            }
        }
        else
        {
            // Every composition uses present-return CPU submission completion by contract.
            submissionCompletionLedger = std::make_unique<Render::CpuSubmissionCompletionLedger>();
        }

        auto implementation = std::make_unique<Detail::EngineHostImplementation>(
            std::move(ownedConfig), std::move(*accumulatorResult), std::move(*platformEventDispatcherResult),
            std::move(*actionMapperResult), std::move(*uiInputRouteProducerResult),
            std::move(*primaryWindowUIDisplayResult), std::move(*frameArenaResult), std::move(*renderSceneBuilderResult),
            std::move(modules), std::move(initialWindowSurface), std::move(factories.createPrimaryWindowUIContext),
            primaryWin32Hwnd, std::move(submissionCompletionLedger));
        return std::unique_ptr<EngineHost>(new EngineHost(std::move(implementation)));
    } catch (const std::bad_alloc&)
    {
        return Core::failure(boundaryException(Core::CoreErrorCode::OutOfMemory, "EngineHost::Create"));
    } catch (const std::exception& exception)
    {
        return Core::failure(boundaryException(RuntimeErrorCode::LifecycleInvariantViolation, "EngineHost::Create",
                                               safeExceptionDetail(exception)));
    } catch (...)
    {
        return Core::failure(boundaryException(RuntimeErrorCode::LifecycleInvariantViolation, "EngineHost::Create",
                                               "non-standard exception"));
    }
}

Core::Result<RunExitReason> EngineHost::run(IGameApplication& gameApplication) noexcept
{
    return m_implementation->run(gameApplication);
}

Core::Status EngineHost::start(IGameApplication& gameApplication) noexcept
{
    return m_implementation->startForExternalDriver(gameApplication);
}

Core::Result<std::optional<RunExitReason>> EngineHost::tick(IGameApplication& gameApplication) noexcept
{
    return m_implementation->tick(gameApplication);
}

Core::Status EngineHost::stop(IGameApplication& gameApplication) noexcept
{
    if (m_implementation == nullptr)
    {
        return Core::failure(RuntimeErrorCode::EngineRunAlreadyStarted,
                             "EngineHost::stop requires a live host");
    }
    try
    {
        return m_implementation->stopForExternalDriver(gameApplication);
    }
    catch (const std::bad_alloc&)
    {
        return Core::failure(Core::CoreErrorCode::OutOfMemory, "EngineHost::stop failed during teardown");
    }
    catch (...)
    {
        return Core::failure(RuntimeErrorCode::LifecycleInvariantViolation,
                             "EngineHost::stop callback threw an exception");
    }
}

bool EngineHost::isStopping() const noexcept
{
    return m_implementation != nullptr && m_implementation->isStopping();
}

Audio::AudioEngine* EngineHost::audioEngine() noexcept
{
    return m_implementation != nullptr ? m_implementation->audioEngine() : nullptr;
}

} // namespace Tina
