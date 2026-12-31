#include "AsyncProbeProvider.hpp"
#include <algorithm>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace netscope::platform::detail {
namespace {

using namespace std::chrono_literals;

// One owned worker services only cancelled requests whose OS completion is
// still pending. It sleeps when empty; no new probe is needed to reclaim a
// completed request. All wait_for(0) calls are serialized with explicit reap.
class RetainedRequests {
public:
    void retain(std::shared_ptr<AsyncDnsRequest> request) {
        if (!request) return;
        {
            std::lock_guard lock(mu_);
            dns_.push_back(std::move(request));
            ensure_worker();
        }
        cv_.notify_one();
    }

    void retain(std::shared_ptr<AsyncIcmpRequest> request) {
        if (!request) return;
        {
            std::lock_guard lock(mu_);
            icmp_.push_back(std::move(request));
            ensure_worker();
        }
        cv_.notify_one();
    }

    void reap() {
        std::lock_guard lock(mu_);
        reap_locked();
    }

    void stop() {
        worker_.request_stop();
        cv_.notify_all();
        if (worker_.joinable()) worker_.join();
        reap();
    }

private:
    void ensure_worker() {
        if (worker_.joinable()) return;
        worker_ = std::jthread([this](std::stop_token stop) {
            std::unique_lock lock(mu_);
            while (!stop.stop_requested()) {
                reap_locked();
                if (dns_.empty() && icmp_.empty()) {
                    cv_.wait(lock, stop, [this] { return !dns_.empty() || !icmp_.empty(); });
                } else {
                    cv_.wait_for(lock, stop, 20ms, [] { return false; });
                }
            }
        });
    }

    void reap_locked() {
        std::erase_if(dns_, [](const auto& request) { return request->wait_for(0ms); });
        std::erase_if(icmp_, [](const auto& request) { return request->wait_for(0ms); });
    }

    std::mutex mu_;
    std::condition_variable_any cv_;
    std::vector<std::shared_ptr<AsyncDnsRequest>> dns_;
    std::vector<std::shared_ptr<AsyncIcmpRequest>> icmp_;
    std::jthread worker_;
};

// Process-lifetime storage: a provider which still has not signalled during
// final shutdown must not see its user buffers destroyed by static teardown.
// Stop and join the worker at exit; the OS reclaims the process address space.
RetainedRequests& retained() {
    static auto* const storage = new RetainedRequests();
    static const struct StopWorker {
        ~StopWorker() { storage->stop(); }
    } stop_worker;
    (void)stop_worker;
    return *storage;
}

} // namespace

AsyncProbeHooks& probe_hooks() {
    static AsyncProbeHooks hooks{start_dns_win32, start_icmp_win32};
    return hooks;
}

void retain_dns(std::shared_ptr<AsyncDnsRequest> request) {
    retained().retain(std::move(request));
}

void retain_icmp(std::shared_ptr<AsyncIcmpRequest> request) {
    retained().retain(std::move(request));
}

void reap_retained() {
    retained().reap();
}

} // namespace netscope::platform::detail
