#include "TestHarness.hpp"
#include "CancellationToken.hpp"
#include "Engine.hpp"
#include "Redaction.hpp"
#include "Statistics.hpp"
#include "TaskScheduler.hpp"
#include "Types.hpp"
#include "Validation.hpp"
#include <cmath>
#include <atomic>
#include <chrono>
#include <future>
#include <limits>
#include <stdexcept>
#include <thread>

using namespace netscope::core;

namespace {

class BlockingBackend final : public IProbeBackend {
public:
    std::atomic<int> concurrent{0};
    std::atomic<int> max_seen{0};

    Result<SystemSnapshot> snapshot(const CancellationToken&) override { return SystemSnapshot{}; }

    Result<ProbeResult> probe(const ProbeTarget& t, const ProbeConfig&,
                              const std::optional<ProxySpec>& proxy,
                              const CancellationToken& token) override {
        int cur = ++concurrent;
        int prev = max_seen.load();
        while (cur > prev && !max_seen.compare_exchange_weak(prev, cur)) {}
        token.wait_for(std::chrono::milliseconds(120));
        --concurrent;
        ProbeResult r;
        r.target_id = t.id;
        r.host = t.host;
        r.path = proxy ? proxy->kind : ProbePathKind::Direct;
        r.success = !token.is_cancelled();
        if (!r.success) r.error = make_error(ErrorCode::Cancelled, "mock", "cancelled");
        return r;
    }
};

} // namespace

NS_TEST(core, stats_percentile_and_unknown) {
    CHECK(!percentile({10.0, 20.0}, 0.5).has_value());
    CHECK(!percentile({1, 2, 3}, std::numeric_limits<double>::quiet_NaN()));
    CHECK_EQ(*percentile({1, 2, 3}, 1.0), 3.0);
    CHECK_EQ(*percentile({1, 2, 3}, 0.0), 1.0);
    CHECK_EQ(*percentile({10.0, 20.0, 30.0, 40.0}, 0.5), 25.0);
    const auto p95 = percentile({1.0, 2.0, 3.0, 4.0, 5.0}, 0.95);
    CHECK(p95.has_value() && *p95 > 4.5 && *p95 <= 5.0);
    CHECK(!mean_jitter({5.0}).has_value());
    CHECK_EQ(*mean_jitter({5.0, 8.0, 6.0}), 2.5);
    return 0;
}

NS_TEST(core, stats_window_aggregation) {
    const auto now = Clock::now();
    std::vector<ProbeResult> results;
    for (int i = 0; i < 4; ++i) {
        ProbeResult r;
        r.target_id = "t1";
        r.path = ProbePathKind::Direct;
        r.timestamp = now - std::chrono::seconds(i);
        r.success = (i < 3);
        r.http_ttfb_ms = 10.0 + i * 10.0;
        r.icmp_sent = 2;
        r.icmp_received = 1;
        r.icmp_rtt_ms = {5.0, 9.0};
        if (!r.success) r.error = make_error(ErrorCode::Timeout, "http", "timeout");
        results.push_back(r);
    }
    ProbeResult old;
    old.target_id = "t1";
    old.path = ProbePathKind::Direct;
    old.timestamp = now - std::chrono::seconds(600);
    results.push_back(old);

    auto stats = compute_stats(results, std::chrono::seconds(60), now);
    CHECK_EQ(stats.size(), 1u);
    CHECK_EQ(stats[0].samples, 4u);
    CHECK_EQ(stats[0].successes, 3u);
    CHECK(stats[0].success_rate > 0.74 && stats[0].success_rate < 0.76);
    // Failed samples carry partial http_ttfb_ms=40; they must never enter p50/p95.
    CHECK(stats[0].p50_ms.has_value());
    CHECK(stats[0].p95_ms.has_value());
    CHECK(std::abs(*stats[0].p50_ms - 20.0) < 0.001);
    CHECK(std::abs(*stats[0].p95_ms - 29.0) < 0.001);
    CHECK_EQ(stats[0].error_counts["Timeout"], 1);
    double loss = *stats[0].loss_rate;
    CHECK(loss > 0.49 && loss < 0.51);
    CHECK_EQ(*stats[0].jitter_ms, 4.0);
    return 0;
}

NS_TEST(core, stats_group_isolation_and_failed_latency) {
    const auto now = Clock::now();
    std::vector<ProbeResult> results;
    auto make = [&](const std::string& target, ProbePathKind path, bool ok, double ttfb) {
        ProbeResult r;
        r.target_id = target;
        r.target_label = target;
        r.path = path;
        r.timestamp = now;
        r.success = ok;
        r.http_ttfb_ms = ttfb;
        r.tcp_connect_ms = ttfb / 2.0;
        if (!ok) r.error = make_error(ErrorCode::ProxyFailure, "http", "proxy unreachable");
        results.push_back(r);
    };
    for (double v : {10.0, 20.0, 30.0}) make("A:80", ProbePathKind::Direct, true, v);
    make("A:80", ProbePathKind::Direct, false, 9999.0);
    for (double v : {100.0, 120.0, 140.0}) make("A:80", ProbePathKind::HttpProxy, true, v);
    for (double v : {5.0, 6.0, 7.0}) make("B:80", ProbePathKind::Direct, true, v);

    auto stats = compute_stats(results, std::chrono::seconds(300), now);
    CHECK_EQ(stats.size(), 3u);
    for (const auto& s : stats) {
        CHECK_EQ(s.successes, 3u);
        CHECK(s.samples >= 3u);
        if (s.target_id == "A:80" && s.path == ProbePathKind::Direct) {
            CHECK(std::abs(*s.p50_ms - 20.0) < 0.001);
            CHECK(std::abs(*s.p95_ms - 29.0) < 0.001);
            CHECK_EQ(s.error_counts.at("ProxyFailure"), 1);
        }
        if (s.target_id == "A:80" && s.path == ProbePathKind::HttpProxy) {
            CHECK(std::abs(*s.p50_ms - 120.0) < 0.001);
        }
        if (s.target_id == "B:80") CHECK(std::abs(*s.p50_ms - 6.0) < 0.001);
    }
    return 0;
}

NS_TEST(core, stats_isolate_same_protocol_distinct_proxy_endpoints) {
    const auto now = Clock::now();
    std::vector<ProbeResult> results;
    auto make = [&](const std::string& actual_path, bool ok, double ttfb) {
        ProbeResult r;
        r.target_id = "https://127.0.0.1:18443/";
        r.path = ProbePathKind::HttpProxy;
        r.actual_path = actual_path;
        r.timestamp = now;
        r.success = ok;
        r.http_ttfb_ms = ttfb;
        if (!ok) r.error = make_error(ErrorCode::Timeout, "http", "timeout", 10060);
        results.push_back(r);
    };
    for (int i = 0; i < 3; ++i) make("http://127.0.0.1:18080 [proxy-side DNS]", true, 10.0 + i);
    for (int i = 0; i < 3; ++i) make("http://127.0.0.1:18082 [proxy-side DNS]", true, 100.0 + i);

    auto stats = compute_stats(results, std::chrono::seconds(300), now);
    CHECK_EQ(stats.size(), 2u); // same path kind, two proxy endpoints => two groups
    bool saw_a = false, saw_b = false;
    for (const auto& s : stats) {
        if (s.actual_path.find("18080") != std::string::npos) {
            saw_a = true;
            CHECK(std::abs(*s.p50_ms - 11.0) < 0.001);
        }
        if (s.actual_path.find("18082") != std::string::npos) {
            saw_b = true;
            CHECK(std::abs(*s.p50_ms - 101.0) < 0.001);
        }
    }
    CHECK(saw_a && saw_b);
    return 0;
}

NS_TEST(core, proxy_parse) {
    auto a = parse_proxy("http://127.0.0.1:7890");
    CHECK(a.ok());
    CHECK_EQ(a.value().host, "127.0.0.1");
    CHECK_EQ(a.value().port, 7890);
    CHECK_EQ(a.value().kind, ProbePathKind::HttpProxy);
    CHECK_EQ(a.value().display(), "http://127.0.0.1:7890");

    auto b = parse_proxy("socks5=[::1]:1080");
    CHECK(b.ok());
    CHECK_EQ(b.value().host, "::1");
    CHECK_EQ(b.value().port, 1080);
    CHECK_EQ(b.value().display(), "socks5://[::1]:1080");

    CHECK(!parse_proxy("socks5://user:pass@127.0.0.1:1080").ok());
    auto c = parse_proxy("socks5://user:pass@127.0.0.1:1080", true);
    CHECK(c.ok() && c.value().display() == "socks5://***:***@127.0.0.1:1080");
    CHECK(!parse_proxy("http://127.0.0.1:99999").ok());
    CHECK(!parse_proxy("ftp://127.0.0.1:21").ok());
    return 0;
}

NS_TEST(core, shared_validation_rules) {
    auto a = parse_target_spec("127.0.0.1:8080", "http://127.0.0.1:8080/health");
    CHECK(a.ok());
    CHECK_EQ(a.value().host, "127.0.0.1");
    CHECK_EQ(a.value().port, 8080);

    auto ipv6 = parse_target_spec("[::1]:8443");
    CHECK(ipv6.ok());
    CHECK_EQ(ipv6.value().host, "::1");
    CHECK_EQ(ipv6.value().port, 8443);

    CHECK(!parse_target_spec("127.0.0.1:99999").ok());
    CHECK(!parse_target_spec("127.0.0.1:abc").ok());
    CHECK(!parse_target_spec("bad..host:80").ok());
    CHECK(!parse_target_spec("127.0.0.1:8080", "https://localhost:8443/").ok());
    CHECK(!parse_target_spec("127.0.0.1:8080", "ftp://127.0.0.1:8080/").ok());
    CHECK(!parse_target_spec("127.0.0.1:8080", "http://alice:pw@127.0.0.1:8080/").ok());
    CHECK(!parse_target_spec("").ok());

    CHECK(is_local_or_private("127.0.0.1"));
    CHECK(is_local_or_private("::1"));
    CHECK(is_local_or_private("192.168.1.5"));
    CHECK(is_local_or_private("10.12.3.4"));
    CHECK(is_local_or_private("[fd00::1]"));
    // Default scope trusts strict IP literals only: reserved names / localhost must never
    // be accepted as private (they could be overridden by hosts/resolver to a public IP).
    CHECK(!is_local_or_private("mock-dns-fail.invalid"));
    CHECK(!is_local_or_private("localhost"));
    CHECK(!validate_network_scope("mock-dns-fail.invalid", 443, false, "目标").ok());
    CHECK(!validate_network_scope("localhost", 8080, false, "目标").ok());
    CHECK(validate_network_scope("example.com", 443, true, "目标").ok());
    CHECK(!is_local_or_private("github.com"));
    CHECK(!is_local_or_private("1.1.1.1"));
    // Strict address classification: prefix lookalikes must never be treated as private.
    CHECK(!is_local_or_private("127.evil.com"));
    CHECK(!is_local_or_private("10.1.2.3.evil.com"));
    CHECK(!is_local_or_private("192.168.evil.com"));
    CHECK(!is_local_or_private("172.16.evil.com"));
    CHECK(!is_local_or_private("172.16.999.1"));
    CHECK(!is_local_or_private("fc.evil.com"));
    CHECK(!is_local_or_private("fe8.evil.com"));
    CHECK(!is_local_or_private("0177.0.0.1"));
    CHECK(!is_local_or_private("127.1"));
    CHECK(is_local_or_private("127.0.0.2"));
    CHECK(is_local_or_private("172.31.255.254"));
    CHECK(!is_local_or_private("172.32.0.1"));
    CHECK(is_local_or_private("[::ffff:127.0.0.1]"));
    CHECK(!is_local_or_private("[::ffff:8.8.8.8]"));

    auto hp = parse_proxy_spec("127.0.0.1:7890", ProbePathKind::HttpProxy);
    CHECK(hp.ok() && hp.value().kind == ProbePathKind::HttpProxy);
    auto s5 = parse_proxy_spec("socks5://127.0.0.1:1080", ProbePathKind::Socks5Proxy);
    CHECK(s5.ok() && s5.value().kind == ProbePathKind::Socks5Proxy);
    CHECK(!parse_proxy_spec("socks5://127.0.0.1:1080", ProbePathKind::HttpProxy).ok());
    CHECK(!parse_proxy_spec("http://user:pass@127.0.0.1:7890", ProbePathKind::HttpProxy).ok());
    return 0;
}

NS_TEST(core, redaction_and_time) {
    CHECK_EQ(mask_mac("AA:BB:CC:11:22:33"), "AA:BB:CC:**:**:**");
    CHECK_EQ(redact_credentials("http://alice:secret@127.0.0.1:7890"), "http://***:***@127.0.0.1:7890");
    CHECK_EQ(redact_credentials("http=127.0.0.1:7890"), "http=127.0.0.1:7890");
    CHECK_EQ(mask_ip("192.168.1.5/24"), "192.*.*.*/24");
    CHECK_EQ(mask_ip("2001:db8::24/64"), "2001:*:*:/64");
    CHECK_EQ(mask_ip("198.18.0.2"), "198.*.*.*");
    const std::string ts = format_time_iso(Clock::now());
    CHECK_EQ(format_time_iso(parse_time_iso(ts)), ts);
    return 0;
}

NS_TEST(core, utc_history_validation_and_roundtrip) {
    for (const std::string time : {"1969-12-31T23:59:59.999Z", "1970-01-01T00:00:00.000Z",
                                  "2000-02-29T01:02:03.456Z", "4000-01-01T01:02:03.456Z"}) {
        auto stamp = try_parse_time_iso(time);
        CHECK(stamp);
        CHECK_EQ(format_time_iso(*stamp), time);
    }
    for (const std::string invalid : {"2025-02-29T00:00:00Z", "2026-01-01T00:00:00.12xZ",
                                     "2026-01-01T24:00:01Z", "2026-02-01T10:11:12.345?"}) {
        CHECK(!try_parse_time_iso(invalid));
    }
    return 0;
}

NS_TEST(core, cancellation_and_bounded_concurrency) {
    CancellationToken token;
    CHECK(token.wait_for(std::chrono::milliseconds(10)));
    token.cancel();
    token.cancel(); // idempotent
    CHECK(token.is_cancelled());
    CHECK(!token.wait_for(std::chrono::milliseconds(10)));

    BlockingBackend backend;
    Engine engine(backend);
    std::vector<ProbeJob> jobs;
    for (int i = 0; i < 8; ++i) {
        ProbeTarget t;
        t.id = "t" + std::to_string(i);
        t.host = "127.0.0.1";
        t.port = 80;
        jobs.push_back({t, std::nullopt});
    }
    ProbeConfig cfg;
    cfg.max_concurrency = 3;
    auto results = engine.run(jobs, cfg, CancellationToken{});
    CHECK_EQ(results.size(), 8u);
    CHECK_EQ(backend.max_seen.load(), 3);
    return 0;
}

NS_TEST(core, engine_cancel_returns_promptly) {
    BlockingBackend backend;
    Engine engine(backend);
    std::vector<ProbeJob> jobs;
    for (int i = 0; i < 4; ++i) {
        ProbeTarget t;
        t.id = "t" + std::to_string(i);
        t.host = "127.0.0.1";
        jobs.push_back({t, std::nullopt});
    }
    CancellationToken token;
    std::thread canceller([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        token.cancel();
    });
    const auto start = std::chrono::steady_clock::now();
    auto results = engine.run(jobs, ProbeConfig{}, token);
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - start).count();
    canceller.join();
    CHECK(ms < 1000);
    CHECK_EQ(results.size(), 4u);
    for (const auto& r : results) CHECK_EQ(r.error.code, ErrorCode::Cancelled);
    return 0;
}

NS_TEST(core, mask_multiple_proxy_entries) {
    auto sanitized = redact_credentials("http=alice:fake-first@127.0.0.1:80;https=bob:fake-second@127.0.0.1:443;socks5://charlie@127.0.0.1:1080");
    CHECK(sanitized.find("alice") == std::string::npos);
    CHECK(sanitized.find("bob") == std::string::npos);
    CHECK(sanitized.find("charlie") == std::string::npos);
    CHECK(sanitized.find("fake-first") == std::string::npos);
    CHECK(sanitized.find("fake-second") == std::string::npos);
    CHECK(sanitized.find("127.0.0.1:80") != std::string::npos);
    CHECK_EQ(redact_credentials(sanitized), sanitized);
    return 0;
}

NS_TEST(core, scheduler_propagates_external_cancellation_to_sleeping_worker) {
    CancellationToken caller;
    std::promise<void> entered;
    std::promise<bool> worker_woke;
    auto ready = entered.get_future();
    auto outcome = worker_woke.get_future();
    TaskScheduler scheduler(1);
    scheduler.submit([&](const CancellationToken& worker) {
        entered.set_value();
        worker_woke.set_value(!worker.wait_for(std::chrono::milliseconds(800)));
    });
    ready.get();
    std::thread canceller([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        caller.cancel();
    });
    scheduler.wait(caller);
    canceller.join();
    CHECK(outcome.get());
    return 0;
}

NS_TEST(core, scheduler_delivers_worker_exceptions_to_caller) {
    TaskScheduler scheduler(1);
    scheduler.submit([](const CancellationToken&) { throw std::runtime_error("worker failure"); });
    try {
        scheduler.wait({});
    } catch (const std::runtime_error& e) {
        CHECK_EQ(std::string(e.what()), "worker failure");
        return 0;
    }
    return 1;
}

NS_TEST(core, cancellation_tracks_each_submission_and_notifies_once) {
    BlockingBackend backend;
    Engine engine(backend);
    ProbeConfig config;
    config.max_concurrency = 1;
    const ProbeTarget target{"loopback", "127.0.0.1", 8080, {}, "same target"};
    const ProxySpec a{ProbePathKind::HttpProxy, "127.0.0.1", 18080, "account", "fixture-password"};
    const ProxySpec b{ProbePathKind::HttpProxy, "127.0.0.1", 18082, {}, {}};
    const std::vector<ProbeJob> jobs{
        {target, a}, {target, b}, {target, a}, {target, std::nullopt}, {target, std::nullopt}};
    CancellationToken caller;
    std::vector<ProbeResult> events;
    auto results = engine.run(jobs, config, caller, [&](const auto& r) {
        events.push_back(r);
        if (events.size() == 1) caller.cancel();
    });
    CHECK_EQ(results.size(), jobs.size());
    CHECK_EQ(events.size(), results.size());
    CHECK(results.front().success);
    for (std::size_t i = 1; i < jobs.size(); ++i) {
        CHECK_EQ(events[i].error.code, ErrorCode::Cancelled);
        CHECK_EQ(events[i].target_label, target.label);
        CHECK_EQ(events[i].actual_path, results[i].actual_path);
        CHECK(events[i].actual_path.find("fixture-password") == std::string::npos);
    }
    CHECK(events[1].actual_path.find(":18082") != std::string::npos);
    CHECK(events[2].actual_path.find(":18080") != std::string::npos);
    CHECK_EQ(events[3].path, ProbePathKind::Direct);
    return 0;
}

NS_TEST(core, pre_cancelled_queue_does_not_probe_or_drop_callbacks) {
    BlockingBackend backend;
    Engine engine(backend);
    const ProbeTarget target{"same", "127.0.0.1", 80, {}, "local"};
    std::vector<ProbeJob> jobs(21, {target, std::nullopt});
    CancellationToken token;
    token.cancel();
    std::size_t cancellations = 0;
    const auto results = engine.run(jobs, {}, token, [&](const auto& r) {
        if (!r.success && r.error.code == ErrorCode::Cancelled) ++cancellations;
    });
    CHECK_EQ(results.size(), jobs.size());
    CHECK_EQ(backend.max_seen.load(), 0);
    CHECK_EQ(cancellations, jobs.size());
    return 0;
}

NS_TEST(core, http_url_scheme_and_request_target) {
    for (const std::string scheme : {"https", "HTTPS", "hTtPs"}) {
        auto parsed = parse_http_url(scheme + "://127.0.0.1:8443?key=value@local#private-fragment");
        CHECK(parsed.ok());
        CHECK(parsed.value().secure);
        CHECK_EQ(parsed.value().port, 8443);
        CHECK_EQ(parsed.value().request_target, "/?key=value@local");
        CHECK_EQ(parsed.value().absolute(), "https://127.0.0.1:8443/?key=value@local");
    }
    auto v6 = parse_http_url("http://[::1]:8080/health?q=1#view");
    CHECK(v6.ok());
    CHECK_EQ(v6.value().authority(), "[::1]:8080");
    CHECK_EQ(v6.value().request_target, "/health?q=1");
    CHECK(!parse_http_url("http://example-user@example.invalid/").ok());
    CHECK(!parse_http_url("ftp://127.0.0.1/").ok());
    return 0;
}
