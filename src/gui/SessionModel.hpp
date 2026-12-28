#pragma once
#include "Statistics.hpp"
#include "Types.hpp"
#include <chrono>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace netscope::gui {

// Pure C++ session data layer: no Qt dependency so it can be unit-tested offline.
// All metrics are derived solely from real ProbeResult samples in the active time window.
struct ChartPoint {
    double t_sec = 0.0; // seconds since window start
    double p50_ms = 0.0;
    double p95_ms = 0.0;
    std::size_t successes = 0;
};

struct ChartSeries {
    std::string label;
    core::ProbePathKind path = core::ProbePathKind::Direct;
    std::string actual_path; // desensitized actual path / proxy endpoint identity
    std::vector<ChartPoint> points;
};

// Per-run progress counter: never derives its denominator from mutable UI controls
// or from cumulative session results.
struct RunProgress {
    int planned = 0;
    int completed = 0;

    void start(int job_count) {
        planned = job_count > 0 ? job_count : 0;
        completed = 0;
    }
    void on_result() {
        if (planned > 0 && completed < planned) ++completed;
    }
    int percent() const noexcept {
        return planned > 0 ? (completed * 100) / planned : 0;
    }
};

struct SessionSummary {
    std::size_t samples = 0;
    std::size_t successes = 0;
    std::size_t failures = 0;
    std::optional<double> success_rate;
    std::optional<double> p50_ms;
    std::optional<double> p95_ms;
    std::optional<double> loss_rate;
    std::optional<double> jitter_ms;
    std::map<std::string, int> error_counts;
};

class SessionModel {
public:
    static constexpr std::size_t kMaxResults = 200;

    void append(core::ProbeResult r);
    void clear() noexcept { results_.clear(); }
    const std::vector<core::ProbeResult>& results() const noexcept { return results_; }
    std::vector<std::string> target_ids() const;
    std::vector<core::WindowStats> grouped_stats(std::chrono::seconds window,
                                                 core::TimePoint now = core::Clock::now()) const;
    SessionSummary summary(std::chrono::seconds window,
                           const std::string& target_id = {},
                           std::optional<core::ProbePathKind> path = std::nullopt,
                           core::TimePoint now = core::Clock::now(),
                           const std::string& actual_path = {}) const;
    // One series per explicit path for a single target. Only successful samples are plotted;
    // points with fewer than 3 successful samples are omitted ("unknown").
    std::vector<ChartSeries> chart_series(const std::string& target_id,
                                          std::chrono::seconds window,
                                          core::TimePoint now = core::Clock::now()) const;

private:
    std::vector<core::ProbeResult> results_;
};

} // namespace netscope::gui
