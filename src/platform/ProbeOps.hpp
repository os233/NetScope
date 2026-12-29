#pragma once
#include "CancellationToken.hpp"
#include "Error.hpp"
#include "Types.hpp"
#include "WinHandle.hpp"
#include <ws2tcpip.h>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace netscope::platform {

struct DnsOutcome {
    std::string first_ip;
    int64_t duration_ms = 0;
    std::string first_ipv4; // ICMPv4 can use a later IPv4 answer on dual-stack hosts.
};

struct TcpOutcome {
    double connect_ms = 0.0;
};

struct IcmpOutcome {
    std::vector<double> rtt_ms;
    int sent = 0;
    int received = 0;
    int last_status_code = 0; // IP_SUCCESS or IcmpSendEcho status of last reply
    int64_t duration_ms = 0;
};

struct HttpOutcome {
    int status = 0;
    double ttfb_ms = 0.0; // legacy name: elapsed until complete response headers
    int64_t duration_ms = 0;
    bool proxy_auth_rejected = false;
};

core::Result<DnsOutcome> probe_dns(const std::string& host, int timeout_ms,
                                  const core::CancellationToken& token);
core::Result<TcpOutcome> probe_tcp(const std::string& host, uint16_t port, int timeout_ms,
                                  const core::CancellationToken& token);
core::Result<IcmpOutcome> probe_icmp(const std::string& host, int samples, int interval_ms,
                                    int timeout_ms, const core::CancellationToken& token);
// Explicit path: WinHTTP NO_PROXY forced direct; named proxy is intentionally not used
// because WinHTTP can silently fall back to direct when a named proxy fails.
core::Result<HttpOutcome> probe_winhttp(const std::string& url, int timeout_ms,
                                       const std::optional<core::ProxySpec>& http_proxy,
                                       const core::CancellationToken& token);
// Explicit HTTP proxy (RFC 7230 absolute-form / CONNECT + Schannel TLS), never falls back.
core::Result<HttpOutcome> probe_http_proxy(const std::string& url, int timeout_ms,
                                          const core::ProxySpec& proxy,
                                          const core::CancellationToken& token);
// SOCKS5 RFC1928 CONNECT + HTTP/1.1 or Schannel TLS (certificate verification enforced).
core::Result<HttpOutcome> probe_socks5(const std::string& host, uint16_t port, const std::string& url,
                                      int timeout_ms, const core::ProxySpec& proxy,
                                      const core::CancellationToken& token);

// Pure address judgement: true only for strict loopback/private IP literals.
// Never performs DNS resolution or connects; reserved names/hostnames are rejected.
bool resolved_addresses_are_private(const std::string& host);

// Non-blocking cancellable connect; returns an owned connected socket.
core::Result<ScopedSocket> connect_socket(const std::string& host, uint16_t port, int timeout_ms,
                                         const core::CancellationToken& token);

// Shared helpers for socket timeouts and error classification.
bool set_socket_timeouts(SOCKET s, int timeout_ms);
core::ErrorCode classify_wsa_error(int wsa_error) noexcept;
core::ProbeError socket_error(std::string stage, int wsa_error);

} // namespace netscope::platform
