#include <tina/audio/EncodedPcmStreamer.hpp>
#include <tina/audio/AudioErrors.hpp>

#include <algorithm>
#include <array>
#include <condition_variable>
#include <mutex>
#include <utility>
#include <vector>

namespace Tina::Audio {

struct EncodedPcmStreamer::Shared final {
    struct Chunk final {
        std::vector<float> pcm;
        Core::usize frames = 0;
    };
    // The worker fills the free tail. The owner holds the head until the mixer
    // copies its final frame. Neither side allocates or moves chunks in flight.
    std::array<Chunk, 4> chunks{};
    std::mutex mutex{};
    std::condition_variable cv{};
    Core::usize head = 0;
    Core::usize count = 0;
    Core::usize offset = 0;
    bool stop = false;
    bool failed = false;
    bool eof = false;
    AudioDecoder decoder{};
    Core::u64 loopStart = 0;
    Core::u64 loopEnd = 0;
    Core::usize chunkFrames = 0;
    Core::u32 channels = 0;
};

void EncodedPcmStreamer::decodeLoop(const std::shared_ptr<Shared>& shared)
{
    auto& s = *shared;
    for (;;)
    {
        std::unique_lock lock(s.mutex);
        s.cv.wait(lock, [&] { return s.stop || s.count < s.chunks.size(); });
        if (s.stop) { return; }
        auto& chunk = s.chunks[(s.head + s.count) % s.chunks.size()];
        lock.unlock();
        chunk.frames = 0;
        bool failed = false;
        bool eof = false;
        while (chunk.frames < s.chunkFrames)
        {
            auto wanted = s.chunkFrames - chunk.frames;
            if (s.loopEnd != 0)
            {
                if (s.decoder.cursorFrame() == s.loopEnd)
                {
                    if (!s.decoder.seekFrame(s.loopStart)) { failed = true; break; }
                    std::lock_guard check(s.mutex);
                    if (s.stop) { return; }
                }
                wanted = static_cast<Core::usize>((std::min<Core::u64>)(wanted, s.loopEnd - s.decoder.cursorFrame()));
            }
            auto frames = s.decoder.readPcm(std::span<float>{chunk.pcm}.subspan(
                chunk.frames * s.channels, wanted * s.channels));
            if (!frames || *frames == 0)
            {
                // An early EOF must not spin seeking an unreachable loop.
                failed = !frames || s.loopEnd != 0;
                eof = !failed;
                break;
            }
            chunk.frames += static_cast<Core::usize>(*frames);
        }
        lock.lock();
        if (s.stop) { return; }
        if (chunk.frames != 0) { ++s.count; }
        s.failed = failed;
        s.eof = eof;
        lock.unlock();
        s.cv.notify_all();
        if (failed || eof) { return; }
    }
}


EncodedPcmStreamer::EncodedPcmStreamer() noexcept = default;

EncodedPcmStreamer::EncodedPcmStreamer(EncodedPcmStreamer&& other) noexcept
    : m_engine(other.m_engine), m_voice(other.m_voice), m_shared(std::move(other.m_shared)),
      m_thread(std::move(other.m_thread)), m_finished(other.m_finished)
{
    other.m_engine = nullptr;
    other.m_voice = {};
}

EncodedPcmStreamer& EncodedPcmStreamer::operator=(EncodedPcmStreamer&& other) noexcept
{
    if (this == &other)
    {
        return *this;
    }
    stopDecodeThread();
    m_engine = other.m_engine;
    m_voice = other.m_voice;
    m_shared = std::move(other.m_shared);
    m_thread = std::move(other.m_thread);
    m_finished = other.m_finished;
    other.m_engine = nullptr;
    other.m_voice = {};
    return *this;
}

EncodedPcmStreamer::~EncodedPcmStreamer()
{
    stopDecodeThread();
}

void EncodedPcmStreamer::stopDecodeThread() noexcept
{
    if (m_shared)
    {
        {
            std::lock_guard lock(m_shared->mutex);
            m_shared->stop = true;
        }
        m_shared->cv.notify_all();
    }
    if (m_thread.joinable())
    {
        m_thread.join();
    }
}

bool EncodedPcmStreamer::finished() const noexcept
{
    return !m_shared || m_finished;
}

Core::Result<EncodedPcmStreamer> EncodedPcmStreamer::Start(
    AudioEngine& engine, std::span<const std::byte> encoded, EncodedPcmStreamDesc desc) noexcept
try
{
    if (encoded.empty() || encoded.data() == nullptr || desc.bufferCapacityFrames < AudioPcmStreamMinBufferFrames ||
        desc.decodeChunkFrames == 0)
    {
        return Core::failure(AudioErrorCode::InvalidConfiguration,
                             "EncodedPcmStreamer requires encoded bytes and a valid stream buffer");
    }
    if ((desc.play.loopMode != AudioLoopMode::Once && desc.play.loopMode != AudioLoopMode::Loop) ||
        (desc.play.loopMode == AudioLoopMode::Once &&
         (desc.play.loopStartFrame != 0 || desc.play.loopEndFrame != 0)))
    {
        return Core::failure(AudioErrorCode::InvalidConfiguration, "Invalid encoded playback loop settings");
    }
    auto probe = AudioDecoder::open(encoded);
    if (!probe) { return Core::failure(std::move(probe.error())); }
    if (probe->channels() == 0 || probe->channels() > AudioPcmStreamMaxChannels)
    {
        return Core::failure(AudioErrorCode::NotSupported, "EncodedPcmStreamer channel count is unsupported");
    }
    const auto sourceFrames = desc.sourceFrameCount != 0 ? desc.sourceFrameCount : probe->frameCount();
    const auto loopEnd = desc.play.loopEndFrame != 0 ? desc.play.loopEndFrame : sourceFrames;
    if (desc.play.loopMode == AudioLoopMode::Loop &&
        (loopEnd <= desc.play.loopStartFrame || (sourceFrames != 0 && loopEnd > sourceFrames) ||
         (probe->frameCount() != 0 && loopEnd > probe->frameCount())))
    {
        return Core::failure(AudioErrorCode::InvalidConfiguration,
                             "EncodedPcmStreamer loop range is empty or past the clip");
    }

    const AudioPcmStreamDesc streamDesc{.channels = probe->channels(), .sampleRate = probe->sampleRate(),
                                        .bufferCapacityFrames = desc.bufferCapacityFrames};
    if (auto status = engine.validatePcmStream(streamDesc); !status)
    {
        return Core::failure(std::move(status.error()));
    }
    EncodedPcmStreamer streamer;
    streamer.m_shared = std::make_shared<Shared>();
    auto& s = *streamer.m_shared;
    s.loopStart = desc.play.loopStartFrame;
    s.loopEnd = desc.play.loopMode == AudioLoopMode::Loop ? loopEnd : 0;
    s.channels = probe->channels();
    s.decoder = std::move(*probe);
    s.chunkFrames = (std::min)(desc.decodeChunkFrames, desc.bufferCapacityFrames);
    for (auto& chunk : s.chunks)
    {
        if (s.chunkFrames > chunk.pcm.max_size() / s.channels)
        {
            return Core::failure(AudioErrorCode::CapacityExceeded, "Encoded stream chunk is too large");
        }
        chunk.pcm.resize(s.chunkFrames * s.channels);
    }
    try
    {
        streamer.m_thread = std::thread{&EncodedPcmStreamer::decodeLoop, streamer.m_shared};
    }
    catch (...)
    {
        return Core::failure(AudioErrorCode::ConstructionFailed, "Could not start audio decode thread");
    }
    std::unique_lock lock(s.mutex);
    s.cv.wait(lock, [&] { return s.failed || s.eof || s.count != 0; });
    if (s.failed || s.count == 0)
    {
        return Core::failure(AudioErrorCode::DecodeFailed, "Could not decode the first audio chunk");
    }
    // Publish only after prefill. The first chunk always fits an empty ring.
    const auto& first = s.chunks[s.head];
    auto voice = engine.startPcmStream(streamDesc, desc.bus,
                                       {.frames = first.pcm.data(), .frameCount = first.frames});
    if (!voice) { return Core::failure(std::move(voice.error())); }
    streamer.m_engine = &engine;
    streamer.m_voice = *voice;
    s.head = (s.head + 1) % s.chunks.size();
    --s.count;
    lock.unlock();
    s.cv.notify_one();
    return streamer;
}
catch (const std::bad_alloc&)
{
    return Core::failure(Core::CoreErrorCode::OutOfMemory, "EncodedPcmStreamer allocation failed");
}

Core::Status EncodedPcmStreamer::pump() noexcept
{
    if (m_engine == nullptr || !m_voice.hasValue() || !m_shared)
    {
        return Core::failure(AudioErrorCode::InvalidConfiguration, "EncodedPcmStreamer is not started");
    }
    if (m_finished) { return Core::success(); }
    auto state = m_engine->pcmStreamState(m_voice);
    if (!state && state.error().code != AudioErrorCode::StaleVoice) { return Core::failure(std::move(state.error())); }
    if (!state || state->stopPending || state->cancelPending || state->terminalCompletionPending || state->eofSignaled)
    {
        stopDecodeThread();
        m_finished = true;
        return Core::success();
    }
    auto& s = *m_shared;
    auto available = state->capacityFrames - state->bufferedFrames;
    for (Core::usize fill = 0; fill <= s.chunks.size(); ++fill)
    {
        std::unique_lock lock(s.mutex);
        if (s.count == 0)
        {
            if (s.failed)
            {
                lock.unlock();
                if (auto status = cancel(); !status) { return status; }
                return Core::failure(AudioErrorCode::DecodeFailed, "Encoded audio decode failed");
            }
            if (!s.eof) { break; }
            lock.unlock();
            auto status = m_engine->signalPcmStreamEof(m_voice);
            m_finished = static_cast<bool>(status);
            return status;
        }
        if (available == 0 || fill == s.chunks.size()) { break; }
        const auto& chunk = s.chunks[s.head];
        const auto n = (std::min)(available, chunk.frames - s.offset);
        lock.unlock();
        auto status = m_engine->submitPcmStreamFrames(m_voice, {
            .frames = chunk.pcm.data() + s.offset * s.channels, .frameCount = n});
        if (!status) { return status; }
        available -= n;
        s.offset += n;
        if (s.offset == chunk.frames)
        {
            lock.lock();
            s.offset = 0;
            s.head = (s.head + 1) % s.chunks.size();
            --s.count;
            lock.unlock();
            s.cv.notify_one();
        }
    }
    return Core::success();
}

Core::Status EncodedPcmStreamer::cancel() noexcept
{
    if (!m_engine || !m_shared) { return Core::success(); }
    auto state = m_engine->pcmStreamState(m_voice);
    if (!state && state.error().code != AudioErrorCode::StaleVoice) { return Core::failure(std::move(state.error())); }
    if (state && !state->stopPending && !state->cancelPending && !state->terminalCompletionPending)
    {
        if (auto status = m_engine->cancelPcmStream(m_voice); !status) { return status; }
    }
    stopDecodeThread();
    m_finished = true;
    return Core::success();
}

} // namespace Tina::Audio
