#pragma once
#include "CancellationToken.hpp"
#include <cstddef>
#include <deque>
#include <exception>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace netscope::core {

class TaskScheduler {
public:
    explicit TaskScheduler(std::size_t max_concurrency);
    ~TaskScheduler();

    TaskScheduler(const TaskScheduler&) = delete;
    TaskScheduler& operator=(const TaskScheduler&) = delete;

    void submit(std::function<void(const CancellationToken&)> task);
    // Blocks until all submitted tasks finish, or the caller token cancels (then requests worker cancellation).
    void wait(const CancellationToken& token);
    std::size_t active_count() const;
    std::size_t max_concurrency() const noexcept { return max_concurrency_; }

private:
    void worker_loop();
    void stop_and_join();

    std::size_t max_concurrency_;
    mutable std::mutex mu_;
    std::condition_variable cv_;
    std::condition_variable_any done_;
    std::exception_ptr failure_;
    std::deque<std::function<void(const CancellationToken&)>> queue_;
    std::vector<std::thread> workers_;
    std::size_t active_ = 0;
    bool stopping_ = false;
    CancellationToken worker_token_;
};

} // namespace netscope::core
