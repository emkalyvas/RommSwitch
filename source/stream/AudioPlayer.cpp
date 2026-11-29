#include "stream/AudioPlayer.hpp"

#include <opus/opus.h>

namespace {
constexpr int RATE = 48000;
constexpr int CHANNELS = 2;
constexpr int BYTES_PER_MS = RATE / 1000 * CHANNELS * 2;
// Start playing once this much is queued; drop the queue when it grows past the cap.
constexpr Uint32 START_MS = 40;
constexpr Uint32 MAX_MS = 160;
}  // namespace

AudioPlayer::AudioPlayer() {
    int err = 0;
    decoder_ = opus_decoder_create(RATE, CHANNELS, &err);
    if (err != OPUS_OK) decoder_ = nullptr;
    SDL_AudioSpec want = {};
    want.freq = RATE;
    want.format = AUDIO_S16SYS;
    want.channels = CHANNELS;
    want.samples = 1024;
    SDL_AudioSpec have = {};
    device_ = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
}

AudioPlayer::~AudioPlayer() {
    if (device_) SDL_CloseAudioDevice(device_);
    if (decoder_) opus_decoder_destroy(static_cast<OpusDecoder*>(decoder_));
}

void AudioPlayer::play(const uint8_t* opus, size_t len) {
    if (!ok() || len == 0) return;
    opus_int16 pcm[5760 * CHANNELS];  // 120 ms, Opus's largest frame
    int samples = opus_decode(static_cast<OpusDecoder*>(decoder_), opus, static_cast<opus_int32>(len), pcm, 5760, 0);
    if (samples <= 0) return;
    Uint32 queued = SDL_GetQueuedAudioSize(device_);
    if (queued > MAX_MS * BYTES_PER_MS) SDL_ClearQueuedAudio(device_);  // fell behind: catch up at once
    SDL_QueueAudio(device_, pcm, static_cast<Uint32>(samples * CHANNELS * 2));
    if (!started_ && SDL_GetQueuedAudioSize(device_) >= START_MS * BYTES_PER_MS) {
        SDL_PauseAudioDevice(device_, 0);
        started_ = true;
    }
}
