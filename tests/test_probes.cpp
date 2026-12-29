#include "TestHarness.hpp"
#include "MockServer.hpp"
#include "ProbeBackendWin32.hpp"
#include "ProbeOps.hpp"
#include "SocketTls.hpp"
#include "Engine.hpp"
#include "Statistics.hpp"
#include <chrono>
#include <thread>

using namespace netscope;
using namespace netscope::platform;

namespace {

uint16_t unused_port() {
    WinsockInit wsa;
    ScopedSocket s(::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    SOCKADDR_IN addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.S_un.S_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    if (::bind(s.get(), reinterpret_cast<SOCKADDR*>(&addr), sizeof(addr)) != 0) return 0;
    int len = sizeof(addr);
    if (::getsockname(s.get(), reinterpret_cast<SOCKADDR*>(&addr), &len) != 0) return 0;
    return ntohs(addr.sin_port);
}

core::ProbeTarget local_target(uint16_t port, const std::string& scheme = "http") {
    core::ProbeTarget t;
    t.id = "127.0.0.1:" + std::to_string(port);
    t.label = "mock";
    t.host = "127.0.0.1";
    t.port = port;
    t.url = scheme + "://127.0.0.1:" + std::to_string(port) + "/health";
    return t;
}

core::ProbeConfig fast_config() {
    core::ProbeConfig cfg;
    cfg.timeout_ms = 600;
    cfg.samples = 3;
    cfg.sample_interval_ms = 20;
    cfg.max_concurrency = 2;
    return cfg;
}

} // namespace

NS_TEST(probes, snapshot_readonly_and_masked) {
    auto backend = platform::make_probe_backend_win32();
    core::CancellationToken stopped;
    stopped.cancel();
    auto aborted = backend->snapshot(stopped);
    CHECK(!aborted.ok());
    CHECK_EQ(aborted.error().code, core::ErrorCode::Cancelled);
    core::CancellationToken token;
    auto snap = backend->snapshot(token);
    CHECK(snap.ok());
    CHECK(!snap.value().adapters.empty());
    for (const auto& a : snap.value().adapters) {
        CHECK(a.mac_masked.find("**") != std::string::npos || a.mac_masked.find("**:**") != std::string::npos);
    }
    return 0;
}

NS_TEST(probes, direct_http_ok) {
    mock::HttpMock server(0, 200, 0);
    auto backend = platform::make_probe_backend_win32();
    core::CancellationToken token;
    auto res = backend->probe(local_target(server.port()), fast_config(), std::nullopt, token);
    CHECK(res.ok());
    const auto& r = res.value();
    CHECK(r.success);
    CHECK(r.actual_path.find("direct") != std::string::npos);
    CHECK_EQ(r.http_status.value_or(0), 200);
    CHECK(r.tcp_connect_ms.has_value());
    CHECK(r.http_ttfb_ms.has_value());
    CHECK(r.icmp_received > 0);
    CHECK_EQ(r.icmp_interpretation, "icmp_ok");
    return 0;
}

NS_TEST(probes, timeout_blackhole) {
    mock::TcpBlackholeMock server;
    core::ProbeConfig cfg = fast_config();
    cfg.timeout_ms = 300;
    auto backend = platform::make_probe_backend_win32();
    core::CancellationToken token;
    auto res = backend->probe(local_target(server.port()), cfg, std::nullopt, token);
    CHECK(res.ok());
    const auto& r = res.value();
    CHECK(!r.success);
    bool saw_timeout = false;
    for (const auto& st : r.stages) if (st.error.code == core::ErrorCode::Timeout) saw_timeout = true;
    CHECK(saw_timeout);
    return 0;
}

NS_TEST(probes, wsa_error_classification) {
    CHECK_EQ(platform::classify_wsa_error(WSAECONNREFUSED), core::ErrorCode::ConnectionRefused);
    CHECK_EQ(platform::classify_wsa_error(WSAETIMEDOUT), core::ErrorCode::Timeout);
    CHECK_EQ(platform::classify_wsa_error(WSAENETUNREACH), core::ErrorCode::Unreachable);
    return 0;
}

NS_TEST(probes, icmp_only_proxy_has_an_explicit_failure) {
    auto backend = platform::make_probe_backend_win32();
    auto cfg = fast_config();
    cfg.tcp_enabled = false;
    cfg.http_enabled = false;
    const core::ProxySpec proxy{core::ProbePathKind::HttpProxy, "127.0.0.1", 18080, {}, {}};
    auto result = backend->probe(local_target(8080), cfg, proxy, {});
    CHECK(result.ok());
    CHECK(!result.value().success);
    CHECK_EQ(result.value().error.code, core::ErrorCode::Unsupported);
    CHECK_EQ(result.value().error.stage, "icmp");
    CHECK_EQ(result.value().path, proxy.kind);
    CHECK_EQ(result.value().icmp_sent, 0);
    return 0;
}

NS_TEST(probes, pre_cancelled_icmp_skips_address_lookup) {
    core::CancellationToken cancelled;
    cancelled.cancel();
    auto result = platform::probe_icmp("::1", 1, 0, 200, cancelled);
    CHECK(!result.ok());
    CHECK_EQ(result.error().code, core::ErrorCode::Cancelled);
    return 0;
}

NS_TEST(probes, ipv6_only_is_not_reported_as_successful_icmp) {
    auto backend = platform::make_probe_backend_win32();
    auto cfg = fast_config();
    cfg.tcp_enabled = false;
    cfg.http_enabled = false;
    const core::ProbeTarget target{"v6", "::1", 8080, {}, "IPv6 loopback"};
    auto result = backend->probe(target, cfg, std::nullopt, {});
    CHECK(result.ok());
    CHECK(!result->success);
    CHECK_EQ(result->error.code, core::ErrorCode::Unsupported);
    CHECK_EQ(result->error.stage, "icmp");
    CHECK_EQ(result->icmp_sent, 0);
    return 0;
}

NS_TEST(probes, connection_refused) {
    uint16_t port = unused_port();
    CHECK(port != 0);
    core::ProbeConfig cfg = fast_config();
    cfg.icmp_enabled = false;
    auto backend = platform::make_probe_backend_win32();
    core::CancellationToken token;
    auto res = backend->probe(local_target(port), cfg, std::nullopt, token);
    CHECK(res.ok());
    // Windows loopback on some hosts drops RST, so a closed port surfaces as WSAETIMEDOUT
    // instead of WSAECONNREFUSED. Both must be reported as a failed probe with a clear stage error.
    CHECK(!res.value().success);
    bool saw_connect_failure = false;
    for (const auto& st : res.value().stages) {
        if (st.error.code == core::ErrorCode::ConnectionRefused ||
            st.error.code == core::ErrorCode::Timeout ||
            st.error.code == core::ErrorCode::Unreachable) {
            saw_connect_failure = true;
        }
    }
    CHECK(saw_connect_failure);
    return 0;
}

NS_TEST(probes, dns_failure_offline) {
    core::ProbeTarget t;
    t.id = "mock-dns-fail.invalid";
    t.host = "mock-dns-fail.invalid";
    t.port = 443;
    t.url = "https://mock-dns-fail.invalid/";
    auto backend = platform::make_probe_backend_win32();
    core::CancellationToken token;
    auto res = backend->probe(t, fast_config(), std::nullopt, token);
    CHECK(res.ok());
    // Reserved names are rejected at scope: no DNS lookup, no public connection.
    CHECK_EQ(res.value().error.stage, "scope");
    CHECK(res.value().error.code == core::ErrorCode::InvalidArgument);
    // Network-free DNS failure simulation remains available through probe_dns.
    auto dns = platform::probe_dns(t.host, 600, token);
    CHECK(!dns.ok());
    CHECK_EQ(dns.error().stage, "dns");
    CHECK(dns.error().code == core::ErrorCode::DnsFailure);
    return 0;
}

NS_TEST(probes, scope_pins_private_literals_and_rejects_reserved_names) {
    // Pure address judgement: simulate hosts/resolver mapping reserved names and localhost
    // to 8.8.8.8, or DNS changing/ timing out. No DNS lookup or public connection occurs.
    CHECK(resolved_addresses_are_private("127.0.0.1"));
    CHECK(resolved_addresses_are_private("::1"));
    CHECK(resolved_addresses_are_private("192.168.1.5"));
    CHECK(resolved_addresses_are_private("[::ffff:127.0.0.1]"));
    CHECK(!resolved_addresses_are_private("8.8.8.8"));
    CHECK(!resolved_addresses_are_private("mock-dns-fail.invalid"));
    CHECK(!resolved_addresses_are_private("some.test"));
    CHECK(!resolved_addresses_are_private("example.localhost"));
    CHECK(!resolved_addresses_are_private("localhost"));
    CHECK(!resolved_addresses_are_private("127.evil.com"));

    // Reserved test domains fail in DNS without any network call (network-free simulation).
    core::CancellationToken token;
    auto dns = probe_dns("mock-dns-fail.invalid", 600, token);
    CHECK(!dns.ok());
    CHECK_EQ(dns.error().stage, "dns");
    CHECK(dns.error().code == core::ErrorCode::DnsFailure);

    // Even if the resolver/hosts maps a reserved name to a public IP, the scope gate
    // rejects it before any DNS / ICMP / TCP / HTTP / proxy call.
    auto backend = platform::make_probe_backend_win32();
    core::ProbeTarget reserved;
    reserved.id = "mock-dns-fail.invalid";
    reserved.host = "mock-dns-fail.invalid";
    reserved.port = 443;
    reserved.url = "https://mock-dns-fail.invalid/";
    auto blocked = backend->probe(reserved, fast_config(), std::nullopt, token);
    CHECK(blocked.ok());
    CHECK(!blocked.value().success);
    CHECK_EQ(blocked.value().error.stage, "scope");
    CHECK(blocked.value().error.code == core::ErrorCode::InvalidArgument);
    CHECK(blocked.value().stages.empty());

    // Explicit proxy host is held to the same pinned-literal rule.
    core::ProxySpec bad_proxy;
    bad_proxy.kind = core::ProbePathKind::HttpProxy;
    bad_proxy.host = "localhost";
    bad_proxy.port = 18080;
    auto blocked_proxy = backend->probe(local_target(8080), fast_config(), bad_proxy, token);
    CHECK(blocked_proxy.ok());
    CHECK_EQ(blocked_proxy.value().error.stage, "scope");
    CHECK(blocked_proxy.value().error.code == core::ErrorCode::InvalidArgument);
    CHECK(blocked_proxy.value().stages.empty());
    return 0;
}

NS_TEST(probes, explicit_http_proxy_no_fallback) {
    mock::HttpMock upstream(0, 200, 0);
    mock::HttpMock proxy(0, 207, 0); // distinct status proves request actually traversed the proxy
    core::ProxySpec spec;
    spec.kind = core::ProbePathKind::HttpProxy;
    spec.host = "127.0.0.1";
    spec.port = proxy.port();
    auto backend = platform::make_probe_backend_win32();
    core::CancellationToken token;
    auto res = backend->probe(local_target(upstream.port()), fast_config(), spec, token);
    CHECK(res.ok());
    CHECK(res.value().actual_path.find("http_proxy") != std::string::npos ||
          res.value().actual_path.find("http://127.0.0.1:") != std::string::npos);
    CHECK_EQ(res.value().path, core::ProbePathKind::HttpProxy);
    CHECK_EQ(res.value().icmp_interpretation.find("not_applicable"), 0u);

    // Explicit proxy failure must NOT fall back to direct, even though upstream is healthy.
    spec.port = unused_port();
    auto failed = backend->probe(local_target(upstream.port()), fast_config(), spec, token);
    CHECK(failed.ok());
    CHECK(!failed.value().success);
    CHECK_EQ(failed.value().path, core::ProbePathKind::HttpProxy);
    CHECK_EQ(failed.value().error.code, core::ErrorCode::ProxyFailure);
    return 0;
}

NS_TEST(probes, socks5_proxy_success_and_errors) {
    mock::HttpMock upstream(0, 200, 0);
    mock::Socks5Mock socks_ok(0, 0, 0, false);
    core::ProxySpec spec;
    spec.kind = core::ProbePathKind::Socks5Proxy;
    spec.host = "127.0.0.1";
    spec.port = socks_ok.port();
    auto backend = platform::make_probe_backend_win32();
    core::CancellationToken token;
    auto res = backend->probe(local_target(upstream.port()), fast_config(), spec, token);
    CHECK(res.ok());
    CHECK(res.value().success);
    CHECK_EQ(res.value().path, core::ProbePathKind::Socks5Proxy);
    CHECK_EQ(res.value().http_status.value_or(0), 200);

    mock::Socks5Mock socks_reject(0, 0x05, 0, false);
    spec.port = socks_reject.port();
    auto rejected = backend->probe(local_target(upstream.port()), fast_config(), spec, token);
    CHECK(rejected.ok());
    CHECK_EQ(rejected.value().error.code, core::ErrorCode::ProxyFailure);

    mock::Socks5Mock socks_auth(0, 0, 0, true);
    spec.port = socks_auth.port();
    auto unauth = backend->probe(local_target(upstream.port()), fast_config(), spec, token);
    CHECK(unauth.ok());
    CHECK_EQ(unauth.value().error.code, core::ErrorCode::ProxyFailure);
    return 0;
}

NS_TEST(probes, tls_certificate_verification_enforced) {
    mock::TlsSelfSignedMock server;
    core::ProbeTarget t = local_target(server.port(), "https");
    core::ProbeConfig cfg = fast_config();
    cfg.icmp_enabled = false;
    cfg.tcp_enabled = false;
    auto backend = platform::make_probe_backend_win32();
    core::CancellationToken token;
    auto res = backend->probe(t, cfg, std::nullopt, token);
    CHECK(res.ok());
    if (res.value().success || res.value().error.code != core::ErrorCode::TlsVerificationFailed) {
        std::cerr << "TLS test detail: code=" << error_code_name(res.value().error.code)
                  << " raw=" << res.value().error.raw_code
                  << " msg=" << res.value().error.message << "\n";
    }
    CHECK(!res.value().success);
    CHECK_EQ(res.value().error.code, core::ErrorCode::TlsVerificationFailed);
    return 0;
}

NS_TEST(probes, cancellation_prompt) {
    mock::TcpBlackholeMock server;
    auto backend = platform::make_probe_backend_win32();
    core::Engine engine(*backend);
    core::ProbeJob job{local_target(server.port()), std::nullopt};
    core::CancellationToken token;
    std::thread canceller([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(40));
        token.cancel();
    });
    const auto start = std::chrono::steady_clock::now();
    auto results = engine.run({job}, fast_config(), token);
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - start).count();
    canceller.join();
    CHECK(ms < 400);
    CHECK_EQ(results.size(), 1u);
    CHECK_EQ(results[0].error.code, core::ErrorCode::Cancelled);
    return 0;
}

NS_TEST(probes, proxy_auth_rejection_and_origin_status) {
    auto backend = platform::make_probe_backend_win32();
    core::CancellationToken token;
    auto cfg = fast_config();
    cfg.icmp_enabled = false;
    cfg.tcp_enabled = false;
    for (int status : {207, 404, 500, 407}) {
        mock::HttpMock proxy(0, status);
        core::ProxySpec spec{core::ProbePathKind::HttpProxy, "127.0.0.1", proxy.port(), {}, {}};
        auto res = backend->probe(local_target(proxy.port()), cfg, spec, token);
        CHECK(res.ok());
        CHECK_EQ(res.value().http_status.value_or(0), status);
        CHECK_EQ(res.value().success, status != 407);
        if (status == 407) CHECK_EQ(res.value().error.code, core::ErrorCode::ProxyFailure);
    }
    return 0;
}

NS_TEST(probes, socks5_bound_address_types) {
    auto backend = platform::make_probe_backend_win32();
    core::CancellationToken token;
    auto cfg = fast_config();
    cfg.icmp_enabled = false;
    cfg.tcp_enabled = false;
    mock::HttpMock server;
    for (int type : {3, 4, 1}) {
        mock::Socks5Mock proxy(0, 0, 0, false, type);
        core::ProxySpec spec{core::ProbePathKind::Socks5Proxy, "127.0.0.1", proxy.port(), {}, {}};
        auto res = backend->probe(local_target(server.port()), cfg, spec, token);
        CHECK(res.ok());
        CHECK(res.value().success);
        CHECK_EQ(res.value().http_status.value_or(0), 200);
    }
    return 0;
}

NS_TEST(probes, proxy_only_name_not_resolved_on_client) {
    mock::HttpMock proxy(0, 207);
    core::ProxySpec spec{core::ProbePathKind::HttpProxy, "127.0.0.1", proxy.port(), {}, {}};
    auto backend = platform::make_probe_backend_win32();
    core::CancellationToken token;
    auto cfg = fast_config();
    cfg.icmp_enabled = false;
    cfg.tcp_enabled = false;
    core::ProbeTarget t{"proxy-only.invalid", "proxy-only.invalid", 80, "http://proxy-only.invalid/", "mock"};
    auto blocked = backend->probe(t, cfg, spec, token);
    CHECK_EQ(blocked.value().error.stage, "scope");
    cfg.allow_public_net = true; // reserved fixture name, mock replies locally; never forwards
    auto direct = backend->probe(t, cfg, std::nullopt, token);
    CHECK_EQ(direct.value().error.code, core::ErrorCode::DnsFailure);
    auto proxied = backend->probe(t, cfg, spec, token);
    CHECK(proxied.ok());
    CHECK_EQ(proxied.value().http_status.value_or(0), 207);
    CHECK(proxied.value().success);
    return 0;
}

NS_TEST(probes, proxy_cancel_is_not_failure) {
    auto backend = platform::make_probe_backend_win32();
    auto cfg = fast_config();
    cfg.icmp_enabled = false;
    cfg.tcp_enabled = false;
    for (auto kind : {core::ProbePathKind::HttpProxy, core::ProbePathKind::Socks5Proxy}) {
        mock::TcpBlackholeMock proxy;
        core::ProxySpec spec{kind, "127.0.0.1", proxy.port(), {}, {}};
        core::CancellationToken token;
        std::thread canceller([&] { std::this_thread::sleep_for(std::chrono::milliseconds(40)); token.cancel(); });
        auto start = std::chrono::steady_clock::now();
        auto res = backend->probe(local_target(proxy.port()), cfg, spec, token);
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
        canceller.join();
        CHECK(res.ok());
        CHECK_EQ(res.value().error.code, core::ErrorCode::Cancelled);
        CHECK(ms < 200);
    }
    return 0;
}

NS_TEST(probes, response_headers_do_not_wait_for_body) {
    auto backend = platform::make_probe_backend_win32();
    core::CancellationToken token;
    auto cfg = fast_config();
    cfg.timeout_ms = 800;
    cfg.icmp_enabled = false;
    cfg.tcp_enabled = false;
    mock::HttpMock server(0, 200, 40, 700);
    mock::HttpMock http_proxy(0, 207, 40, 700);
    mock::Socks5Mock socks;
    for (auto spec : {std::optional<core::ProxySpec>{},
        std::optional<core::ProxySpec>{{core::ProbePathKind::HttpProxy, "127.0.0.1", http_proxy.port(), {}, {}}},
        std::optional<core::ProxySpec>{{core::ProbePathKind::Socks5Proxy, "127.0.0.1", socks.port(), {}, {}}}}) {
        auto res = backend->probe(local_target(server.port()), cfg, spec, token);
        CHECK(res.ok());
        CHECK(res.value().success);
        CHECK(res.value().http_ttfb_ms.has_value());
        CHECK(*res.value().http_ttfb_ms >= 30.0);
        CHECK(*res.value().http_ttfb_ms < 450.0);
    }
    return 0;
}

NS_TEST(probes, cancelled_connections_are_closed) {
    auto backend = platform::make_probe_backend_win32();
    auto cfg = fast_config();
    cfg.timeout_ms = 1500;
    cfg.icmp_enabled = false;
    cfg.tcp_enabled = false;
    for (auto kind : {core::ProbePathKind::Direct, core::ProbePathKind::HttpProxy, core::ProbePathKind::Socks5Proxy}) {
        mock::TcpBlackholeMock server;
        core::CancellationToken token;
        std::optional<core::ProxySpec> spec;
        if (kind != core::ProbePathKind::Direct) spec = core::ProxySpec{kind, "127.0.0.1", server.port(), {}, {}};
        auto cancelled = std::chrono::steady_clock::now();
        std::thread canceller([&] {
            auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
            while (!server.active_handlers() && std::chrono::steady_clock::now() < deadline)
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            cancelled = std::chrono::steady_clock::now();
            token.cancel();
        });
        auto res = backend->probe(local_target(server.port()), cfg, spec, token);
        auto completed = std::chrono::steady_clock::now();
        canceller.join();
        CHECK(res.ok());
        CHECK_EQ(res.value().error.code, core::ErrorCode::Cancelled);
        CHECK(completed - cancelled < std::chrono::milliseconds(200));
        auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(200);
        while (server.active_handlers() && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        CHECK_EQ(server.active_handlers(), 0);
    }
    return 0;
}

NS_TEST(probes, tls_record_contains_request_plaintext) {
    const std::string request = detail::build_request("example.invalid", "/health?x=1");
    constexpr std::size_t header = 5, trailer = 16;
    const auto packet = detail::prepare_tls_record(request, header, trailer);
    CHECK_EQ(packet.size(), header + request.size() + trailer);
    CHECK_EQ(std::string(reinterpret_cast<const char*>(packet.data() + header), request.size()), request);
    CHECK_EQ(packet.front(), 0);
    CHECK_EQ(packet.back(), 0);
    return 0;
}

NS_TEST(probes, socks_https_uses_certificate_verification) {
    mock::TlsSelfSignedMock server;
    mock::Socks5Mock socks;
    core::ProxySpec spec{core::ProbePathKind::Socks5Proxy, "127.0.0.1", socks.port(), {}, {}};
    auto backend = platform::make_probe_backend_win32();
    core::CancellationToken token;
    auto cfg = fast_config();
    cfg.timeout_ms = 1500;
    cfg.icmp_enabled = false;
    cfg.tcp_enabled = false;
    auto res = backend->probe(local_target(server.port(), "HTTPS"), cfg, spec, token);
    CHECK(res.ok());
    CHECK(!res.value().success);
    CHECK_EQ(res.value().error.code, core::ErrorCode::TlsVerificationFailed);
    return 0;
}
