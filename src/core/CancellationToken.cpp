#include "CancellationToken.hpp"

namespace netscope::core {

CancellationToken::CancellationToken() : state_(std::make_shared<CancelState>()) {}
CancellationToken::CancellationToken(std::shared_ptr<CancelState> state) : state_(std::move(state)) {}

void CancellationToken::cancel() {
    if (!state_) return;
    state_->cancelled.store(true, std::memory_order_release);
    state_->cv.notify_all();
}

bool CancellationToken::is_cancelled() const noexcept {
    return state_ && state_->cancelled.load(std::memory_order_acquire);
}

bool CancellationToken::wait_for(std::chrono::milliseconds timeout) const {
    if (is_cancelled()) return false;
    if (timeout <= std::chrono::milliseconds::zero()) return true;
    if (!state_) return true;
    std::unique_lock<std::mutex> lock(state_->mu);
    state_->cv.wait_for(lock, timeout, [&] { return state_->cancelled.load(std::memory_order_acquire); });
    return !state_->cancelled.load(std::memory_order_acquire);
}

} // namespace netscope::core
