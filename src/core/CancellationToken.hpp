#pragma once
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>

namespace netscope::core {

struct CancelState {
    std::atomic<bool> cancelled{false};
    std::mutex mu;
    std::condition_variable cv;
};

class CancellationToken {
public:
    CancellationToken();
    explicit CancellationToken(std::shared_ptr<CancelState> state);

    void cancel();
    bool is_cancelled() const noexcept;
    // Returns false if cancelled before the deadline.
    bool wait_for(std::chrono::milliseconds timeout) const;

private:
    std::shared_ptr<CancelState> state_;
};

} // namespace netscope::core
