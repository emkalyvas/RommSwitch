#include "ui/Images.hpp"

#include <SDL2/SDL_image.h>

#include <algorithm>

#include "net/Http.hpp"

namespace {

// Covers are drawn at most ~480 px tall; anything bigger only costs memory.
constexpr int MAX_DIM = 720;
constexpr size_t MAX_QUEUE = 48;

SDL_Surface* decode(const std::string& bytes) {
    SDL_RWops* rw = SDL_RWFromConstMem(bytes.data(), static_cast<int>(bytes.size()));
    if (!rw) return nullptr;
    SDL_Surface* raw = IMG_Load_RW(rw, 1);
    if (!raw) return nullptr;
    SDL_Surface* rgba = SDL_ConvertSurfaceFormat(raw, SDL_PIXELFORMAT_ABGR8888, 0);
    SDL_FreeSurface(raw);
    if (!rgba) return nullptr;
    int longest = std::max(rgba->w, rgba->h);
    if (longest <= MAX_DIM) return rgba;
    float scale = static_cast<float>(MAX_DIM) / longest;
    int w = std::max(1, static_cast<int>(rgba->w * scale));
    int h = std::max(1, static_cast<int>(rgba->h * scale));
    SDL_Surface* small = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ABGR8888);
    if (small) {
        SDL_SetSurfaceBlendMode(rgba, SDL_BLENDMODE_NONE);
        SDL_BlitScaled(rgba, nullptr, small, nullptr);
        SDL_FreeSurface(rgba);
        return small;
    }
    return rgba;
}

}  // namespace

ImageCache::ImageCache(SDL_Renderer* renderer, int threads, size_t maxTextures)
    : renderer_(renderer), maxTextures_(maxTextures) {
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 512 * 1024);
    for (int i = 0; i < threads; ++i) {
        pthread_t t;
        if (pthread_create(&t, &attr, &ImageCache::entry, this) == 0) threads_.push_back(t);
    }
    pthread_attr_destroy(&attr);
}

ImageCache::~ImageCache() { shutdown(); }

void ImageCache::setHeaders(HeadersFor headersFor) {
    std::lock_guard<std::mutex> lock(mutex_);
    headersFor_ = std::move(headersFor);
}

void* ImageCache::entry(void* self) {
    static_cast<ImageCache*>(self)->loop();
    return nullptr;
}

void ImageCache::loop() {
    for (;;) {
        std::string url;
        uint64_t gen;
        HeadersFor headersFor;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            cv_.wait(lock, [this] { return stopping_ || !queue_.empty(); });
            if (stopping_) return;
            url = std::move(queue_.back().first);
            gen = queue_.back().second;
            queue_.pop_back();
            headersFor = headersFor_;
        }
        Http::Request req;
        req.url = url;
        req.timeoutSec = 20;
        if (headersFor) req.headers = headersFor(url);
        Http::Response res = Http::send(req);
        SDL_Surface* surface = res.ok() ? decode(res.body) : nullptr;
        std::lock_guard<std::mutex> lock(mutex_);
        done_.push_back({url, surface, gen});
    }
}

SDL_Texture* ImageCache::get(const std::string& url) {
    if (url.empty()) return nullptr;
    auto it = entries_.find(url);
    if (it != entries_.end()) {
        it->second.lastWanted = frame_;
        if (it->second.state == Entry::Queued) {
            // Still wanted: move it to the front of the line.
            std::lock_guard<std::mutex> lock(mutex_);
            auto q = std::find_if(queue_.begin(), queue_.end(), [&](const auto& p) { return p.first == url; });
            if (q != queue_.end() && q + 1 != queue_.end()) {
                auto item = *q;
                queue_.erase(q);
                queue_.push_back(item);
            } else if (q == queue_.end()) {
                it->second.state = Entry::Loading;  // a worker has it
            }
        }
        return it->second.state == Entry::Ready ? it->second.tex : nullptr;
    }
    Entry e;
    e.lastWanted = frame_;
    entries_[url] = e;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        queue_.push_back({url, generation_});
    }
    cv_.notify_one();
    return nullptr;
}

void ImageCache::pump() {
    ++frame_;
    std::vector<Done> done;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        done.swap(done_);
        // Requests that scrolled out of view long ago: forget them, they come back if needed.
        while (queue_.size() > MAX_QUEUE) {
            auto old = queue_.front();
            queue_.pop_front();
            auto it = entries_.find(old.first);
            if (it != entries_.end() && it->second.state == Entry::Queued) entries_.erase(it);
        }
    }
    for (auto& d : done) {
        auto it = entries_.find(d.url);
        if (d.generation != generation_ || it == entries_.end()) {
            if (d.surface) SDL_FreeSurface(d.surface);
            continue;
        }
        if (d.surface) {
            it->second.tex = SDL_CreateTextureFromSurface(renderer_, d.surface);
            SDL_FreeSurface(d.surface);
        }
        if (it->second.tex) {
            SDL_SetTextureScaleMode(it->second.tex, SDL_ScaleModeLinear);
            it->second.state = Entry::Ready;
        } else {
            it->second.state = Entry::Failed;
        }
    }
    // Evict the least recently drawn textures.
    size_t ready = 0;
    for (auto& [url, e] : entries_) ready += e.state == Entry::Ready;
    if (ready > maxTextures_) {
        std::vector<std::pair<uint64_t, std::string>> byAge;
        for (auto& [url, e] : entries_) {
            if (e.state == Entry::Ready) byAge.emplace_back(e.lastWanted, url);
        }
        std::sort(byAge.begin(), byAge.end());
        for (size_t i = 0; i < ready - maxTextures_; ++i) {
            auto it = entries_.find(byAge[i].second);
            SDL_DestroyTexture(it->second.tex);
            entries_.erase(it);
        }
    }
}

void ImageCache::clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    ++generation_;
    queue_.clear();
    for (auto& [url, e] : entries_) {
        if (e.tex) SDL_DestroyTexture(e.tex);
    }
    entries_.clear();
}

void ImageCache::shutdown() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (threads_.empty()) return;
        stopping_ = true;
        queue_.clear();
    }
    cv_.notify_all();
    for (pthread_t t : threads_) pthread_join(t, nullptr);
    threads_.clear();
    for (auto& d : done_) {
        if (d.surface) SDL_FreeSurface(d.surface);
    }
    done_.clear();
    for (auto& [url, e] : entries_) {
        if (e.tex) SDL_DestroyTexture(e.tex);
    }
    entries_.clear();
}
