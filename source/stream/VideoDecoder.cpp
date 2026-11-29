#include "stream/VideoDecoder.hpp"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/hwcontext.h>
#include <libavutil/imgutils.h>
}

#include <switch.h>

#include <cstring>

#include "app/Log.hpp"

namespace {

constexpr size_t MAX_QUEUE = 30;

uint64_t nowMs() { return armTicksToNs(armGetSystemTick()) / 1000000; }

AVPixelFormat pickHardware(AVCodecContext*, const AVPixelFormat* formats) {
    for (const AVPixelFormat* f = formats; *f != AV_PIX_FMT_NONE; ++f) {
        if (*f == AV_PIX_FMT_NVTEGRA) return *f;
    }
    return formats[0];
}

void copyPlane(std::vector<uint8_t>& dst, int& dstPitch, const uint8_t* src, int srcPitch, int rowBytes, int rows) {
    dstPitch = rowBytes;
    dst.resize(static_cast<size_t>(rowBytes) * rows);
    for (int y = 0; y < rows; ++y) std::memcpy(dst.data() + static_cast<size_t>(y) * rowBytes, src + static_cast<size_t>(y) * srcPitch, rowBytes);
}

}  // namespace

VideoDecoder::VideoDecoder(bool allowHardware) : allowHardware_(allowHardware) {
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 512 * 1024);
    threadStarted_ = pthread_create(&thread_, &attr, &VideoDecoder::entry, this) == 0;
    pthread_attr_destroy(&attr);
}

VideoDecoder::~VideoDecoder() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopping_ = true;
    }
    cv_.notify_all();
    if (threadStarted_) pthread_join(thread_, nullptr);
}

std::string VideoDecoder::error() const {
    std::lock_guard<std::mutex> lock(errorMutex_);
    return error_;
}

void VideoDecoder::submit(int codec, bool key, const uint8_t* data, size_t len) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        // Fallen behind: a key frame lets everything before it go.
        if (key && queue_.size() > 2) queue_.clear();
        if (queue_.size() >= MAX_QUEUE) {
            queue_.clear();
            waitingForKey_ = true;  // can't decode deltas without what was dropped
        }
        queue_.push_back({codec, key, std::vector<uint8_t>(data, data + len)});
    }
    cv_.notify_one();
}

bool VideoDecoder::take(VideoPicture& out) {
    std::lock_guard<std::mutex> lock(pictureMutex_);
    if (!fresh_) return false;
    std::swap(out, picture_);
    fresh_ = false;
    return true;
}

void* VideoDecoder::entry(void* self) {
    static_cast<VideoDecoder*>(self)->loop();
    return nullptr;
}

void VideoDecoder::loop() {
    frame_ = av_frame_alloc();
    swFrame_ = av_frame_alloc();
    packet_ = av_packet_alloc();
    for (;;) {
        Packet p;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            cv_.wait(lock, [this] { return stopping_ || !queue_.empty(); });
            if (stopping_) break;
            p = std::move(queue_.front());
            queue_.pop_front();
        }
        if (p.codec != codec_ || !ctx_) {
            if (!p.key) continue;  // a decoder starts on a key frame
            if (!open(p.codec, allowHardware_ && hwFailures_ < 3) && !open(p.codec, false)) continue;
        }
        if (waitingForKey_ && !p.key) continue;
        waitingForKey_ = false;
        decode(p);
    }
    closeCodec();
    av_frame_free(reinterpret_cast<AVFrame**>(&frame_));
    av_frame_free(reinterpret_cast<AVFrame**>(&swFrame_));
    av_packet_free(reinterpret_cast<AVPacket**>(&packet_));
}

bool VideoDecoder::open(int codec, bool tryHardware) {
    closeCodec();
    const AVCodec* c = avcodec_find_decoder(codec == 5 ? AV_CODEC_ID_HEVC : AV_CODEC_ID_H264);
    if (!c) {
        std::lock_guard<std::mutex> lock(errorMutex_);
        error_ = codec == 5 ? "This build can't decode H.265." : "This build can't decode H.264.";
        return false;
    }
    auto* ctx = avcodec_alloc_context3(c);
    ctx->flags |= AV_CODEC_FLAG_LOW_DELAY;
    ctx->flags2 |= AV_CODEC_FLAG2_FAST;
    bool hw = false;
    if (tryHardware) {
        AVBufferRef* dev = nullptr;
        if (av_hwdevice_ctx_create(&dev, AV_HWDEVICE_TYPE_NVTEGRA, nullptr, nullptr, 0) == 0) {
            ctx->hw_device_ctx = av_buffer_ref(dev);
            ctx->get_format = pickHardware;
            hwDevice_ = dev;
            hw = true;
        }
    }
    if (!hw) {
        ctx->thread_count = 3;
        ctx->thread_type = FF_THREAD_SLICE;  // frame threading adds a frame of latency per thread
    }
    if (avcodec_open2(ctx, c, nullptr) < 0) {
        avcodec_free_context(&ctx);
        if (hwDevice_) av_buffer_unref(reinterpret_cast<AVBufferRef**>(&hwDevice_));
        return false;
    }
    ctx_ = ctx;
    codec_ = codec;
    hardware_ = hw;
    Log::line("video: %s decoder open, %s", codec == 5 ? "H.265" : "H.264", hw ? "hardware (NVDEC)" : "software");
    return true;
}

void VideoDecoder::closeCodec() {
    if (ctx_) avcodec_free_context(reinterpret_cast<AVCodecContext**>(&ctx_));
    if (hwDevice_) av_buffer_unref(reinterpret_cast<AVBufferRef**>(&hwDevice_));
    ctx_ = nullptr;
    hwDevice_ = nullptr;
    codec_ = 0;
}

void VideoDecoder::decode(const Packet& p) {
    auto* ctx = static_cast<AVCodecContext*>(ctx_);
    auto* pkt = static_cast<AVPacket*>(packet_);
    auto* frame = static_cast<AVFrame*>(frame_);
    auto* sw = static_cast<AVFrame*>(swFrame_);
    pkt->data = const_cast<uint8_t*>(p.data.data());
    pkt->size = static_cast<int>(p.data.size());
    if (p.key) pkt->flags |= AV_PKT_FLAG_KEY;
    else pkt->flags &= ~AV_PKT_FLAG_KEY;
    int sent = avcodec_send_packet(ctx, pkt);
    if (sent < 0) {
        Log::line("video: decode error %d (%s)", sent, hardware_ ? "hardware" : "software");
        if (hardware_ && ++hwFailures_ >= 3) closeCodec();  // reopen in software on the next key frame
        waitingForKey_ = true;
        return;
    }
    while (avcodec_receive_frame(ctx, frame) == 0) {
        AVFrame* src = frame;
        if (frame->format == AV_PIX_FMT_NVTEGRA) {
            av_frame_unref(sw);
            if (av_hwframe_transfer_data(sw, frame, 0) < 0) {
                av_frame_unref(frame);
                if (++hwFailures_ >= 3) closeCodec();
                waitingForKey_ = true;
                return;
            }
            src = sw;
        }
        VideoPicture pic;
        pic.width = src->width;
        pic.height = src->height;
        if (src->format == AV_PIX_FMT_NV12) {
            pic.format = VideoPicture::Format::NV12;
            copyPlane(pic.planes[0], pic.pitches[0], src->data[0], src->linesize[0], src->width, src->height);
            copyPlane(pic.planes[1], pic.pitches[1], src->data[1], src->linesize[1], (src->width + 1) / 2 * 2,
                      (src->height + 1) / 2);
        } else if (src->format == AV_PIX_FMT_YUV420P || src->format == AV_PIX_FMT_YUVJ420P) {
            pic.format = VideoPicture::Format::I420;
            copyPlane(pic.planes[0], pic.pitches[0], src->data[0], src->linesize[0], src->width, src->height);
            copyPlane(pic.planes[1], pic.pitches[1], src->data[1], src->linesize[1], (src->width + 1) / 2, (src->height + 1) / 2);
            copyPlane(pic.planes[2], pic.pitches[2], src->data[2], src->linesize[2], (src->width + 1) / 2, (src->height + 1) / 2);
        } else {
            std::lock_guard<std::mutex> lock(errorMutex_);
            error_ = std::string("Unsupported picture format: ") + std::to_string(src->format);
            av_frame_unref(frame);
            continue;
        }
        av_frame_unref(frame);
        if (!loggedFirstPicture_) {
            loggedFirstPicture_ = true;
            Log::line("video: first picture %dx%d, %s", pic.width, pic.height,
                      pic.format == VideoPicture::Format::NV12 ? "NV12" : "I420");
        }
        {
            std::lock_guard<std::mutex> lock(pictureMutex_);
            picture_ = std::move(pic);
            fresh_ = true;
        }
        ++framesThisSecond_;
        uint64_t now = nowMs();
        if (now - secondStart_ >= 1000) {
            fps_ = framesThisSecond_;
            framesThisSecond_ = 0;
            secondStart_ = now;
        }
    }
}
