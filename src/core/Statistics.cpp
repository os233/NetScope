#include "StatisticsDetail.hpp"
#include "Redaction.hpp"
#include <algorithm>
#include <cmath>
#include <numeric>
#include <string_view>
#include <tuple>
#include <utility>

namespace netscope::core {

std::optional<double> detail::sorted_percentile(std::span<const double> samples, double p) {
    if (samples.size() < 3 || !(p >= 0.0 && p <= 1.0)) return std::nullopt;
    const double pos = p * static_cast<double>(samples.size() - 1);
    const std::size_t lo = static_cast<std::size_t>(std::floor(pos));
    const std::size_t hi = static_cast<std::size_t>(std::ceil(pos));
    if (lo == hi) return samples[lo];
    const double frac = pos - static_cast<double>(lo);
    return samples[lo] * (1.0 - frac) + samples[hi] * frac;
}

std::optional<double> percentile(std::vector<double> samples, double p) {
    std::sort(samples.begin(), samples.end());
    return detail::sorted_percentile(samples, p);
}

void detail::RttSeries::add(double rtt) {
    if (count) delta_sum += std::abs(rtt - previous);
    previous = rtt;
    ++count;
}

std::optional<double> detail::RttSeries::jitter() const {
    if (count < 2) return std::nullopt;
    return delta_sum / static_cast<double>(count - 1);
}

std::optional<double> mean_jitter(const std::vector<double>& rtt_ms) {
    detail::RttSeries rtts;
    for (double v : rtt_ms) rtts.add(v);
    return rtts.jitter();
}

std::optional<double> representative_latency_ms(const ProbeResult& result) {
    if (result.http_ttfb_ms) return result.http_ttfb_ms;
    if (result.tcp_connect_ms) return result.tcp_connect_ms;
    if (!result.icmp_rtt_ms.empty()) {
        double sum = std::accumulate(result.icmp_rtt_ms.begin(), result.icmp_rtt_ms.end(), 0.0);
        return sum / static_cast<double>(result.icmp_rtt_ms.size());
    }
    return std::nullopt;
}

void detail::WindowAccumulator::add(const ProbeResult& r, bool include_metrics) {
    ++stats_.samples;
    if (r.success) ++stats_.successes;
    else ++stats_.error_counts[error_code_name(r.error.code)];
    if (!include_metrics) return;
    // Partial timings on a failed request never contribute to latency percentiles.
    if (r.success) {
        if (auto latency = representative_latency_ms(r)) latencies_.push_back(*latency);
    }
    sent_ += r.icmp_sent;
    received_ += r.icmp_received;
    for (double v : r.icmp_rtt_ms) rtts_.add(v);
}

WindowStats detail::WindowAccumulator::finish(bool include_metrics) && {
    if (stats_.samples) {
        stats_.success_rate = static_cast<double>(stats_.successes) / static_cast<double>(stats_.samples);
    }
    if (include_metrics) {
        std::sort(latencies_.begin(), latencies_.end());
        stats_.p50_ms = sorted_percentile(latencies_, 0.50);
        stats_.p95_ms = sorted_percentile(latencies_, 0.95);
        if (sent_ > 0) stats_.loss_rate = static_cast<double>(sent_ - received_) / static_cast<double>(sent_);
        stats_.jitter_ms = rtts_.jitter();
    }
    return std::move(stats_);
}

std::vector<WindowStats> compute_stats(const std::vector<ProbeResult>& results,
                                       std::chrono::seconds window,
                                       TimePoint now) {
    // Target IDs refer to the immutable input and are copied once per output group.
    using Key = std::tuple<std::string_view, ProbePathKind, std::string>;
    std::map<Key, detail::WindowAccumulator> groups;
    const auto start = now - window;
    const auto end = now + std::chrono::seconds(1);
    for (const auto& r : results) {
        if (r.timestamp < start || r.timestamp > end) continue;
        groups[{r.target_id, r.path, redact_credentials(r.actual_path)}].add(r);
    }
    std::vector<WindowStats> out;
    out.reserve(groups.size());
    for (auto& [key, group] : groups) {
        auto stats = std::move(group).finish();
        const auto& [id, kind, actual_path] = key;
        stats.target_id = id;
        stats.path = kind;
        stats.actual_path = actual_path;
        stats.window_seconds = static_cast<int>(window.count());
        out.push_back(std::move(stats));
    }
    return out;
}

} // namespace netscope::core
