#pragma once

#include <pthread.h>

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "stream/AudioPlayer.hpp"
#include "stream/VideoDecoder.hpp"

// A native Selkies client for one stream room: the WebSocket, video and sound. Runs the
// connection on its own thread; the screen sends input through send() and draws the
// decoder's newest picture.
class StreamClient {
public:
    enum class Status { Connecting, Streaming, Failed, Closed };

    StreamClient(std::string roomUrl, int width, int height, int fps, bool hardwareDecoding);
    ~StreamClient();

    // Any thread: a text message for the server (input, keys).
    void send(std::string message);

    Status status() const { return status_; }
    std::string error() const;
    VideoDecoder& video() { return video_; }
    // Kilobits per second received, over the last second.
    int kbps() const { return kbps_; }
    // The gamepad index the server lets this connection drive: -2 until it says
    // (AUTH_SUCCESS), -1 when it allows none.
    int padIndex() const { return padIndex_; }

private:
    static void* entry(void* self);
    void run();
    void handleText(const std::string& text, class WsConnection& ws);
    void handleBinary(const std::vector<uint8_t>& data);
    void fail(const std::string& message);

    std::string roomUrl_;
    int width_, height_, fps_;
    VideoDecoder video_;
    std::unique_ptr<AudioPlayer> audio_;

    pthread_t thread_{};
    bool threadStarted_ = false;
    std::atomic<bool> stopping_{false};
    std::atomic<Status> status_{Status::Connecting};
    mutable std::mutex mutex_;
    std::string error_;
    std::vector<std::string> outbox_;

    // Network thread only.
    int lastFrameId_ = -1;
    int lastAckedId_ = -1;
    uint64_t lastFrameAt_ = 0;
    uint64_t lastAckAt_ = 0;
    uint64_t bytesThisSecond_ = 0;
    uint64_t secondStart_ = 0;
    std::atomic<int> kbps_{0};
    std::atomic<int> padIndex_{-2};
    bool started_ = false;
};
