#pragma once

#include <tina/audio/AudioEngine.hpp>
#include <tina/math/Vec.hpp>
#include <algorithm>
#include <cmath>
#include <utility>

namespace Tina::Audio {
struct Listener3D final {
    Math::Vec3 position{}, velocity{};
    Math::Vec3 right{1, 0, 0};
};
struct Emitter3D final {
    Math::Vec3 position{}, velocity{};
    float nearMeters = 1, farMeters = 100, gain = 1, pitch = 1, occlusion = 0;
};
struct SpatialMix final { float gain, pan, pitch; };

[[nodiscard]] inline Core::Result<SpatialMix> spatialMix(const Listener3D& listener, const Emitter3D& emitter)
{
    const auto offset = emitter.position - listener.position;
    const float distance = Math::length(offset);
    const float axis = Math::length(listener.right);
    if (!std::isfinite(distance) || !std::isfinite(axis) || axis < 1e-6F || !Math::isFinite(listener.velocity) ||
        !Math::isFinite(emitter.velocity) || !(emitter.nearMeters >= 0 && emitter.farMeters > emitter.nearMeters) ||
        !std::isfinite(emitter.farMeters) || !(emitter.gain >= 0 && emitter.gain <= 1) ||
        !(emitter.occlusion >= 0 && emitter.occlusion <= 1) || !(emitter.pitch >= 0.25F && emitter.pitch <= 4))
        return Core::failure(Core::CoreErrorCode::InvalidArgument);
    const auto direction = distance > 1e-6F ? offset / distance : Math::Vec3{};
    const float attenuation = std::clamp((emitter.farMeters - distance) / (emitter.farMeters - emitter.nearMeters), 0.F, 1.F);
    const auto projected = [&](Math::Vec3 velocity) {
        return 343.F + std::clamp(Math::dot(velocity, direction), -300.F, 300.F);
    };
    const auto pitch = emitter.pitch * projected(listener.velocity) / projected(emitter.velocity);
    if (!std::isfinite(pitch)) return Core::failure(Core::CoreErrorCode::InvalidArgument);
    return SpatialMix{emitter.gain * attenuation * (1.F - emitter.occlusion),
                      std::clamp(Math::dot(listener.right / axis, direction), -1.F, 1.F),
                      std::clamp(pitch, 0.25F, 4.F)};
}

// Owns voice gain (including fade cancellation), pitch and stereo pan.
[[nodiscard]] inline Core::Status spatialize(AudioEngine& engine, AudioVoiceId voice,
                                            const Listener3D& listener, const Emitter3D& emitter)
{
    auto mix = spatialMix(listener, emitter);
    if (!mix) return Core::failure(std::move(mix.error()));
    if (auto status = engine.setVoicePitch(voice, mix->pitch); !status) return status;
    if (auto status = engine.setVoicePan(voice, mix->pan); !status) return status;
    return engine.setVoiceGain(voice, mix->gain);
}
} // namespace Tina::Audio
