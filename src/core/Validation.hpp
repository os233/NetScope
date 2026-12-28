#pragma once
#include "Types.hpp"

namespace netscope::core {

// Shared input rules used by both CLI and GUI. All failures are InvalidArgument.
Result<ProbeTarget> parse_target_spec(const std::string& spec,
                                      const std::string& url = {},
                                      const std::string& label = {});

struct HttpUrl {
    bool secure = false;
    std::string host;
    uint16_t port = 0;
    std::string request_target; // origin-form path + query, never fragment
    std::string authority() const;
    std::string absolute() const;
};
Result<HttpUrl> parse_http_url(const std::string& url, const std::string& expected_host = {});

// Validates http(s) URL. When expected_host is set, its host must match the URL host.
Result<void> validate_url(const std::string& url, const std::string& expected_host = {});

// Normalizes host:port / scheme=host:port / scheme://host:port to an explicit proxy path.
Result<ProxySpec> parse_proxy_spec(const std::string& spec,
                                   ProbePathKind expected_kind,
                                   bool allow_credentials = false);

// Strict classification of an IPv4 / IPv6 literal (including IPv4-mapped IPv6).
// No prefix matching, no DNS resolution; returns false for any non-literal or public address.
bool is_local_or_private_ip(const std::string& ip);

// Pure, network-free scope check: strict loopback / RFC1918 / link-local / IPv6 ULA
// IP literals only (including IPv4-mapped IPv6). No hostnames or DNS lookups; used to
// gate public-net access for both targets and explicit proxy endpoints.
bool is_local_or_private(const std::string& host);

// Same network-scope policy for target and proxy endpoints; all failures are InvalidArgument.
Result<void> validate_network_scope(const std::string& host,
                                    uint16_t port,
                                    bool allow_public_net,
                                    const std::string& endpoint_role);

} // namespace netscope::core
