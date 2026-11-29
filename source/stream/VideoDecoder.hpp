#pragma once

#include <pthread.h>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

// A decoded picture, ready for an SDL texture: NV12 (hardware decoder) or I420 (software).
struct VideoPicture {
    enum class Format { NV12, I420 } format = Format::NV12;
    int width = 0, height = 0;
    std::vector<uint8_t> planes[3];
    int pitches[3] = {0, 0, 0};
};

// Decodes the stream's H.264 (or H.265) on its own thread with FFmpeg: the Switch's NVDEC
// hardware decoder (nvtegra) when it opens, else FFmpeg's software decoder. Only the
// newest picture is kept: the screen always shows the latest frame.
class VideoDecoder {
public:
    explicit VideoDecoder(bool allowHardware = true);
    ~VideoDecoder();

    // Any thread. `codec` is the wire codec id (1 H.264, 5 H.265).
    void submit(int codec, bool key, const uint8_t* data, size_t len);
    // UI thread: swaps in the newest picture when there is one.
    bool take(VideoPicture& out);

    bool hardware() const { return hardware_; }
    std::string error() const;
    // Pictures decoded per second, over the last second.
    int fps() const { return fps_; }

private:
    struct Packet {
        int codec;
        bool key;
        std::vector<uint8_t> data;
    };
    static void* entry(void* self);
    void loop();
    bool open(int codec, bool tryHardware);
    void closeCodec();
    void decode(const Packet& p);

    pthread_t thread_{};
    bool threadStarted_ = false;
    std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<Packet> queue_;
    bool stopping_ = false;

    std::mutex pictureMutex_;
    VideoPicture picture_;
    bool fresh_ = false;

    // Decoder thread only.
    void* ctx_ = nullptr;     // AVCodecContext*
    void* hwDevice_ = nullptr;  // AVBufferRef*
    void* frame_ = nullptr;   // AVFrame*
    void* swFrame_ = nullptr;  // AVFrame*
    void* packet_ = nullptr;   // AVPacket*
    int codec_ = 0;
    std::atomic<bool> waitingForKey_{true};  // set by submit() when it drops packets
    int hwFailures_ = 0;
    bool allowHardware_ = true;
    bool loggedFirstPicture_ = false;
    std::atomic<bool> hardware_{false};
    mutable std::mutex errorMutex_;
    std::string error_;
    std::atomic<int> fps_{0};
    int framesThisSecond_ = 0;
    uint64_t secondStart_ = 0;
};
