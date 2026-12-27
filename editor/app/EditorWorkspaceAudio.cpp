#include "EditorWorkspaceState.hpp"

#include <tina/asset/AssetTypedViews.hpp>
#include <tina/audio/AudioClipView.hpp>
#include <tina/audio/AudioErrors.hpp>
#include <tina/audio/EncodedPcmStreamer.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>
#include <vector>

namespace Tina::EditorApp::WorkspaceInternal {

auto EditorWorkspaceState::resolveAudioPreviewTarget() const noexcept
    -> std::optional<AudioPreviewTarget>
{
    if (assetInspectorActive_) {
        const auto* asset = inspectedProjectAsset();
        if (asset != nullptr &&
            asset->assetKind == Tina::AssetFormat::AssetKind::AudioClip &&
            asset->assetId) {
            return AudioPreviewTarget{.assetId = asset->assetId, .loop = false};
        }
        return std::nullopt;
    }
    if (workspaceMode_ != WorkspaceMode::World2D || !sceneDocumentActive()) {
        return std::nullopt;
    }
    const u32 stableId = stableEntityIdForHierarchyItem(selectionKey_);
    if (stableId == 0U) {
        return std::nullopt;
    }
    const auto revision = document_.revision();
    if (audioSelection_.stableId == stableId && audioSelection_.revision == revision &&
        revision != (std::numeric_limits<u64>::max)()) {
        return audioSelection_.target;
    }
    std::vector<Tina::AssetFormat::World2DEntityDesc> storage;
    auto snapshot = document_.parseCurrentSnapshot(storage);
    if (!snapshot) {
        return std::nullopt;
    }
    // Cache negative lookups too. The command palette and the Inspector
    // request this even when a non-audio entity stays selected for many frames.
    audioSelection_ = {.revision = revision, .stableId = stableId};
    const auto entity = std::find_if(
        storage.begin(), storage.end(), [stableId](const auto& candidate) {
            return candidate.stableEntityId == stableId;
        });
    if (entity == storage.end() || !entity->resource.has_value()) {
        return std::nullopt;
    }
    auto kind = Tina::Editor::classifyWorld2DNodeTemplate(*entity);
    if (!kind || *kind != Tina::Editor::World2DNodeTemplate::AudioPlayer2D) {
        return std::nullopt;
    }
    if (!entity->resource->assetId) {
        return std::nullopt;
    }
    audioSelection_.target = AudioPreviewTarget{
        .assetId = entity->resource->assetId,
        .loop = entity->resource->audioLoopMode == 1U,
    };
    return audioSelection_.target;
}

auto EditorWorkspaceState::audioPreviewBlockReason() const noexcept -> std::string_view
{
    if (playSessionActive()) return "Stop Play before previewing audio";
    if (pendingProjectSwitch_ || catalogRefreshPending_ || previewAssetBindingsRefreshPending_ ||
        sourceImportService_.state() == Tina::EditorApp::Detail::EditorSourceImportServiceState::Ready) {
        return "Catalog update pending";
    }
#if defined(TINA_EDITOR_AUDIO_MINIAUDIO)
    if (!audioPreviewEngine_) return "Audio device unavailable";
    return {};
#else
    return "No playback device in this build";
#endif
}

auto EditorWorkspaceState::canStopAudioPreview() const noexcept -> bool
{
    return pendingAudioPreviewPlay_.has_value() ||
           (audioPreviewVoice_.hasValue() && !pendingAudioPreviewStop_ && !audioPreviewStopQueued_);
}

auto EditorWorkspaceState::refreshAudioPreviewUi(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    const auto target = resolveAudioPreviewTarget();
    const bool playing = audioPreviewVoice_.hasValue();
    const bool visible = playing || pendingAudioPreviewPlay_ ||
                         (target && !fxEditingContext() && !tileMapEditingContext());
    audioPreviewRowLayout_.visibility =
        visible ? UI::UIVisibility::Visible : UI::UIVisibility::Collapsed;
    if (auto status = tree.setLayoutStyle(audioPreviewRow_, audioPreviewRowLayout_);
        !status) {
        return status;
    }
    const auto blocked = audioPreviewBlockReason();
    const bool canPlay = visible && target && blocked.empty() && !pendingAudioPreviewStop_ &&
                         !audioPreviewStopQueued_ && !pendingAudioPreviewPlay_;
    if (auto status = tree.setEnabled(audioPreviewPlayButton_, canPlay); !status) {
        return status;
    }
    if (auto status = tree.setEnabled(audioPreviewStopButton_, canStopAudioPreview());
        !status) {
        return status;
    }
    std::string_view statusText = "Ready";
    if (pendingAudioPreviewStop_ || audioPreviewStopQueued_) {
        statusText = "Stopping";
    } else if (pendingAudioPreviewPlay_) {
        statusText = "Starting";
    } else if (playing) {
        statusText = target && audioPreviewFile_ && target->assetId == audioPreviewFile_.header().assetId
            ? "Playing" : "Playing other clip";
    } else if (!blocked.empty()) {
        statusText = blocked;
#if defined(TINA_EDITOR_AUDIO_MINIAUDIO)
    } else if (audioPreviewDeviceFailed_) {
        statusText = "Device unavailable. Play to retry";
#endif
    }
    if (auto status = tree.setText(audioPreviewStatus_, statusText); !status) return status;
    displayedAudioPreviewBlockReason_ = blocked;
    audioPreviewUiDirty_ = false;
    return Tina::Core::success();
}

auto EditorWorkspaceState::stopAudioPreview() noexcept
    -> Tina::Core::Status
{
    if (pendingAudioPreviewPlay_ || pendingAudioPreviewStop_ || audioPreviewVoice_.hasValue()) {
        audioPreviewUiDirty_ = true;
    }
    pendingAudioPreviewPlay_.reset();
    pendingAudioPreviewStop_ = false;
    auto* audio = audioPreviewEngine_;
    if (audioPreviewVoice_.hasValue()) {
        if (!audio) {
            return Tina::Core::failure(Tina::Audio::AudioErrorCode::EngineClosed,
                                       "Audio preview lost its mixer");
        }
        auto live = audio->isVoiceLive(audioPreviewVoice_);
        if (!live) return Tina::Core::failure(std::move(live.error()));
        if (*live) {
            if (!audioPreviewStopQueued_) {
                auto stopped = audioPreviewStreamer_ ? audioPreviewStreamer_->cancel()
                                                      : audio->enqueueStop(audioPreviewVoice_);
                if (!stopped && stopped.error().code != Tina::Audio::AudioErrorCode::CapacityExceeded) {
                    return stopped;
                }
                // A full command queue needs another enqueue after pumping. An
                // accepted stop only needs completion, never another command.
                audioPreviewStopQueued_ = stopped.has_value();
            }
            auto pumped = audio->pumpCompletions();
            if (!pumped) return Tina::Core::failure(std::move(pumped.error()));
            live = audio->isVoiceLive(audioPreviewVoice_);
            if (!live) return Tina::Core::failure(std::move(live.error()));
            if (*live) {
                pendingAudioPreviewStop_ = true;
                return Tina::Core::failure(Tina::Asset::AssetErrorCode::CatalogReloadBusy,
                                           "Waiting for audio preview retirement");
            }
        }
    }
    audioPreviewStreamer_.reset();
    audioPreviewFile_ = {};
    audioPreviewStopQueued_ = false;
    audioPreviewVoice_ = {};
    return Tina::Core::success();
}

auto EditorWorkspaceState::startAudioPreview(
    Tina::Audio::AudioEngine& audio, AudioPreviewTarget target)
    -> Tina::Core::Status
{
    const auto* catalog = assetResources_.system ? assetResources_.system->catalog() : nullptr;
    if (!catalog) {
        return Tina::Core::failure(Tina::Asset::AssetErrorCode::InvalidCatalogConfig,
                                   "Audio preview requires a mounted Catalog");
    }
    // Audition just this clip. Publishing a load plan would also change the
    // residency of its dependencies and interfere with pending scene requests.
    auto file = Tina::Asset::loadCookedAssetFromCatalog(*catalog, target.assetId, {});
    if (!file) return Tina::Core::failure(std::move(file.error()));
    auto clip = Tina::Asset::parseAudioClipFromCooked(*file);
    if (!clip) return Tina::Core::failure(std::move(clip.error()));
    audioInspectorInfo_ = {target.assetId, file->header().contentHash, clip->sampleRate,
                           clip->storage == Tina::AssetFormat::AudioClipStorage::EncodedStream};
    const Tina::Audio::AudioPlayDesc play{
        .loopMode = target.loop ? Tina::Audio::AudioLoopMode::Loop
                                : Tina::Audio::AudioLoopMode::Once,
    };
    if (clip->storage == Tina::AssetFormat::AudioClipStorage::EncodedStream) {
        auto streamer = Tina::Audio::EncodedPcmStreamer::Start(
            audio, clip->encoded,
            Tina::Audio::EncodedPcmStreamDesc{
                .play = play,
                .bus = Tina::Audio::AudioBusId::Sfx,
                .sourceFrameCount = clip->frameCount,
            });
        if (!streamer) {
            return Tina::Core::failure(std::move(streamer.error()));
        }
        audioPreviewVoice_ = streamer->voice();
        audioPreviewStreamer_ = std::move(*streamer);
    } else {
        auto pcm = Tina::Audio::pcmClipViewFromAudioClipPayload(*clip);
        if (!pcm) {
            return Tina::Core::failure(std::move(pcm.error()));
        }
        auto voice = audio.playPcm(*pcm, play, Tina::Audio::AudioBusId::Sfx);
        if (!voice) {
            return Tina::Core::failure(std::move(voice.error()));
        }
        audioPreviewVoice_ = *voice;
    }
    audioPreviewFile_ = std::move(*file);
    audioPreviewUiDirty_ = true;
    authoringFeedback_ = target.loop ? "Audio preview looping"
                                     : "Audio preview playing";
    return Tina::Core::success();
}

#if defined(TINA_EDITOR_AUDIO_MINIAUDIO)
void EditorWorkspaceState::closeAudioPreviewDevice() noexcept
{
    if (audioPreviewDevice_) {
        audioPreviewDevice_->stop();
        audioPreviewDevice_->attachMixer(nullptr);
        audioPreviewDevice_.reset();
    }
    audioPreviewDeviceFailed_ = false;
    audioPreviewIdleSeconds_ = 0.0;
    audioDeviceRetrySeconds_ = 0.0;
}
#endif

auto EditorWorkspaceState::tickAudioPreview(Tina::Audio::AudioEngine* audio)
    -> Tina::Core::Status
{
    if (audio != audioPreviewEngine_ && audioPreviewEngine_) {
        queuedAudioPreview_.reset();
#if defined(TINA_EDITOR_AUDIO_MINIAUDIO)
        closeAudioPreviewDevice();
#endif
        if (auto status = stopAudioPreview(); !status) {
            if (status.error().code == Tina::Asset::AssetErrorCode::CatalogReloadBusy) {
                return Tina::Core::success();
            }
            return status;
        }
#if defined(TINA_EDITOR_AUDIO_MINIAUDIO)
        audioPreviewDeviceFailed_ = false;
#endif
    }
    audioPreviewEngine_ = audio;
    if (!audio) return stopAudioPreview();
#if defined(TINA_EDITOR_AUDIO_MINIAUDIO)
    // The editor and the isolated World2D runtime are the two device users.
    // A silent scene, even in Play mode, needs no realtime callback.
    constexpr double IdleSeconds = 2.0;
    constexpr double RetrySeconds = 2.0;
    const double dt = std::isfinite(counters_.lastFrameSeconds) && counters_.lastFrameSeconds > 0.0
        ? counters_.lastFrameSeconds : 0.0;
    const bool previewRequested = pendingAudioPreviewPlay_ && audioPreviewBlockReason().empty();
    const bool scenePlaying = playWorld2D_ && playWorld2D_->runtime.trackedVoiceCount() != 0U;
    if (previewRequested || audioPreviewVoice_.hasValue() || scenePlaying) {
        audioPreviewIdleSeconds_ = 0.0;
    } else if (audioPreviewDevice_) {
        audioPreviewIdleSeconds_ += dt;
        if (audioPreviewIdleSeconds_ >= IdleSeconds) closeAudioPreviewDevice();
    }
    // An explicit Play retries immediately. Back off automatic attempts when
    // an active scene is waiting for a device to reappear.
    audioDeviceRetrySeconds_ = (std::max)(0.0, audioDeviceRetrySeconds_ - dt);
    if (!audioPreviewDevice_ && (previewRequested || (scenePlaying && audioDeviceRetrySeconds_ == 0.0))) {
        auto device = Tina::Audio::MiniaudioDevice::Create({
            .useNullBackend = options_.autoDemo || options_.targetFrameCount != 0U,
            .sampleRate = 48000,
            .channels = 2,
            .periodFrames = 256,
        });
        if (!device) {
            authoringFeedback_ = "Audio device unavailable: ";
            authoringFeedback_ += device.error().message;
        } else {
            device->attachMixer(audio);
            if (auto started = device->start(); started) {
                audioPreviewDevice_.emplace(std::move(*device));
            } else {
                authoringFeedback_ = "Audio device failed to start: ";
                authoringFeedback_ += started.error().message;
            }
        }
        audioPreviewDeviceFailed_ = !audioPreviewDevice_;
        audioDeviceRetrySeconds_ = audioPreviewDeviceFailed_ ? RetrySeconds : 0.0;
        audioPreviewUiDirty_ = true;
        if (audioPreviewDeviceFailed_) pendingAudioPreviewPlay_.reset();
    }
#endif
    if (pendingAudioPreviewPlay_ && !audioPreviewBlockReason().empty()) {
        pendingAudioPreviewPlay_.reset();
        audioPreviewUiDirty_ = true;
    }
    if (pendingAudioPreviewStop_ || pendingAudioPreviewPlay_ ||
        (playSessionActive() && audioPreviewVoice_.hasValue())) {
        const auto target = pendingAudioPreviewPlay_;
        if (auto status = stopAudioPreview(); !status) {
            if (status.error().code != Tina::Asset::AssetErrorCode::CatalogReloadBusy) return status;
            pendingAudioPreviewPlay_ = target;
            authoringFeedback_ = status.error().message;
            return Tina::Core::success();
        }
        if (!target) {
            authoringFeedback_ = "Audio preview stopped";
        } else {
            if (auto status = startAudioPreview(*audio, *target); !status) {
                authoringFeedback_ = status.error().message;
            }
        }
    }
    if (!audioPreviewVoice_.hasValue()) return Tina::Core::success();
    const auto live = audio->isVoiceLive(audioPreviewVoice_);
    if (!live) return Tina::Core::failure(live.error());
    if (!*live) return stopAudioPreview();
    if (audioPreviewStreamer_ && !audioPreviewStreamer_->finished()) {
        if (auto status = audioPreviewStreamer_->pump(); !status) {
            authoringFeedback_ = status.error().message;
            pendingAudioPreviewStop_ = true;
            audioPreviewUiDirty_ = true;
        }
    }
    return Tina::Core::success();
}

} // namespace Tina::EditorApp::WorkspaceInternal
