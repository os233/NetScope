// Independent offline fixture: same target + same HTTPS window, three distinct
// proxy identities A/B/C, followed by a same-protocol proxy-port switch.
// All samples are synthetic; no network access is performed.
#include "TestHarness.hpp"
#include "Exporter.hpp"
#include "Json.hpp"
#include "SessionModel.hpp"
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace netscope;

namespace {

core::ProbeResult fixture_sample(const std::string& target, const std::string& actual_path,
                                 bool ok, double ttfb, core::TimePoint tp, int raw_code = 0) {
    core::ProbeResult r;
    r.target_id = target;
    r.target_label = target;
    r.host = "127.0.0.1";
    r.port = 18443;
    r.path = core::ProbePathKind::HttpProxy;
    r.actual_path = actual_path;
    r.timestamp = tp;
    r.success = ok;
    r.http_ttfb_ms = ttfb;
    r.icmp_sent = 0;
    r.icmp_received = 0;
    if (!ok) {
        r.error = core::make_error(core::ErrorCode::Timeout, "http",
            "http://bob:topsecret@127.0.0.1:18443 timed out", raw_code);
    }
    r.stages.push_back({"http", ok, static_cast<int64_t>(ttfb), ok ? 200 : 0, r.error});
    return r;
}

std::string read_all(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

} // namespace

NS_TEST(fixture, abc_https_proxy_identities_and_port_switch) {
    const std::string target = "https://127.0.0.1:18443/";
    const auto now = core::Clock::now();
    const auto start = now - std::chrono::seconds(120);
    const std::string a_path = "http://127.0.0.1:18080 [proxy-side DNS]";
    const std::string b_path = "http://127.0.0.1:18081 [proxy-side DNS]";
    const std::string c_path = "http://127.0.0.1:18082 [proxy-side DNS]";

    gui::SessionModel model;
    // A: 10/10 successful at 40ms.
    for (int i = 0; i < 10; ++i) {
        model.append(fixture_sample(target, a_path, true, 40.0,
            start + std::chrono::seconds(i + 1)));
    }
    // B: 2/10 successful at 20ms + 8 timeouts carrying partial TTFB (must not pollute latency).
    for (int i = 0; i < 10; ++i) {
        const bool ok = (i < 2);
        model.append(fixture_sample(target, b_path, ok, ok ? 20.0 : 9999.0,
            start + std::chrono::seconds(i + 1), ok ? 0 : 10060));
    }
    // C: 0/10 successful.
    for (int i = 0; i < 10; ++i) {
        model.append(fixture_sample(target, c_path, false, 8888.0,
            start + std::chrono::seconds(i + 1), 10060));

    }

    auto groups = model.grouped_stats(std::chrono::seconds(300), now);
    CHECK_EQ(groups.size(), 3u);
    bool saw_a = false, saw_b = false, saw_c = false;
    double best_qualified_p50 = 1e18;
    for (const auto& g : groups) {
        CHECK_EQ(g.samples, 10u);
        CHECK_EQ(g.path, core::ProbePathKind::HttpProxy);
        CHECK_EQ(g.target_id, target);
        if (g.actual_path == a_path) {
            saw_a = true;
            CHECK_EQ(g.successes, 10u);
            CHECK(std::abs(g.success_rate - 1.0) < 1e-9);
            CHECK(g.error_counts.empty());
            CHECK(g.p50_ms.has_value() && g.p95_ms.has_value());
            CHECK(std::abs(*g.p50_ms - 40.0) < 1e-6);
            CHECK(std::abs(*g.p95_ms - 40.0) < 1e-6);
            best_qualified_p50 = *g.p50_ms;
        } else if (g.actual_path == b_path) {
            saw_b = true;
            CHECK_EQ(g.successes, 2u);
            CHECK(std::abs(g.success_rate - 0.2) < 1e-9);
            CHECK_EQ(g.error_counts.at("Timeout"), 8);
            CHECK(!g.p50_ms.has_value()); // <3 successes => unknown
            CHECK(!g.p95_ms.has_value());
        } else if (g.actual_path == c_path) {
            saw_c = true;
            CHECK_EQ(g.successes, 0u);
            CHECK(std::abs(g.success_rate - 0.0) < 1e-9);
            CHECK_EQ(g.error_counts.at("Timeout"), 10);
            CHECK(!g.p50_ms.has_value());
            CHECK(!g.p95_ms.has_value());
        }
    }
    CHECK(saw_a && saw_b && saw_c);
    CHECK(best_qualified_p50 < 50.0); // B's 20ms is never ranked as best with 2/10 successes.

    auto sa = model.summary(std::chrono::seconds(300), target, core::ProbePathKind::HttpProxy, now, a_path);
    auto sb = model.summary(std::chrono::seconds(300), target, core::ProbePathKind::HttpProxy, now, b_path);
    auto sc = model.summary(std::chrono::seconds(300), target, core::ProbePathKind::HttpProxy, now, c_path);
    CHECK_EQ(sa.successes, 10u);
    CHECK_EQ(sa.failures, 0u);
    CHECK_EQ(sb.successes, 2u);
    CHECK_EQ(sb.failures, 8u);
    CHECK_EQ(sc.failures, 10u);
    CHECK(!sb.p50_ms.has_value() && !sb.p95_ms.has_value());
    CHECK(!sc.p50_ms.has_value() && !sc.p95_ms.has_value());

    // Same protocol, switched to a different local proxy port: isolated group and export.
    const std::string switched_path = "http://127.0.0.1:18083 [proxy-side DNS]";
    gui::SessionModel switched;
    for (int i = 0; i < 3; ++i) {
        switched.append(fixture_sample(target, switched_path, true, 50.0,
            start + std::chrono::seconds(40 + i)));
    }
    auto switched_groups = switched.grouped_stats(std::chrono::seconds(300), now);
    CHECK_EQ(switched_groups.size(), 1u);
    CHECK_EQ(switched_groups[0].actual_path, switched_path);
    CHECK(std::abs(*switched_groups[0].p50_ms - 50.0) < 1e-6);

    std::vector<core::ProbeResult> combined = model.results();
    combined.insert(combined.end(), switched.results().begin(), switched.results().end());
    auto dir = std::filesystem::temp_directory_path() / "netscope_fixture_abc";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir);
    auto json_file = dir / "abc.json";
    auto csv_file = dir / "abc.csv";
    CHECK(storage::export_json(combined, json_file).ok());
    CHECK(storage::export_csv(combined, csv_file).ok());

    const std::string jtext = read_all(json_file);
    const std::string ctext = read_all(csv_file);
    CHECK(jtext.find("topsecret") == std::string::npos);
    CHECK(ctext.find("topsecret") == std::string::npos);
    CHECK(jtext.find("10060") != std::string::npos);
    CHECK(ctext.find("10060") != std::string::npos);
    CHECK(jtext.find("18080") != std::string::npos);
    CHECK(jtext.find("18083") != std::string::npos);
    CHECK(ctext.find("18080") != std::string::npos);
    CHECK(ctext.find("18083") != std::string::npos);
    auto parsed = storage::Json::parse(jtext);
    CHECK(parsed.has_value());
    CHECK_EQ(parsed->as_object().at("count").as_number(), 33.0);
    bool saw_redacted_err = false;
    for (const auto& item : parsed->as_object().at("results").as_array()) {
        const auto& o = item.as_object();
        CHECK(o.at("error_stage").is_string());
        CHECK(o.at("raw_code").is_number());
        CHECK(!o.at("actual_path").as_string().empty());
        if (!o.at("success").as_bool() &&
            o.at("error_message").as_string() == "http://***:***@127.0.0.1:18443 timed out") {
            saw_redacted_err = true;
        }
    }
    CHECK(saw_redacted_err);
    std::filesystem::remove_all(dir, ec);
    return 0;
}
