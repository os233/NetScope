#pragma once
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <stop_token>

namespace netscope::core {

struct CancelState {
    std::stop_source source;
    std::mutex mu;
    std::condition_variable_any cv;
};

class CancellationToken {
public:
    CancellationToken();
    explicit CancellationToken(std::shared_ptr<CancelState> state);

    void cancel();
    bool is_cancelled() const noexcept;
    std::stop_token stop_token() const noexcept;
    // Returns false if cancelled before the deadline.
    bool wait_for(std::chrono::milliseconds timeout) const;

private:
    std::shared_ptr<CancelState> state_;
};

} // namespace netscope::core
