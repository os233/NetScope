#include "Statistics.hpp"
#include "Redaction.hpp"
#include <algorithm>
#include <cmath>
#include <numeric>
#include <tuple>

namespace netscope::core {

std::optional<double> percentile(std::vector<double> samples, double p) {
    if (samples.size() < 3 || p < 0.0 || p > 1.0) return std::nullopt;
    std::sort(samples.begin(), samples.end());
    const double pos = p * static_cast<double>(samples.size() - 1);
    const std::size_t lo = static_cast<std::size_t>(std::floor(pos));
    const std::size_t hi = static_cast<std::size_t>(std::ceil(pos));
    if (lo == hi) return samples[lo];
    const double frac = pos - static_cast<double>(lo);
    return samples[lo] * (1.0 - frac) + samples[hi] * frac;
}

std::optional<double> mean_jitter(const std::vector<double>& rtt_ms) {
    if (rtt_ms.size() < 2) return std::nullopt;
    double total = 0.0;
    for (std::size_t i = 1; i < rtt_ms.size(); ++i) {
        total += std::abs(rtt_ms[i] - rtt_ms[i - 1]);
    }
    return total / static_cast<double>(rtt_ms.size() - 1);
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

std::vector<WindowStats> compute_stats(const std::vector<ProbeResult>& results,
                                       std::chrono::seconds window,
                                       TimePoint now) {
    struct Key {
        std::string target_id;
        ProbePathKind path;
        std::string actual_path; // desensitized proxy endpoint / actual path identity
        bool operator<(const Key& o) const {
            return std::tie(target_id, path, actual_path) <
                   std::tie(o.target_id, o.path, o.actual_path);
        }
    };
    std::map<Key, WindowStats> groups;
    std::map<Key, std::vector<double>> latencies;
    std::map<Key, std::vector<double>> icmp_rtts;
    std::map<Key, std::pair<int, int>> icmp_counts;
    const auto window_ms = std::chrono::duration_cast<Milliseconds>(window).count();

    for (const auto& r : results) {
        const auto age = std::chrono::duration_cast<Milliseconds>(now - r.timestamp).count();
        if (age < -1000 || age > window_ms) continue;
        Key key{r.target_id, r.path, redact_credentials(r.actual_path)};
        auto& st = groups[key];
        st.target_id = r.target_id;
        st.path = r.path;
        st.actual_path = key.actual_path;
        st.window_seconds = static_cast<int>(window.count());
        ++st.samples;
        if (r.success) ++st.successes;
        else ++st.error_counts[error_code_name(r.error.code)];

        // Only successful probes contribute latency; a failed sample may carry partial
        // tcp/ttfb/ICMP timings from earlier stages and must never skew p50/p95.
        if (r.success) {
            if (auto lat = representative_latency_ms(r)) latencies[key].push_back(*lat);
        }
        icmp_counts[key].first += r.icmp_sent;
        icmp_counts[key].second += r.icmp_received;
        for (double v : r.icmp_rtt_ms) icmp_rtts[key].push_back(v);
    }

    std::vector<WindowStats> out;
    out.reserve(groups.size());
    for (auto& [key, st] : groups) {
        if (st.samples > 0) {
            st.success_rate = static_cast<double>(st.successes) / static_cast<double>(st.samples);
        }
        st.p50_ms = percentile(latencies[key], 0.50);
        st.p95_ms = percentile(latencies[key], 0.95);
        const auto& counts = icmp_counts[key];
        if (counts.first > 0) {
            st.loss_rate = static_cast<double>(counts.first - counts.second) / static_cast<double>(counts.first);
        }
        st.jitter_ms = mean_jitter(icmp_rtts[key]);
        out.push_back(std::move(st));
    }
    return out;
}

} // namespace netscope::core
