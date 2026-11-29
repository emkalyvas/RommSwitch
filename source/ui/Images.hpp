#pragma once

#include <SDL2/SDL.h>
#include <pthread.h>

#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

// Cover art, loaded off the UI thread. Workers download and decode (newest request first,
// so what is on screen now wins over what scrolled past); the UI thread turns finished
// surfaces into textures and evicts the least recently drawn ones.
class ImageCache {
public:
    using HeadersFor = std::function<std::vector<std::string>(const std::string& url)>;

    ImageCache(SDL_Renderer* renderer, int threads, size_t maxTextures);
    ~ImageCache();

    // Headers (the bearer token) for a URL; set when the signed-in server changes.
    void setHeaders(HeadersFor headersFor);

    // The texture for `url`, or null while it loads or when it failed. Requests it if new.
    SDL_Texture* get(const std::string& url);

    // UI thread, once per frame.
    void pump();
    void clear();
    void shutdown();

private:
    struct Entry {
        enum State { Queued, Loading, Ready, Failed } state = Queued;
        SDL_Texture* tex = nullptr;
        uint64_t lastWanted = 0;
    };
    struct Done {
        std::string url;
        SDL_Surface* surface;
        uint64_t generation;
    };

    static void* entry(void* self);
    void loop();

    SDL_Renderer* renderer_;
    size_t maxTextures_;
    uint64_t frame_ = 0;
    uint64_t generation_ = 0;  // bumped by clear(), so stale results are dropped

    std::unordered_map<std::string, Entry> entries_;  // UI thread only

    std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<std::pair<std::string, uint64_t>> queue_;  // url, generation
    std::vector<Done> done_;
    HeadersFor headersFor_;
    bool stopping_ = false;
    std::vector<pthread_t> threads_;
};
