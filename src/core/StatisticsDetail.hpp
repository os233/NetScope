#pragma once
#include "Statistics.hpp"
#include <span>

namespace netscope::core::detail {

// The input is already sorted. Charts update a bounded ordered prefix in place.
std::optional<double> sorted_percentile(std::span<const double> sorted, double p);

struct RttSeries {
    void add(double rtt);
    std::optional<double> jitter() const;

    std::size_t count = 0;
    double previous = 0;
    double delta_sum = 0;
};

// Shared by the time-window report and the dashboard. A mixed dashboard only
// needs counts, never latency, loss or jitter across unrelated paths.
class WindowAccumulator {
public:
    void add(const ProbeResult& sample, bool include_metrics = true);
    WindowStats finish(bool include_metrics = true) &&;

private:
    WindowStats stats_;
    std::vector<double> latencies_;
    RttSeries rtts_;
    int64_t sent_ = 0;
    int64_t received_ = 0;
};

} // namespace netscope::core::detail
