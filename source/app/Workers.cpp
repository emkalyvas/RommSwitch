#include "app/Workers.hpp"

WorkerPool::WorkerPool(int threads, size_t stackBytes) {
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, stackBytes);
    for (int i = 0; i < threads; ++i) {
        pthread_t t;
        if (pthread_create(&t, &attr, &WorkerPool::entry, this) == 0) threads_.push_back(t);
    }
    pthread_attr_destroy(&attr);
}

WorkerPool::~WorkerPool() { shutdown(); }

void* WorkerPool::entry(void* self) {
    static_cast<WorkerPool*>(self)->loop();
    return nullptr;
}

void WorkerPool::loop() {
    for (;;) {
        std::function<void()> job;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            cv_.wait(lock, [this] { return stopping_ || !jobs_.empty(); });
            if (stopping_) return;
            job = std::move(jobs_.front());
            jobs_.pop_front();
        }
        job();
    }
}

void WorkerPool::submit(std::function<void()> job) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stopping_) return;
        jobs_.push_back(std::move(job));
    }
    cv_.notify_one();
}

void WorkerPool::shutdown() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stopping_ && threads_.empty()) return;
        stopping_ = true;
        jobs_.clear();
    }
    cv_.notify_all();
    for (pthread_t t : threads_) pthread_join(t, nullptr);
    threads_.clear();
}

void MainQueue::post(std::function<void()> fn) {
    std::lock_guard<std::mutex> lock(mutex_);
    pending_.push_back(std::move(fn));
}

void MainQueue::drain() {
    std::vector<std::function<void()>> now;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        now.swap(pending_);
    }
    for (auto& fn : now) fn();
}
