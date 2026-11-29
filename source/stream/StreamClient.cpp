#include "stream/StreamClient.hpp"

#include <switch.h>

#include "app/Log.hpp"
#include "core/ApiError.hpp"
#include "core/Selkies.hpp"
#include "stream/WsConnection.hpp"

namespace {

uint64_t nowMs() { return armTicksToNs(armGetSystemTick()) / 1000000; }

constexpr uint64_t ACK_EVERY_MS = 50;       // as the web client's backpressure tick
constexpr uint64_t ACK_HEARTBEAT_MS = 1000;  // an unchanged id is re-sent this often

}  // namespace

StreamClient::StreamClient(std::string roomUrl, int width, int height, int fps, bool hardwareDecoding)
    : roomUrl_(std::move(roomUrl)), width_(width), height_(height), fps_(fps), video_(hardwareDecoding) {
    audio_ = std::make_unique<AudioPlayer>();
    if (!audio_->ok()) Log::line("audio: no device (%s)", SDL_GetError());
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 512 * 1024);
    threadStarted_ = pthread_create(&thread_, &attr, &StreamClient::entry, this) == 0;
    pthread_attr_destroy(&attr);
}

StreamClient::~StreamClient() {
    stopping_ = true;
    if (threadStarted_) pthread_join(thread_, nullptr);
}

std::string StreamClient::error() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return error_;
}

void StreamClient::send(std::string message) {
    std::lock_guard<std::mutex> lock(mutex_);
    outbox_.push_back(std::move(message));
}

void StreamClient::fail(const std::string& message) {
    Log::line("stream: failed: %s", message.c_str());
    {
        std::lock_guard<std::mutex> lock(mutex_);
        error_ = message;
    }
    status_ = Status::Failed;
}

void* StreamClient::entry(void* self) {
    static_cast<StreamClient*>(self)->run();
    return nullptr;
}

void StreamClient::run() {
    auto room = Selkies::parseRoom(roomUrl_);
    if (!room) {
        fail("RomM sent a stream address RommSwitch can't use.");
        return;
    }
    WsConnection ws;
    try {
        ws.connect(room->socketUrl(), room->origin, "RommSwitch");
    } catch (const ApiException& e) {
        fail(e.error.message());
        return;
    }
    Log::line("stream: connected to %s", room->basePath.c_str());
    ws.sendText(Selkies::settingsMessage(width_, height_, fps_));

    try {
        while (!stopping_) {
            if (!ws.pump(4)) {
                if (!stopping_) fail("The stream connection closed.");
                break;
            }
            while (auto m = ws.next()) {
                switch (m->opcode) {
                    case WebSocket::Text:
                        handleText(std::string(m->payload.begin(), m->payload.end()), ws);
                        break;
                    case WebSocket::Binary:
                        handleBinary(m->payload);
                        break;
                    case WebSocket::Ping:
                        ws.sendPong(m->payload);
                        break;
                    case WebSocket::Close:
                        if (!stopping_) fail("The stream server closed the connection.");
                        stopping_ = true;
                        break;
                    default:
                        break;
                }
            }
            if (status_ == Status::Failed) break;

            std::vector<std::string> out;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                out.swap(outbox_);
            }
            for (const auto& msg : out) ws.sendText(msg);

            // Frame acks pace the server to what this client keeps up with.
            uint64_t now = nowMs();
            if (lastFrameId_ >= 0 && now - lastAckAt_ >= ACK_EVERY_MS &&
                (lastFrameId_ != lastAckedId_ || now - lastAckAt_ >= ACK_HEARTBEAT_MS)) {
                ws.sendText(Selkies::frameAck(static_cast<uint16_t>(lastFrameId_), static_cast<int>(now - lastFrameAt_)));
                lastAckedId_ = lastFrameId_;
                lastAckAt_ = now;
            }
            if (now - secondStart_ >= 1000) {
                kbps_ = static_cast<int>(bytesThisSecond_ * 8 / 1000);
                bytesThisSecond_ = 0;
                secondStart_ = now;
            }
        }
    } catch (const std::exception& e) {
        fail(std::string("The stream broke off: ") + e.what());
    }
    ws.close();
    if (status_ != Status::Failed) status_ = Status::Closed;
}

void StreamClient::handleText(const std::string& text, WsConnection& ws) {
    if (text.rfind("KILL", 0) == 0) {
        std::string why = text.size() > 5 ? text.substr(5) : "the server ended the stream";
        fail("The stream was closed: " + why);
        return;
    }
    if (auto auth = Selkies::parseAuthSuccess(text)) {
        padIndex_ = auth->padIndex();
        Log::line("stream: role %s, gamepad index %d", auth->role.c_str(), auth->padIndex());
        return;
    }
    if (text == "PAGE_VISIBILITY") {
        ws.sendText("PAGE_SHOWN");
        return;
    }
    if (text.rfind("MODE ", 0) == 0) {
        if (text != "MODE websockets") fail("The stream server isn't in WebSockets mode (" + text.substr(5) + ").");
        return;
    }
    // The server sends its settings after MODE; ask for picture and sound then.
    if (!started_ && text.find("\"server_settings\"") != std::string::npos) {
        started_ = true;
        ws.sendText("START_VIDEO");
        ws.sendText("START_AUDIO");
        return;
    }
    // Cursor, stats, clipboard and display messages don't matter to a game stream.
}

void StreamClient::handleBinary(const std::vector<uint8_t>& data) {
    bytesThisSecond_ += data.size();
    switch (Selkies::kindOf(data.data(), data.size())) {
        case Selkies::Kind::Video:
            if (auto f = Selkies::parseVideo(data.data(), data.size())) {
                if (lastFrameId_ < 0)
                    Log::line("stream: first video frame, codec %d, %dx%d, key %d", f->codec, f->width, f->height, f->key ? 1 : 0);
                lastFrameId_ = f->frameId;
                lastFrameAt_ = nowMs();
                if (f->len > 0) video_.submit(f->codec, f->key, f->data, f->len);
                status_ = Status::Streaming;
            }
            break;
        case Selkies::Kind::Audio:
            if (auto a = Selkies::parseAudio(data.data(), data.size())) {
                if (!a->quiet && a->len > 0) audio_->play(a->data, a->len);
            }
            break;
        default:
            break;  // JPEG stripes (we ask for H.264) and padding
    }
}
