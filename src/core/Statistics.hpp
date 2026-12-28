#pragma once
#include "Types.hpp"
#include <chrono>
#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace netscope::core {

struct WindowStats {
    std::string target_id;
    ProbePathKind path = ProbePathKind::Direct;
    std::string actual_path; // desensitized actual path / proxy endpoint identity

    int window_seconds = 60;
    std::size_t samples = 0;
    std::size_t successes = 0;
    double success_rate = 0.0;
    std::optional<double> p50_ms; // nullopt when successful samples < 3 ("unknown")
    std::optional<double> p95_ms;
    std::optional<double> loss_rate; // ICMP packet loss ratio
    std::optional<double> jitter_ms; // mean adjacent RTT delta
    std::map<std::string, int> error_counts;
};

// Requires at least 3 samples; returns nullopt otherwise.
std::optional<double> percentile(std::vector<double> samples, double p);
std::optional<double> mean_jitter(const std::vector<double>& rtt_ms);
// Representative latency of a successful probe: HTTP TTFB > TCP connect > mean ICMP RTT.
std::optional<double> representative_latency_ms(const ProbeResult& result);
std::vector<WindowStats> compute_stats(const std::vector<ProbeResult>& results,
                                      std::chrono::seconds window,
                                      TimePoint now = Clock::now());

} // namespace netscope::core
