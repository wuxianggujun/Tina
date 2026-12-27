#include "EditorWorkspaceState.hpp"

#include <tina/asset/AssetTypedViews.hpp>
#include <tina/audio/AudioClipView.hpp>
#include <tina/audio/AudioErrors.hpp>
#include <tina/audio/EncodedPcmStreamer.hpp>

#include <algorithm>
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
    std::vector<Tina::AssetFormat::World2DEntityDesc> storage;
    auto snapshot = document_.parseCurrentSnapshot(storage);
    if (!snapshot) {
        return std::nullopt;
    }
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
    return AudioPreviewTarget{
        .assetId = entity->resource->assetId,
        .loop = entity->resource->audioLoopMode == 1U,
    };
}

auto EditorWorkspaceState::audioPreviewBlockReason() const noexcept -> std::string_view
{
    if (playSessionActive()) return "Stop Play before previewing audio";
    if (pendingProjectSwitch_ || catalogRefreshPending_ || previewAssetBindingsRefreshPending_ ||
        sourceImportService_.state() == Tina::EditorApp::Detail::EditorSourceImportServiceState::Ready) {
        return "Catalog update pending";
    }
#if defined(TINA_EDITOR_AUDIO_MINIAUDIO)
    if (!audioPreviewEngine_ || !audioPreviewDevice_) return "Audio device unavailable";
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
        statusText = target && target->assetId == audioPreviewAssetId_ ? "Playing" : "Playing other clip";
    } else if (!blocked.empty()) {
        statusText = blocked;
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
    audioPreviewLease_ = {};
    audioPreviewStopQueued_ = false;
    audioPreviewVoice_ = {};
    audioPreviewAssetId_ = {};
    return Tina::Core::success();
}

auto EditorWorkspaceState::startAudioPreview(
    Tina::Audio::AudioEngine& audio, AudioPreviewTarget target)
    -> Tina::Core::Status
{
    const Tina::Asset::AssetHandle handle =
        loadedAsset(target.assetId, Tina::AssetFormat::AssetKind::AudioClip);
    if (!handle || !assetResources_.system.has_value()) {
        authoringFeedback_ = "Audio preview cancelled: the AudioClip is not loaded";
        return Tina::Core::success();
    }
    auto lease = assetResources_.system->acquire(handle);
    if (!lease) return Tina::Core::failure(std::move(lease.error()));
    const Tina::Asset::CookedAssetFile* file = lease->get();
    if (file == nullptr) {
        authoringFeedback_ = "Audio preview cancelled: cooked AudioClip is unavailable";
        return Tina::Core::success();
    }
    auto clip = Tina::Asset::parseAudioClipFromCooked(*file);
    if (!clip) {
        return Tina::Core::failure(std::move(clip.error()));
    }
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
    audioPreviewLease_ = std::move(*lease);
    audioPreviewAssetId_ = target.assetId;
    audioPreviewUiDirty_ = true;
    authoringFeedback_ = target.loop ? "Audio preview looping"
                                     : "Audio preview playing";
    return Tina::Core::success();
}

auto EditorWorkspaceState::tickAudioPreview(Tina::Audio::AudioEngine* audio)
    -> Tina::Core::Status
{
    if (audio != audioPreviewEngine_ && audioPreviewEngine_) {
#if defined(TINA_EDITOR_AUDIO_MINIAUDIO)
        if (audioPreviewDevice_) {
            audioPreviewDevice_->stop();
            audioPreviewDevice_->attachMixer(nullptr);
            audioPreviewDevice_.reset();
        }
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
    if (!audioPreviewDevice_.has_value() && !audioPreviewDeviceFailed_) {
        auto device = Tina::Audio::MiniaudioDevice::Create({
            .useNullBackend = options_.autoDemo || options_.targetFrameCount != 0U,
            .sampleRate = 48000,
            .channels = 2,
            .periodFrames = 256,
        });
        if (!device) {
            audioPreviewDeviceFailed_ = true;
            authoringFeedback_ = "Audio preview device unavailable: ";
            authoringFeedback_ += device.error().message;
        } else {
            device->attachMixer(audio);
            if (auto started = device->start(); started) {
                audioPreviewDevice_.emplace(std::move(*device));
            } else {
                audioPreviewDeviceFailed_ = true;
                authoringFeedback_ = "Audio preview device failed to start: ";
                authoringFeedback_ += started.error().message;
            }
        }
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
