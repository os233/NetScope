#include "CancellationToken.hpp"

namespace netscope::core {

CancellationToken::CancellationToken() : state_(std::make_shared<CancelState>()) {}
CancellationToken::CancellationToken(std::shared_ptr<CancelState> state) : state_(std::move(state)) {}

void CancellationToken::cancel() {
    if (state_) state_->source.request_stop();
}

bool CancellationToken::is_cancelled() const noexcept {
    return state_ && state_->source.stop_requested();
}

std::stop_token CancellationToken::stop_token() const noexcept {
    return state_ ? state_->source.get_token() : std::stop_token{};
}

bool CancellationToken::wait_for(std::chrono::milliseconds timeout) const {
    if (is_cancelled()) return false;
    if (timeout <= std::chrono::milliseconds::zero()) return true;
    if (!state_) return true;
    std::unique_lock<std::mutex> lock(state_->mu);
    state_->cv.wait_for(lock, stop_token(), timeout, [] { return false; });
    return !is_cancelled();
}

} // namespace netscope::core
