#include "TestHarness.hpp"
#include "SessionModel.hpp"
#include <algorithm>
#include <cmath>

using namespace netscope;

namespace {

core::ProbeResult make_result(const std::string& target, core::ProbePathKind path,
                              bool ok, double ttfb, core::TimePoint tp) {
    core::ProbeResult r;
    r.target_id = target;
    r.target_label = target;
    r.path = path;
    r.timestamp = tp;
    r.success = ok;
    r.http_ttfb_ms = ttfb;
    r.icmp_sent = 2;
    r.icmp_received = 1;
    r.icmp_rtt_ms = {4.0, 8.0};
    if (!ok) r.error = core::make_error(core::ErrorCode::ProxyFailure, "http", "proxy down", 10060);
    return r;
}

} // namespace

NS_TEST(session, summary_excludes_failed_latency_and_respects_window) {
    const auto now = core::Clock::now();
    netscope::gui::SessionModel model;
    for (double v : {10.0, 20.0, 30.0}) {
        model.append(make_result("A:80", core::ProbePathKind::Direct, true, v, now));
    }
    model.append(make_result("A:80", core::ProbePathKind::Direct, false, 9999.0, now));
    model.append(make_result("A:80", core::ProbePathKind::HttpProxy, true, 200.0, now));
    model.append(make_result("B:80", core::ProbePathKind::Direct, true, 5.0, now - std::chrono::seconds(600)));

    auto all = model.summary(std::chrono::seconds(300), "A:80", core::ProbePathKind::Direct, now);
    CHECK_EQ(all.samples, 4u);
    CHECK_EQ(all.successes, 3u);
    CHECK_EQ(all.failures, 1u);
    CHECK_EQ(all.error_counts.at("ProxyFailure"), 1);
    CHECK(std::abs(*all.success_rate - 0.75) < 0.001);
    CHECK(std::abs(*all.p50_ms - 20.0) < 0.001);
    CHECK(std::abs(*all.p95_ms - 29.0) < 0.001);
    CHECK(std::abs(*all.loss_rate - 0.5) < 0.001);
    CHECK(std::abs(*all.jitter_ms - 4.0) < 0.001);

    auto proxy = model.summary(std::chrono::seconds(300), "A:80", core::ProbePathKind::HttpProxy, now);
    CHECK_EQ(proxy.samples, 1u);
    CHECK(!proxy.p50_ms.has_value()); // <3 successes -> unknown
    auto old = model.summary(std::chrono::seconds(300), "B:80", {}, now);
    CHECK_EQ(old.samples, 0u);
    return 0;
}

NS_TEST(session, chart_series_grouped_by_target_and_path) {
    const auto now = core::Clock::now();
    const auto start = now - std::chrono::seconds(60);
    netscope::gui::SessionModel model;
    model.append(make_result("A:80", core::ProbePathKind::Direct, true, 10.0, start + std::chrono::seconds(1)));
    model.append(make_result("A:80", core::ProbePathKind::Direct, true, 20.0, start + std::chrono::seconds(2)));
    model.append(make_result("A:80", core::ProbePathKind::Direct, false, 9000.0, start + std::chrono::seconds(3)));
    model.append(make_result("A:80", core::ProbePathKind::Direct, true, 30.0, start + std::chrono::seconds(4)));
    model.append(make_result("A:80", core::ProbePathKind::HttpProxy, true, 100.0, start + std::chrono::seconds(5)));
    model.append(make_result("A:80", core::ProbePathKind::HttpProxy, true, 120.0, start + std::chrono::seconds(6)));
    model.append(make_result("A:80", core::ProbePathKind::HttpProxy, true, 140.0, start + std::chrono::seconds(7)));
    model.append(make_result("B:80", core::ProbePathKind::Direct, true, 500.0, start + std::chrono::seconds(8)));

    auto series = model.chart_series("A:80", std::chrono::seconds(60), now);
    CHECK_EQ(series.size(), 2u);
    CHECK_EQ(series[0].path, core::ProbePathKind::Direct);
    CHECK_EQ(series[0].points.size(), 1u); // only the 3rd success reaches >=3 samples
    CHECK(std::abs(series[0].points[0].p50_ms - 20.0) < 0.001);
    CHECK(std::abs(series[0].points[0].p95_ms - 29.0) < 0.001);
    CHECK(series[0].points[0].successes == 3u);
    CHECK_EQ(series[1].path, core::ProbePathKind::HttpProxy);
    CHECK_EQ(series[1].points.size(), 1u);
    CHECK(std::abs(series[1].points[0].p50_ms - 120.0) < 0.001);

    auto groups = model.grouped_stats(std::chrono::seconds(60), now);
    CHECK_EQ(groups.size(), 3u); // A direct, A http_proxy, B direct
    CHECK_EQ(model.target_ids().size(), 2u);
    return 0;
}

NS_TEST(session, every_chart_prefix_matches_stable_reference) {
    const auto now = core::Clock::now();
    const auto start = now - std::chrono::seconds(60);
    gui::SessionModel model;
    std::vector<std::pair<int, double>> reference;
    for (int i = 0; i < 200; ++i) {
        const int second = (i * 17) % 11;
        const bool ok = i % 7 != 0;
        const double value = (i * 37) % 293 + 0.125;
        auto sample = make_result("host", core::ProbePathKind::Direct, ok, value,
                                  start + std::chrono::seconds(second));
        model.append(std::move(sample));
        if (ok) reference.emplace_back(second, value);
    }
    std::stable_sort(reference.begin(), reference.end(),
                     [](auto a, auto b) { return a.first < b.first; });
    auto chart = model.chart_series("host", std::chrono::seconds(60), now);
    CHECK_EQ(chart.size(), 1u);
    CHECK_EQ(chart.front().points.size(), reference.size() - 2);
    std::vector<double> values;
    for (const auto& [sec, latency] : reference) {
        values.push_back(latency);
        if (values.size() < 3) continue;
        const auto& point = chart.front().points[values.size() - 3];
        CHECK_EQ(point.t_sec, static_cast<double>(sec));
        CHECK_EQ(point.successes, values.size());
        CHECK_EQ(point.p50_ms, core::percentile(values, 0.50).value());
        CHECK_EQ(point.p95_ms, core::percentile(values, 0.95).value());
    }
    const auto groups = model.grouped_stats(std::chrono::seconds(60), now);
    const auto summary = model.summary(std::chrono::seconds(60), {}, {}, now);
    CHECK_EQ(groups.size(), 1u);
    CHECK_EQ(groups.front().p95_ms, summary.p95_ms);
    CHECK_EQ(groups.front().p50_ms, summary.p50_ms);
    CHECK_EQ(groups.front().p95_ms.value(), chart.front().points.back().p95_ms);
    CHECK_EQ(groups.front().jitter_ms, summary.jitter_ms);
    return 0;
}

NS_TEST(session, submillisecond_window_edges_and_rtt_order_agree) {
    const auto now = core::Clock::now();
    const auto window = std::chrono::seconds(60);
    gui::SessionModel model;
    const auto start = now - window;
    const auto end = now + std::chrono::seconds(1);
    int index = 0;
    for (auto time : {start - std::chrono::microseconds(1), start, now, end,
                      end + std::chrono::microseconds(1)}) {
        auto sample = make_result("host", core::ProbePathKind::Direct, true, 10.0, time);
        sample.icmp_rtt_ms = {static_cast<double>(index * index)};
        model.append(std::move(sample));
        ++index;
    }
    auto summary = model.summary(window, {}, {}, now);
    const auto groups = model.grouped_stats(window, now);
    CHECK_EQ(groups.size(), 1u);
    CHECK_EQ(groups.front().samples, 3u);
    CHECK_EQ(groups.front().samples, summary.samples);
    CHECK_EQ(summary.jitter_ms.value(), 4.0);
    CHECK_EQ(groups.front().jitter_ms, summary.jitter_ms);
    CHECK_EQ(model.chart_series("host", window, now).front().points.size(), 1u);
    return 0;
}

NS_TEST(session, run_progress_does_not_accumulate_across_runs) {
    netscope::gui::RunProgress p;
    p.start(5);
    CHECK_EQ(p.percent(), 0);
    for (int i = 0; i < 5; ++i) p.on_result();
    CHECK_EQ(p.percent(), 100);
    p.start(3); // second run must reset; cumulative session size is irrelevant
    CHECK_EQ(p.percent(), 0);
    p.on_result();
    CHECK_EQ(p.percent(), 33);
    p.on_result(); // 本轮 2/3：尚未完成，不得提前 100%
    CHECK_EQ(p.completed, 2);
    CHECK_EQ(p.percent(), 66);
    CHECK(p.percent() < 100);
    p.on_result();
    CHECK_EQ(p.percent(), 100);
    p.on_result(); // clamped, never exceeds 100
    CHECK_EQ(p.percent(), 100);
    return 0;
}

NS_TEST(session, chart_series_isolate_distinct_proxy_endpoints) {
    const auto now = core::Clock::now();
    const auto start = now - std::chrono::seconds(60);
    netscope::gui::SessionModel model;
    auto add = [&](const std::string& actual_path, bool ok, double ttfb, int sec) {
        auto r = make_result("A:443", core::ProbePathKind::HttpProxy, ok, ttfb, start + std::chrono::seconds(sec));
        r.actual_path = actual_path;
        model.append(std::move(r));
    };
    for (int i = 0; i < 3; ++i) add("http://127.0.0.1:18080 [proxy-side DNS]", true, 20.0 + i, i + 1);
    for (int i = 0; i < 3; ++i) add("http://127.0.0.1:18082 [proxy-side DNS]", true, 120.0 + i, i + 4);

    auto series = model.chart_series("A:443", std::chrono::seconds(60), now);
    CHECK_EQ(series.size(), 2u);
    CHECK_EQ(series[0].path, core::ProbePathKind::HttpProxy);
    CHECK(series[0].actual_path.find("18080") != std::string::npos ||
          series[1].actual_path.find("18080") != std::string::npos);
    CHECK(series[0].actual_path != series[1].actual_path);
    return 0;
}

NS_TEST(session, mixed_dashboard_only_aggregate_counts) {
    const auto now = core::Clock::now();
    gui::SessionModel m;
    m.append(make_result("A:80", core::ProbePathKind::Direct, true, 3.0, now));
    m.append(make_result("A:80", core::ProbePathKind::HttpProxy, true, 30.0, now));
    m.append(make_result("B:80", core::ProbePathKind::Direct, true, 300.0, now));
    auto s = m.summary(std::chrono::seconds(300), {}, {}, now);
    CHECK_EQ(s.successes, 3u);
    CHECK_EQ(s.samples, 3u);
    CHECK_EQ(s.success_rate.value_or(0), 1.0);
    CHECK(!s.p50_ms.has_value());
    CHECK(!s.p95_ms.has_value());
    CHECK(!s.loss_rate.has_value());
    CHECK(!s.jitter_ms.has_value());
    CHECK_EQ(m.grouped_stats(std::chrono::seconds(300), now).size(), 3u);
    return 0;
}
