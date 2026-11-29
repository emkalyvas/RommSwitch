#pragma once

#include <pthread.h>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <vector>

// A small pool of worker threads for network and disk work. Threads get an explicit,
// generous stack: TLS handshakes and JSON parsing need more than the default.
class WorkerPool {
public:
    WorkerPool(int threads, size_t stackBytes = 512 * 1024);
    ~WorkerPool();

    void submit(std::function<void()> job);
    // Drops queued jobs and joins the threads once running jobs return.
    void shutdown();

private:
    static void* entry(void* self);
    void loop();

    std::vector<pthread_t> threads_;
    std::deque<std::function<void()>> jobs_;
    std::mutex mutex_;
    std::condition_variable cv_;
    bool stopping_ = false;
};

// Callbacks for the UI thread: workers post, the main loop drains once per frame.
class MainQueue {
public:
    void post(std::function<void()> fn);
    void drain();

private:
    std::mutex mutex_;
    std::vector<std::function<void()>> pending_;
};
