#include "SessionModel.hpp"
#include "StatisticsDetail.hpp"
#include "Redaction.hpp"
#include <algorithm>
#include <tuple>
#include <utility>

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
    const auto start = now - window;
    const auto end = now + std::chrono::seconds(1);
    core::detail::WindowAccumulator totals;
    const core::ProbeResult* first = nullptr;
    std::string first_path;
    bool mixed = false;
    for (const auto& r : results_) {
        if (r.timestamp < start || r.timestamp > end) continue;
        if (!target_id.empty() && r.target_id != target_id) continue;
        if (path && r.path != *path) continue;
        if (!mixed || !actual_path.empty()) {
            auto endpoint = core::redact_credentials(r.actual_path);
            if (!actual_path.empty() && endpoint != actual_path) continue;
            if (!first) {
                first = &r;
                first_path = std::move(endpoint);
            } else if (r.path != first->path || r.target_id != first->target_id || endpoint != first_path) {
                mixed = true;
            }
        }
        totals.add(r, !mixed);
    }
    auto stats = std::move(totals).finish(!mixed);
    SessionSummary out;
    out.samples = stats.samples;
    out.successes = stats.successes;
    out.failures = stats.samples - stats.successes;
    if (stats.samples) out.success_rate = stats.success_rate;
    out.error_counts = std::move(stats.error_counts);
    out.p50_ms = stats.p50_ms;
    out.p95_ms = stats.p95_ms;
    out.loss_rate = stats.loss_rate;
    out.jitter_ms = stats.jitter_ms;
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
        grouped[{r.path, core::redact_credentials(r.actual_path)}].emplace_back(r.timestamp, *lat);
    }
    std::vector<ChartSeries> out;
    out.reserve(grouped.size());
    for (auto& [key, successes] : grouped) {
        if (successes.size() < 3) continue;
        std::stable_sort(successes.begin(), successes.end(),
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
        s.points.reserve(successes.size() - 2);
        for (const auto& [tp, val] : successes) {
            values.insert(std::lower_bound(values.begin(), values.end(), val), val);
            if (values.size() < 3) continue;
            const double t_sec = std::chrono::duration<double>(tp - start).count();
            ChartPoint pt;
            pt.t_sec = t_sec;
            pt.p50_ms = *core::detail::sorted_percentile(values, 0.50);
            pt.p95_ms = *core::detail::sorted_percentile(values, 0.95);
            pt.successes = values.size();
            s.points.push_back(pt);
        }
        out.push_back(std::move(s));
    }
    return out;
}

} // namespace netscope::gui
