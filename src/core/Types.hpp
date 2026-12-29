#pragma once
#include "Error.hpp"
#include <chrono>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace netscope::core {

using Clock = std::chrono::system_clock;
using TimePoint = Clock::time_point;
using Milliseconds = std::chrono::milliseconds;

enum class ProbePathKind { Direct = 0, HttpProxy = 1, Socks5Proxy = 2 };
const char* path_kind_name(ProbePathKind kind) noexcept;

struct ProxySpec {
    ProbePathKind kind = ProbePathKind::HttpProxy;
    std::string host;
    uint16_t port = 0;
    std::string username;
    std::string password;
    std::string display() const; // credentials always masked
};

std::string describe_path(const std::optional<ProxySpec>& proxy);

struct ProbeTarget {
    std::string id;
    std::string host;
    uint16_t port = 443;
    std::string url; // optional explicit URL for HTTP probe; derived from host when empty
    std::string label;
};

struct ProbeConfig {
    int timeout_ms = 3000;
    int samples = 5;
    int sample_interval_ms = 100;
    int max_concurrency = 4;
    bool icmp_enabled = true;
    bool tcp_enabled = true;
    bool http_enabled = true;
    bool allow_public_net = false;
};

struct ProbeStage {
    std::string name;
    bool ok = false;
    int64_t duration_ms = -1;
    int http_status = 0;
    ProbeError error{};
};

struct ProbeResult {
    std::string target_id;
    std::string target_label;
    std::string host;
    uint16_t port = 0;
    ProbePathKind path = ProbePathKind::Direct;
    std::string actual_path; // human-readable, always explicit
    TimePoint timestamp = Clock::now();
    bool success = false;
    ProbeError error{};
    std::vector<ProbeStage> stages;
    std::vector<double> icmp_rtt_ms;
    int icmp_sent = 0;
    int icmp_received = 0;
    std::string icmp_interpretation;
    std::optional<double> tcp_connect_ms;
    std::optional<int> http_status;
    std::optional<double> http_ttfb_ms;
    int64_t total_duration_ms = 0;
};

struct AdapterInfo {
    std::string name;
    std::string description;
    std::vector<std::string> ipv4;
    std::vector<std::string> ipv6;
    std::string mac_masked;
    bool up = false;
};

struct RouteInfo {
    std::string destination;
    std::string mask;
    std::string gateway;
    std::string interface_name;
    int metric = 0;
};

struct DnsInfo {
    std::string suffix;
    std::vector<std::string> servers;
};

struct SystemProxyInfo {
    bool enabled = false;
    std::string server_redacted; // credentials masked
    std::string bypass;
    std::string source = "WinINet Internet Settings (read-only)";
};

struct SystemSnapshot {
    TimePoint timestamp = Clock::now();
    std::vector<AdapterInfo> adapters;
    std::vector<RouteInfo> routes;
    std::vector<DnsInfo> dns;
    SystemProxyInfo proxy;
};

Result<ProxySpec> parse_proxy(const std::string& scheme_host_port, bool allow_credentials = false);

std::string format_time_iso(TimePoint tp);
std::optional<TimePoint> try_parse_time_iso(const std::string& s);
TimePoint parse_time_iso(const std::string& s);

} // namespace netscope::core
