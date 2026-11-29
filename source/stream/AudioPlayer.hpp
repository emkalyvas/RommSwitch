#pragma once

#include <SDL2/SDL.h>

#include <cstddef>
#include <cstdint>

// The stream's sound: Opus packets (48 kHz stereo) decoded with libopus and queued on an
// SDL audio device. The queue is kept short, so sound stays in step with the picture.
class AudioPlayer {
public:
    AudioPlayer();
    ~AudioPlayer();
    AudioPlayer(const AudioPlayer&) = delete;
    AudioPlayer& operator=(const AudioPlayer&) = delete;

    // Any one thread (the stream's network thread).
    void play(const uint8_t* opus, size_t len);
    bool ok() const { return device_ != 0 && decoder_ != nullptr; }

private:
    SDL_AudioDeviceID device_ = 0;
    void* decoder_ = nullptr;  // OpusDecoder*
    bool started_ = false;
};
