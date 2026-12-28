#include "SessionModel.hpp"
#include "Statistics.hpp"
#include "Redaction.hpp"
#include <algorithm>
#include <cmath>
#include <tuple>
#include <set>

namespace netscope::gui {

void SessionModel::append(core::ProbeResult r) {
    if (results_.size() >= kMaxResults) {
        results_.erase(results_.begin(), results_.begin() + static_cast<long>(results_.size() - kMaxResults + 1));
    }
    results_.push_back(std::move(r));
}

std::vector<std::string> SessionModel::target_ids() const {
    std::vector<std::string> out;
    for (const auto& r : results_) {
        if (std::find(out.begin(), out.end(), r.target_id) == out.end()) out.push_back(r.target_id);
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::vector<core::WindowStats> SessionModel::grouped_stats(std::chrono::seconds window,
                                                           core::TimePoint now) const {
    return core::compute_stats(results_, window, now);
}

SessionSummary SessionModel::summary(std::chrono::seconds window,
                                                   const std::string& target_id,
                                                   std::optional<core::ProbePathKind> path,
                                                   core::TimePoint now,
                                                   const std::string& actual_path) const {
    const auto window_ms = std::chrono::duration_cast<core::Milliseconds>(window).count();
    std::vector<double> latencies;
    std::vector<double> icmp_rtts;
    int icmp_sent = 0, icmp_received = 0;
    SessionSummary out;
    std::set<std::tuple<std::string, core::ProbePathKind, std::string>> identities;
    for (const auto& r : results_) {
        if (!target_id.empty() && r.target_id != target_id) continue;
        if (path && r.path != *path) continue;
        if (!actual_path.empty() && core::redact_credentials(r.actual_path) != actual_path) continue;
        const auto age = std::chrono::duration_cast<core::Milliseconds>(now - r.timestamp).count();
        if (age < -1000 || age > window_ms) continue;
        identities.emplace(r.target_id, r.path, core::redact_credentials(r.actual_path));
        ++out.samples;
        if (r.success) {
            ++out.successes;
            if (auto lat = core::representative_latency_ms(r)) latencies.push_back(*lat);
        } else {
            ++out.error_counts[error_code_name(r.error.code)];
        }
        icmp_sent += r.icmp_sent;
        icmp_received += r.icmp_received;
        for (double v : r.icmp_rtt_ms) icmp_rtts.push_back(v);
    }
    out.failures = out.samples - out.successes;
    if (out.samples > 0) {
        out.success_rate = static_cast<double>(out.successes) / static_cast<double>(out.samples);
    }
    if (identities.size() != 1) return out;
    out.p50_ms = core::percentile(latencies, 0.50);
    out.p95_ms = core::percentile(latencies, 0.95);
    if (icmp_sent > 0) {
        out.loss_rate = static_cast<double>(icmp_sent - icmp_received) / static_cast<double>(icmp_sent);
    }
    out.jitter_ms = core::mean_jitter(icmp_rtts);
    return out;
}

namespace {

std::string short_endpoint(const std::string& actual_path) {
    auto bracket = actual_path.find(" [");
    std::string s = (bracket == std::string::npos) ? actual_path : actual_path.substr(0, bracket);
    auto scheme = s.find("://");
    if (scheme != std::string::npos) s = s.substr(scheme + 3);
    // Loopback endpoints differ by port; keep just :port so legend entries stay distinct.
    if (s.rfind("127.0.0.1:", 0) == 0 || s.rfind("localhost:", 0) == 0) return s.substr(s.find(':'));
    if (s.rfind("[::1]:", 0) == 0) return s.substr(s.rfind(':'));
    return s;
}

} // namespace

std::vector<ChartSeries> SessionModel::chart_series(const std::string& target_id,
                                                    std::chrono::seconds window,
                                                    core::TimePoint now) const {
    struct Identity {
        core::ProbePathKind kind;
        std::string actual_path; // desensitized
        bool operator<(const Identity& o) const {
            return std::tie(kind, actual_path) < std::tie(o.kind, o.actual_path);
        }
    };
    std::map<Identity, std::vector<std::pair<core::TimePoint, double>>> grouped;
    if (target_id.empty()) return {};
    const auto start = now - window;
    for (const auto& r : results_) {
        if (r.target_id != target_id || !r.success) continue;
        if (r.timestamp < start || r.timestamp > now + std::chrono::seconds(1)) continue;
        auto lat = core::representative_latency_ms(r);
        if (!lat) continue;
        Identity key{r.path, core::redact_credentials(r.actual_path)};
        grouped[key].emplace_back(r.timestamp, *lat);
    }
    std::vector<ChartSeries> out;
    for (auto& [key, successes] : grouped) {
        std::sort(successes.begin(), successes.end(),
                  [](const auto& a, const auto& b) { return a.first < b.first; });
        ChartSeries s;
        s.path = key.kind;
        s.actual_path = key.actual_path;
        s.label = (key.kind == core::ProbePathKind::Direct)
            ? std::string("直连")
            : (key.kind == core::ProbePathKind::HttpProxy ? std::string("HTTP ") : std::string("S5 "))
              + short_endpoint(key.actual_path);
        std::vector<double> values;
        values.reserve(successes.size());
        for (const auto& [tp, val] : successes) {
            values.push_back(val);
            if (values.size() < 3) continue;
            const double t_sec = std::chrono::duration<double>(tp - start).count();
            ChartPoint pt;
            pt.t_sec = t_sec;
            pt.p50_ms = *core::percentile(values, 0.50);
            pt.p95_ms = *core::percentile(values, 0.95);
            pt.successes = values.size();
            s.points.push_back(pt);
        }
        if (!s.points.empty()) out.push_back(std::move(s));
    }
    return out;
}

} // namespace netscope::gui
