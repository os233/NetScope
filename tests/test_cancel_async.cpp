#include "TestHarness.hpp"
#include "AsyncProbeProvider.hpp"
#include "ProbeBackendWin32.hpp"
#include "ProbeOps.hpp"
#include "Engine.hpp"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using namespace netscope;
using namespace netscope::platform;

namespace {

using Clock = std::chrono::steady_clock;
using Millis = std::chrono::milliseconds;

// Deterministic stand-in for an OS async provider: completion is gated by the test,
// so cancellation, late write-back and completion/cancel races are reproducible offline.
struct Gate {
    std::mutex mu;
    std::condition_variable cv;
    bool started = false;
    bool signaled = false;
    bool cancelled = false;
    bool released = false;
    int release_count = 0;
    std::function<void()> on_cancel;

    void mark_started() {
        { std::lock_guard<std::mutex> lock(mu); started = true; }
        cv.notify_all();
    }
    void wait_started() {
        std::unique_lock<std::mutex> lock(mu);
        cv.wait(lock, [&] { return started; });
    }
    void signal() {
        { std::lock_guard<std::mutex> lock(mu); signaled = true; }
        cv.notify_all();
    }
    bool wait_for(Millis slice) {
        std::unique_lock<std::mutex> lock(mu);
        return cv.wait_for(lock, slice, [&] { return signaled; });
    }
    void mark_released() {
        {
            std::lock_guard<std::mutex> lock(mu);
            released = true;
            ++release_count;
        }
        cv.notify_all();
    }
};

class FakeDnsRequest final : public detail::AsyncDnsRequest {
public:
    FakeDnsRequest(std::shared_ptr<Gate> gate, detail::AsyncDnsResult result, bool cancel_signals = false)
        : gate_(std::move(gate)), result_(std::move(result)), cancel_signals_(cancel_signals) {
        gate_->mark_started();
    }
    bool wait_for(Millis slice) override {
        if (!gate_->wait_for(slice)) return false;
        gate_->mark_released();
        return true;
    }
    void cancel() override {
        std::function<void()> cb;
        {
            std::lock_guard<std::mutex> lock(gate_->mu);
            gate_->cancelled = true;
            cb = gate_->on_cancel;
        }
        if (cb) cb();
        if (cancel_signals_) gate_->signal();
    }
    detail::AsyncDnsResult take_result() override { return result_; }

private:
    std::shared_ptr<Gate> gate_;
    detail::AsyncDnsResult result_;
    bool cancel_signals_;
};

class FakeIcmpRequest final : public detail::AsyncIcmpRequest {
public:
    FakeIcmpRequest(std::shared_ptr<Gate> gate, detail::AsyncIcmpReply reply,
                    std::string payload, bool cancel_signals = false)
        : gate_(std::move(gate)), reply_(std::move(reply)), payload_(std::move(payload)),
          cancel_signals_(cancel_signals) {
        gate_->mark_started();
    }
    bool wait_for(Millis slice) override {
        if (!gate_->wait_for(slice)) return false;
        gate_->mark_released();
        return true;
    }
    void cancel() override {
        {
            std::lock_guard<std::mutex> lock(gate_->mu);
            gate_->cancelled = true;
        }
        if (cancel_signals_) gate_->signal();
    }
    detail::AsyncIcmpReply take_reply() override { return reply_; }
    const std::string& payload() const { return payload_; }

private:
    std::shared_ptr<Gate> gate_;
    detail::AsyncIcmpReply reply_;
    std::string payload_;
    bool cancel_signals_;
};

detail::AsyncProbeHooks make_hooks(std::shared_ptr<Gate> dns_gate, detail::AsyncDnsResult dns_result,
                                   std::shared_ptr<Gate> icmp_gate, detail::AsyncIcmpReply icmp_reply,
                                   bool cancel_signals = false,
                                   std::shared_ptr<std::string> observed_payload = {}) {
    detail::AsyncProbeHooks hooks;
    hooks.start_dns = [dns_gate, dns_result, cancel_signals](const std::string&) {
        return std::make_shared<FakeDnsRequest>(dns_gate, dns_result, cancel_signals);
    };
    hooks.start_icmp = [icmp_gate, icmp_reply, cancel_signals, observed_payload](
        uint32_t, const void* payload, uint16_t payload_len, uint32_t) {
        std::string copy(static_cast<const char*>(payload), payload_len);
        if (observed_payload) *observed_payload = copy;
        return std::make_shared<FakeIcmpRequest>(icmp_gate, icmp_reply, copy, cancel_signals);
    };
    return hooks;
}

} // namespace

NS_TEST(cancel_async, dns_inflight_cancel_is_prompt_and_retains_os_resources) {
    auto gate = std::make_shared<Gate>();
    detail::AsyncDnsResult ok{0, "127.0.0.1", "127.0.0.1"};
    detail::HookScope scope(make_hooks(gate, ok, {}, {}));
    core::CancellationToken token;
    core::Result<DnsOutcome> outcome;
    Millis elapsed{0};
    std::thread worker([&] {
        const auto start = Clock::now();
        outcome = probe_dns("slow.example", 5000, token);
        elapsed = std::chrono::duration_cast<Millis>(Clock::now() - start);
    });
    gate->wait_started();
    token.cancel();
    worker.join();
    CHECK(!outcome.ok());
    CHECK_EQ(outcome.error().code, core::ErrorCode::Cancelled);
    CHECK_EQ(outcome.error().stage, "dns");
    CHECK(elapsed < Millis(200));
    {
        std::lock_guard<std::mutex> lock(gate->mu);
        CHECK(gate->cancelled);
        // OS may still write into its result buffer: do not release before completion.
        CHECK(!gate->released);
        CHECK_EQ(gate->release_count, 0);
    }
    // Late OS completion: retained state is reaped once the completion signal arrives.
    gate->signal();
    detail::reap_retained();
    {
        std::lock_guard<std::mutex> lock(gate->mu);
        CHECK(gate->released);
        CHECK_EQ(gate->release_count, 1);
    }
    return 0;
}

NS_TEST(cancel_async, late_completion_reclaims_without_next_probe) {
    auto gate = std::make_shared<Gate>();
    detail::HookScope scope(make_hooks(gate, {0, "127.0.0.1", "127.0.0.1"}, {}, {}));
    core::CancellationToken token;
    core::Result<DnsOutcome> outcome;
    std::thread worker([&] { outcome = probe_dns("late.example", 5000, token); });
    gate->wait_started();
    token.cancel();
    worker.join();
    CHECK(!outcome.ok());
    CHECK_EQ(outcome.error().code, core::ErrorCode::Cancelled);
    {
        std::lock_guard<std::mutex> lock(gate->mu);
        CHECK_EQ(gate->release_count, 0);
    }
    gate->signal();
    {
        std::unique_lock lock(gate->mu);
        CHECK(gate->cv.wait_for(lock, Millis(1000), [&] { return gate->released; }));
        CHECK_EQ(gate->release_count, 1);
    }
    return 0;
}

NS_TEST(cancel_async, dns_cancel_completion_race_releases_once) {
    auto gate = std::make_shared<Gate>();
    detail::AsyncDnsResult ok{0, "2001:db8::1", "192.0.2.7"};
    // Cancel makes the fake provider signal completion immediately, exercising the
    // cancel/completion race without a detached thread in the implementation.
    detail::HookScope scope(make_hooks(gate, ok, {}, {}, true));
    core::CancellationToken token;
    core::Result<DnsOutcome> outcome;
    std::thread canceller([&] {
        gate->wait_started();
        std::this_thread::sleep_for(Millis(40));
        token.cancel();
    });
    outcome = probe_dns("race.example", 5000, token);
    canceller.join();
    CHECK(!outcome.ok());
    CHECK_EQ(outcome.error().code, core::ErrorCode::Cancelled);
    {
        std::lock_guard<std::mutex> lock(gate->mu);
        CHECK(gate->cancelled);
        CHECK_EQ(gate->release_count, 1);
    }
    detail::reap_retained();
    {
        std::lock_guard<std::mutex> lock(gate->mu);
        CHECK_EQ(gate->release_count, 1);
    }
    return 0;
}

NS_TEST(cancel_async, dns_timeout_error_and_success_preserved) {
    auto gate = std::make_shared<Gate>();
    detail::AsyncDnsResult ok{0, "2001:db8::1", "192.0.2.7"};
    detail::HookScope scope(make_hooks(gate, ok, {}, {}));
    core::CancellationToken token;

    // Success keeps both first_ip (IPv6 first) and first_ipv4 extraction.
    gate->signal();
    auto good = probe_dns("dual.example", 300, token);
    CHECK(good.ok());
    CHECK_EQ(good->first_ip, "2001:db8::1");
    CHECK_EQ(good->first_ipv4, "192.0.2.7");
    CHECK(good->duration_ms >= 0);

    // Timeout cancels the in-flight request and reports the existing error/raw code.
    auto timeout_gate = std::make_shared<Gate>();
    detail::AsyncProbeHooks timeout_hooks;
    timeout_hooks.start_dns = [timeout_gate](const std::string&) {
        return std::make_shared<FakeDnsRequest>(timeout_gate, detail::AsyncDnsResult{});
    };
    detail::HookScope timeout_scope(timeout_hooks);
    auto start = Clock::now();
    auto timed_out = probe_dns("hang.example", 200, token);
    auto elapsed = std::chrono::duration_cast<Millis>(Clock::now() - start);
    CHECK(!timed_out.ok());
    CHECK_EQ(timed_out.error().code, core::ErrorCode::Timeout);
    CHECK_EQ(timed_out.error().raw_code, WSAETIMEDOUT);
    CHECK(elapsed >= Millis(180));
    CHECK(elapsed < Millis(400));
    {
        std::lock_guard<std::mutex> lock(timeout_gate->mu);
        CHECK(timeout_gate->cancelled);
        CHECK(!timeout_gate->released);
    }
    timeout_gate->signal();
    detail::reap_retained();
    {
        std::lock_guard<std::mutex> lock(timeout_gate->mu);
        CHECK_EQ(timeout_gate->release_count, 1);
    }

    // Provider failure maps to DnsFailure with its raw code.
    auto err_gate = std::make_shared<Gate>();
    err_gate->signal();
    detail::AsyncProbeHooks err_hooks;
    err_hooks.start_dns = [err_gate](const std::string&) {
        return std::make_shared<FakeDnsRequest>(err_gate, detail::AsyncDnsResult{WSAHOST_NOT_FOUND, "", ""});
    };
    detail::HookScope err_scope(err_hooks);
    auto failed = probe_dns("missing.example", 300, token);
    CHECK(!failed.ok());
    CHECK_EQ(failed.error().code, core::ErrorCode::DnsFailure);
    CHECK_EQ(failed.error().raw_code, WSAHOST_NOT_FOUND);
    return 0;
}

NS_TEST(cancel_async, icmp_inflight_cancel_is_prompt_and_preserves_reply_buffer) {
    auto gate = std::make_shared<Gate>();
    auto observed_payload = std::make_shared<std::string>();
    detail::AsyncIcmpReply reply{IP_SUCCESS, 1.0, 1};
    detail::HookScope scope(make_hooks({}, {}, gate, reply, false, observed_payload));
    core::CancellationToken token;
    core::Result<IcmpOutcome> outcome;
    Millis elapsed{0};
    std::thread worker([&] {
        const auto start = Clock::now();
        outcome = probe_icmp("127.0.0.1", 3, 0, 5000, token);
        elapsed = std::chrono::duration_cast<Millis>(Clock::now() - start);
    });
    gate->wait_started();
    token.cancel();
    worker.join();
    CHECK(!outcome.ok());
    CHECK_EQ(outcome.error().code, core::ErrorCode::Cancelled);
    CHECK_EQ(outcome.error().stage, "icmp");
    CHECK(elapsed < Millis(200));
    CHECK_EQ(*observed_payload, std::string("NetScope", 9));
    {
        std::lock_guard<std::mutex> lock(gate->mu);
        CHECK(gate->cancelled);
        CHECK(!gate->released);
        CHECK_EQ(gate->release_count, 0);
    }
    gate->signal();
    detail::reap_retained();
    {
        std::lock_guard<std::mutex> lock(gate->mu);
        CHECK(gate->released);
        CHECK_EQ(gate->release_count, 1);
    }
    return 0;
}

NS_TEST(cancel_async, icmp_success_timeout_and_stats_preserved) {
    std::vector<detail::AsyncIcmpReply> script = {
        {IP_SUCCESS, 12.5, 1},
        {IP_SUCCESS, 20.0, 1},
        {IP_REQ_TIMED_OUT, 0.0, 0}
    };
    std::size_t next = 0;
    detail::AsyncProbeHooks hooks;
    hooks.start_icmp = [&](uint32_t, const void*, uint16_t, uint32_t) {
        struct ImmediateRequest final : detail::AsyncIcmpRequest {
            explicit ImmediateRequest(detail::AsyncIcmpReply r) : reply(r) {}
            bool wait_for(Millis) override { return true; }
            void cancel() override {}
            detail::AsyncIcmpReply take_reply() override { return reply; }
            detail::AsyncIcmpReply reply;
        };
        return std::make_shared<ImmediateRequest>(script[next++]);
    };
    detail::HookScope scope(hooks);
    core::CancellationToken token;
    auto out = probe_icmp("127.0.0.1", 3, 0, 1000, token);
    CHECK(out.ok());
    CHECK_EQ(out->sent, 3);
    CHECK_EQ(out->received, 2);
    CHECK_EQ(out->rtt_ms.size(), 2u);
    CHECK_EQ(out->rtt_ms[0], 12.5);
    CHECK_EQ(out->rtt_ms[1], 20.0);
    CHECK_EQ(out->last_status_code, static_cast<int>(IP_REQ_TIMED_OUT));
    CHECK(out->duration_ms >= 0);

    script = {{ERROR_NOT_ENOUGH_MEMORY, 0.0, 0, true}};
    next = 0;
    auto setup_failed = probe_icmp("127.0.0.1", 1, 0, 1000, token);
    CHECK(!setup_failed.ok());
    CHECK_EQ(setup_failed.error().code, core::ErrorCode::Internal);
    CHECK_EQ(setup_failed.error().raw_code, ERROR_NOT_ENOUGH_MEMORY);
    return 0;
}

NS_TEST(cancel_async, engine_cancel_with_blocked_icmp_under_200ms) {
    auto dns_gate = std::make_shared<Gate>();
    auto icmp_gate = std::make_shared<Gate>();
    dns_gate->signal(); // DNS completes; ICMP is the in-flight operation at cancellation.
    detail::HookScope scope(make_hooks(dns_gate, {0, "127.0.0.1", "127.0.0.1"},
                                       icmp_gate, {IP_SUCCESS, 1.0, 1}));
    auto backend = platform::make_probe_backend_win32();
    core::Engine engine(*backend);
    core::ProbeConfig cfg;
    cfg.timeout_ms = 5000;
    cfg.samples = 2;
    cfg.sample_interval_ms = 500;
    cfg.max_concurrency = 2;
    core::CancellationToken token;
    std::atomic<int> callbacks{0};
    std::vector<core::ProbeJob> jobs;
    for (int i = 0; i < 4; ++i) {
        core::ProbeTarget t;
        t.id = "job-" + std::to_string(i);
        t.host = "127.0.0.1";
        t.port = 8080;
        jobs.push_back({t, std::nullopt});
    }
    std::thread canceller([&] {
        icmp_gate->wait_started();
        std::this_thread::sleep_for(Millis(40));
        token.cancel();
    });
    const auto start = Clock::now();
    auto results = engine.run(jobs, cfg, token, [&](const core::ProbeResult&) { ++callbacks; });
    auto elapsed = std::chrono::duration_cast<Millis>(Clock::now() - start);
    canceller.join();
    CHECK(elapsed < Millis(200));
    CHECK_EQ(results.size(), jobs.size());
    CHECK_EQ(callbacks.load(), static_cast<int>(jobs.size()));
    for (const auto& r : results) CHECK_EQ(r.error.code, core::ErrorCode::Cancelled);
    // Release retained OS resources so the test exits cleanly.
    dns_gate->signal();
    icmp_gate->signal();
    detail::reap_retained();
    return 0;
}
