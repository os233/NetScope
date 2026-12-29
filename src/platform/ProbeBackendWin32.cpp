#include "ProbeBackendWin32.hpp"
#include "SnapshotWin32.hpp"
#include "ProbeOps.hpp"
#include "Validation.hpp"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <memory>
#include <optional>
#include <string>

namespace netscope::platform {
namespace {

std::string make_url(const core::ProbeTarget& target) {
    if (!target.url.empty()) return target.url;
    const bool https = (target.port == 443 || target.port == 0);
    std::string url = https ? "https://" : "http://";
    if (target.host.find(':') != std::string::npos && target.host.front() != '[') url += "[" + target.host + "]";
    else url += target.host;
    if (target.port != 0 && target.port != (https ? 443 : 80)) url += ":" + std::to_string(target.port);
    return url + "/";
}

// All HTTP transports use core::parse_http_url; no secondary URL interpretation.
void add_stage(core::ProbeResult& r, const std::string& name, const core::ProbeError& err, int64_t ms,
               int status = 0) {
    r.stages.push_back(core::ProbeStage{name, err.ok(), ms, status, err});
}

std::string interpret_icmp(const IcmpOutcome* icmp, const TcpOutcome* tcp) {
    if (!icmp) return "skipped";
    if (icmp->received > 0) return "icmp_ok";
    if (icmp->last_status_code == IP_DEST_HOST_UNREACHABLE ||
        icmp->last_status_code == IP_DEST_NET_UNREACHABLE ||
        icmp->last_status_code == IP_TTL_EXPIRED_TRANSIT) {
        return "icmp_unreachable_reply (network/route unreachable)";
    }
    if (tcp != nullptr) return "icmp_timeout_tcp_reachable (ICMP blocked/filtered, not network down)";
    return "icmp_timeout_tcp_unknown (cannot distinguish ICMP filtering from unreachable)";
}

} // namespace

class ProbeBackendWin32 final : public core::IProbeBackend {
public:
    core::Result<core::SystemSnapshot> snapshot(const core::CancellationToken& token) override {
        return SnapshotWin32::collect(token);
    }

    core::Result<core::ProbeResult> probe(const core::ProbeTarget& target,
                                         const core::ProbeConfig& config,
                                         const std::optional<core::ProxySpec>& proxy,
                                         const core::CancellationToken& token) override {
        WinsockInit wsa;
        const auto start = std::chrono::steady_clock::now();
        core::ProbeResult r;
        r.target_id = target.id;
        r.target_label = target.label;
        r.host = target.host;
        r.port = target.port;
        r.path = proxy ? proxy->kind : core::ProbePathKind::Direct;
        r.actual_path = core::describe_path(proxy);
        r.timestamp = core::Clock::now();

        auto elapsed_ms = [&] {
            return std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - start).count();
        };
        auto cancelled = [&]() -> core::Result<core::ProbeResult> {
            r.error = core::make_error(core::ErrorCode::Cancelled, "probe", "cancelled");
            r.total_duration_ms = elapsed_ms();
            return r;
        };

        // Pinned connection-address gate: with public net disabled, target.host,
        // proxy->host and any explicit URL host must be strict private IP literals.
        // Every stage receives the exact same literal, so neither local getaddrinfo,
        // WinHTTP, SOCKS5 remote DNS nor hosts overrides can re-resolve a hostname
        // into an unchecked address.
        if (!config.allow_public_net) {
            bool url_ok = true;
            if (!target.url.empty()) {
                auto parsed = core::parse_http_url(target.url, target.host);
                url_ok = parsed.ok() && core::is_local_or_private(parsed.value().host);
            }
            const bool scope_ok = url_ok && core::is_local_or_private(target.host) &&
                (!proxy || core::is_local_or_private(proxy->host)) &&
                resolved_addresses_are_private(target.host) &&
                (!proxy || resolved_addresses_are_private(proxy->host));
            if (!scope_ok) {
                r.error = core::make_error(core::ErrorCode::InvalidArgument, "scope",
                    "目标或显式代理未确认为严格本机/私网 IP 字面量；需显式允许公网（低频）");
                r.total_duration_ms = elapsed_ms();
                return r;
            }
        }

        if (token.is_cancelled()) return cancelled();
        if (proxy) {
            r.icmp_interpretation = "not_applicable (ICMP does not traverse HTTP/SOCKS5 proxy)";
            if (!config.tcp_enabled && !config.http_enabled) {
                r.error = core::make_error(core::ErrorCode::Unsupported, "icmp",
                    "ICMP cannot traverse an explicit proxy");
                add_stage(r, "icmp", r.error, 0);
                r.total_duration_ms = elapsed_ms();
                return r;
            }
        }

        // Stage 1: local resolution of the actual connection endpoint only.
        DnsOutcome endpoint;
        {
            auto t0 = std::chrono::steady_clock::now();
            auto dns = probe_dns(proxy ? proxy->host : target.host, config.timeout_ms, token);
            auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - t0).count();
            add_stage(r, proxy ? "dns_proxy" : "dns", dns.ok() ? core::ProbeError{} : dns.error(), ms);
            if (!dns.ok()) {
                r.error = dns.error();
                if (proxy && r.error.code != core::ErrorCode::Cancelled) {
                    r.error = core::make_error(core::ErrorCode::ProxyFailure, "dns_proxy",
                        "cannot resolve explicit proxy endpoint", dns.error().raw_code);
                }
                r.total_duration_ms = elapsed_ms();
                return r;
            }
            endpoint = std::move(dns.value());
        }

        const bool direct = !proxy.has_value();
        std::optional<IcmpOutcome> icmp_outcome;
        std::optional<TcpOutcome> tcp_outcome;

        // Stage 2: ICMP (only meaningful on direct path; proxies do not carry ICMP).
        if (config.icmp_enabled && direct) {
            if (token.is_cancelled()) return cancelled();
            auto t0 = std::chrono::steady_clock::now();
            core::Result<IcmpOutcome> icmp = endpoint.first_ipv4.empty()
                ? core::Result<IcmpOutcome>(core::make_error(core::ErrorCode::Unsupported, "icmp",
                    "ICMP requires an IPv4 target"))
                : probe_icmp(endpoint.first_ipv4, config.samples, config.sample_interval_ms,
                             config.timeout_ms, token);
            auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - t0).count();
            if (icmp.ok()) {
                icmp_outcome = std::move(icmp.value());
                r.icmp_rtt_ms = std::move(icmp_outcome->rtt_ms);
                r.icmp_sent = icmp_outcome->sent;
                r.icmp_received = icmp_outcome->received;
                if (r.icmp_received == 0) {
                    const int code = icmp_outcome->last_status_code;
                    const bool timeout = code == IP_REQ_TIMED_OUT || code == ERROR_TIMEOUT;
                    add_stage(r, "icmp", core::make_error(
                        timeout ? core::ErrorCode::Timeout : core::ErrorCode::Unreachable,
                        "icmp", "no ICMP echo reply", code), ms);
                } else {
                    add_stage(r, "icmp", {}, ms);
                }
            } else {
                add_stage(r, "icmp", icmp.error(), ms);
            }
        }

        // Stage 3: TCP connect to target (direct) or proxy (explicit proxy path).
        if (config.tcp_enabled) {
            if (token.is_cancelled()) return cancelled();
            const uint16_t connect_port = proxy ? proxy->port : target.port;
            auto t0 = std::chrono::steady_clock::now();
            auto tcp = probe_tcp(endpoint.first_ip, connect_port, config.timeout_ms, token);
            auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - t0).count();
            if (tcp.ok()) {
                tcp_outcome = tcp.value();
                r.tcp_connect_ms = tcp.value().connect_ms;
                add_stage(r, proxy ? "tcp_proxy" : "tcp_target", {}, ms);
            } else {
                core::ProbeError mapped = tcp.error();
                if (proxy && mapped.code != core::ErrorCode::Cancelled) {
                    mapped = core::make_error(core::ErrorCode::ProxyFailure, "tcp_proxy",
                        "cannot connect to explicit proxy: " + mapped.message, mapped.raw_code);
                }
                add_stage(r, proxy ? "tcp_proxy" : "tcp_target", mapped, ms);
            }
        }
        if (direct) {
            r.icmp_interpretation = interpret_icmp(icmp_outcome ? &*icmp_outcome : nullptr,
                                                  tcp_outcome ? &*tcp_outcome : nullptr);
        }

        // Stage 4: HTTP/HTTPS request over the explicitly labelled path.
        if (config.http_enabled) {
            if (token.is_cancelled()) return cancelled();
            const std::string url = make_url(target);
            auto t0 = std::chrono::steady_clock::now();
            core::Result<HttpOutcome> http;
            if (proxy && proxy->kind == core::ProbePathKind::Socks5Proxy) {
                auto parsed = core::parse_http_url(url, target.host);
                if (parsed.ok()) {
                    http = probe_socks5(parsed.value().host, parsed.value().port, url, config.timeout_ms, *proxy, token);
                } else {
                    http = parsed.error();
                }
            } else if (proxy && proxy->kind == core::ProbePathKind::HttpProxy) {
                http = probe_http_proxy(url, config.timeout_ms, *proxy, token);
            } else {
                http = probe_winhttp(url, config.timeout_ms, std::nullopt, token);
            }
            auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - t0).count();
            if (token.is_cancelled()) return cancelled();
            if (http.ok()) {
                r.http_status = http.value().status;
                if (http.value().proxy_auth_rejected) {
                    r.error = core::make_error(core::ErrorCode::ProxyFailure, "http_proxy",
                        "explicit HTTP proxy requires authentication", http.value().status);
                    add_stage(r, "http", r.error, ms, http.value().status);
                } else {
                    r.http_ttfb_ms = http.value().ttfb_ms;
                    add_stage(r, "http", {}, ms, http.value().status);
                    r.success = true;
                }
            } else {
                core::ProbeError err = http.error();
                if (proxy && err.code != core::ErrorCode::Cancelled && err.code != core::ErrorCode::TlsVerificationFailed) {
                    err = core::make_error(core::ErrorCode::ProxyFailure, "http",
                        "explicit proxy request failed: " + err.message, err.raw_code);
                }
                if (proxy && proxy->kind == core::ProbePathKind::HttpProxy && err.raw_code == 407) r.http_status = 407;
                add_stage(r, "http", err, ms, r.http_status.value_or(0));
                r.error = err;
            }
        } else {
            if (token.is_cancelled()) return cancelled();
            r.success = tcp_outcome.has_value() || (icmp_outcome && icmp_outcome->received > 0);
            if (!r.success) r.error = r.stages.back().error;
        }

        r.total_duration_ms = elapsed_ms();
        return r;
    }
};

std::unique_ptr<core::IProbeBackend> make_probe_backend_win32() {
    return std::make_unique<ProbeBackendWin32>();
}

} // namespace netscope::platform
