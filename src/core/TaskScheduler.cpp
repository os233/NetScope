#include "TaskScheduler.hpp"
#include <algorithm>
#include <utility>

namespace netscope::core {

TaskScheduler::TaskScheduler(std::size_t max_concurrency)
    : max_concurrency_(std::max<std::size_t>(1, max_concurrency)) {
    workers_.reserve(max_concurrency_);
    try {
        for (std::size_t i = 0; i < max_concurrency_; ++i) {
            workers_.emplace_back([this] { worker_loop(); });
        }
    } catch (...) {
        stop_and_join();
        throw;
    }
}

TaskScheduler::~TaskScheduler() {
    stop_and_join();
}

void TaskScheduler::stop_and_join() {
    {
        std::lock_guard<std::mutex> lock(mu_);
        stopping_ = true;
    }
    worker_token_.cancel();
    cv_.notify_all();
    for (auto& t : workers_) {
        if (t.joinable()) t.join();
    }
}

void TaskScheduler::submit(std::function<void(const CancellationToken&)> task) {
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (stopping_) return;
        queue_.push_back(std::move(task));
    }
    cv_.notify_one();
}

void TaskScheduler::wait(const CancellationToken& token) {
    std::unique_lock<std::mutex> lock(mu_);
    done_.wait(lock, token.stop_token(), [&] {
        return stopping_ || (queue_.empty() && active_ == 0);
    });
    if (!stopping_ && !token.is_cancelled()) return;
    stopping_ = true;
    auto failure = failure_;
    lock.unlock();
    worker_token_.cancel();
    cv_.notify_all();
    if (failure) std::rethrow_exception(failure);
}

std::size_t TaskScheduler::active_count() const {
    std::lock_guard<std::mutex> lock(mu_);
    return active_;
}

void TaskScheduler::worker_loop() {
    for (;;) {
        std::function<void(const CancellationToken&)> task;
        {
            std::unique_lock<std::mutex> lock(mu_);
            cv_.wait(lock, [&] { return stopping_ || !queue_.empty(); });
            if (stopping_) return;
            task = std::move(queue_.front());
            queue_.pop_front();
            ++active_;
        }
        try {
            task(worker_token_);
        } catch (...) {
            std::lock_guard<std::mutex> lock(mu_);
            if (!failure_) failure_ = std::current_exception();
            stopping_ = true;
        }
        {
            std::lock_guard<std::mutex> lock(mu_);
            --active_;
            if (stopping_ || (queue_.empty() && active_ == 0)) done_.notify_all();
        }
    }
}

} // namespace netscope::core
