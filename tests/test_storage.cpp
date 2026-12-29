#include "TestHarness.hpp"
#include "Exporter.hpp"
#include "HistoryStore.hpp"
#include "Json.hpp"
#include <filesystem>
#include <fstream>
#include <sstream>

using namespace netscope;

namespace {

std::filesystem::path temp_dir(const std::string& name) {
    auto dir = std::filesystem::temp_directory_path() / ("netscope_test_" + name);
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir);
    return dir;
}

core::ProbeResult sample_result() {
    core::ProbeResult r;
    r.target_id = "mock";
    r.target_label = "本地模拟";
    r.host = "127.0.0.1";
    r.port = 8080;
    r.path = core::ProbePathKind::HttpProxy;
    r.actual_path = "http://***:***@127.0.0.1:7890 [proxy-side DNS]";
    r.success = false;
    r.error = core::make_error(core::ErrorCode::ProxyFailure, "socks5", "http://bob:topsecret@127.0.0.1:1080 failed", 12345);
    r.icmp_sent = 2;
    r.icmp_received = 1;
    r.icmp_rtt_ms = {1.0, 3.0};
    r.tcp_connect_ms = 4.0;
    r.http_status = 502;
    r.http_ttfb_ms = 12.5;
    r.timestamp = core::Clock::now();
    r.stages.push_back({"dns", true, 1, 0, {}});
    r.stages.push_back({"http", false, 10, 0, r.error});
    return r;
}

} // namespace

NS_TEST(storage, json_whitespace_unicode_and_precision) {
    auto parsed = storage::Json::parse(R"({ "a": 1, "text": "\u672c\u5730\uD83D\uDE80\b\f", "array": [ 1, 2 ] })");
    CHECK(parsed);
    CHECK_EQ(parsed->as_object().at("text").as_string(), "本地🚀\b\f");
    const double value = 0.12345678901234567;
    CHECK_EQ(storage::Json::parse(storage::Json(value).dump())->as_number(), value);
    CHECK_EQ(storage::Json::parse("-2.5e+3")->as_number(), -2500.0);
    CHECK(storage::Json::parse(parsed->dump()));
    return 0;
}

NS_TEST(storage, malformed_json_is_not_silently_repaired) {
    for (const std::string text : {"1e", "1e+", ".1", "01", "-01", "1.", "-.1", "1e500",
                                   "\"raw\ncontrol\"", "\"\xC0\x80\"", "\"\xED\xA0\x80\"",
                                   R"("\uD800")", R"("\uDC00")", R"("\uD800\uFFFD")",
                                   R"({"a":1,"a":2})", "\vtrue", "[1,]"}) {
        CHECK(!storage::Json::parse(text));
    }
    CHECK(!storage::Json::parse(std::string(128, '[') + "1" + std::string(128, ']')));
    return 0;
}

NS_TEST(storage, corrupt_records_do_not_become_direct_or_zero_valued_samples) {
    const auto baseline = storage::result_to_json(sample_result());
    for (const auto& [key, bad] : storage::Json::Object{
             {"port", 65536}, {"path", "other_proxy"}, {"success", "false"}, {"http_status", 200.5},
             {"raw_code", 1e50}, {"icmp_sent", -1}, {"icmp_received", 5}, {"tcp_connect_ms", "fast"},
             {"http_ttfb_ms", -3.0}, {"stages", false}, {"icmp_rtt_ms", storage::Json::Array{"oops"}},
             {"timestamp", "2026-02-30T12:34:56.123Z"}, {"target_id", 42}}) {
        auto record = baseline;
        record[key] = bad;
        CHECK(!storage::result_from_json(record).ok());
    }
    auto legacy = baseline;
    legacy["timestamp"] = "2024-02-29T12:34:56Z";
    legacy["icmp_rtt_ms"] = nullptr;
    legacy["stages"] = nullptr;
    legacy["actual_path"] = "http://old:fixture-secret@127.0.0.1:8100";
    auto restored = storage::result_from_json(legacy);
    CHECK(restored.ok());
    CHECK_EQ(restored->actual_path, "http://***:***@127.0.0.1:8100");
    CHECK(restored->icmp_rtt_ms.empty() && restored->stages.empty());
    return 0;
}

NS_TEST(storage, export_empty_results_and_proxy_dns) {
    const auto dir = temp_dir("empty_proxy");
    CHECK(storage::export_json({}, dir / "zero.json").ok());
    std::ifstream input(dir / "zero.json", std::ios::binary);
    std::stringstream json;
    json << input.rdbuf();
    const auto parsed = storage::Json::parse(json.str());
    CHECK(parsed && parsed->as_object().at("results").is_array());
    auto r = sample_result();
    r.stages.front().name = "dns_proxy";
    r.stages.front().duration_ms = 135;
    CHECK(storage::export_csv({r}, dir / "proxy.csv").ok());
    std::ifstream csv(dir / "proxy.csv", std::ios::binary);
    std::stringstream text;
    text << csv.rdbuf();
    CHECK(text.str().find(",12345,135,2,1,") != std::string::npos);
    csv.close();
    input.close();
    std::filesystem::remove_all(dir);
    return 0;
}

NS_TEST(storage, json_export_and_redaction) {
    auto dir = temp_dir("json");
    auto file = dir / "out.json";
    auto res = storage::export_json({sample_result()}, file);
    CHECK(res.ok());
    std::ifstream in(file, std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    std::string text = ss.str();
    CHECK(text.find("topsecret") == std::string::npos);
    CHECK(text.find("bob") == std::string::npos);
    auto parsed = storage::Json::parse(text);
    CHECK(parsed.has_value());
    CHECK_EQ(parsed->as_object().at("count").as_number(), 1.0);
    CHECK(parsed->as_object().at("results").as_array().size() == 1u);
    in.close();
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    return 0;
}

NS_TEST(storage, csv_export_and_redaction) {
    auto dir = temp_dir("csv");
    auto file = dir / "out.csv";
    auto res = storage::export_csv({sample_result()}, file);
    CHECK(res.ok());
    std::ifstream in(file, std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    std::string text = ss.str();
    CHECK(text.find("topsecret") == std::string::npos);
    CHECK(text.find("actual_path") != std::string::npos);
    CHECK(text.find("ProxyFailure") != std::string::npos);
    CHECK(text.find("error_stage,error_message,raw_code") != std::string::npos);
    CHECK(text.find(",\"socks5\",\"http://***:***@127.0.0.1:1080 failed\",12345,") != std::string::npos);
    in.close();
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    return 0;
}

NS_TEST(storage, replacing_a_report_preserves_other_file_links_and_cleans_temporary_output) {
    const auto dir = temp_dir("report_replace");
    const auto original = dir / "original";
    { std::ofstream out(original); out << "original bytes"; }
    for (const bool json : {false, true}) {
        const auto file = dir / (json ? "result.json" : "result.csv");
        std::filesystem::create_hard_link(original, file);
        const auto saved = json ? storage::export_json({sample_result()}, file)
                                : storage::export_csv({sample_result()}, file);
        CHECK(saved.ok());
        CHECK(!std::filesystem::equivalent(original, file));
        CHECK_EQ(std::filesystem::file_size(original), 14u);
        CHECK(std::filesystem::file_size(file) > 14u);
    }
    const auto blocked = dir / "blocked.json";
    std::filesystem::create_directory(blocked);
    CHECK(!storage::export_json({sample_result()}, blocked).ok());
    CHECK(std::filesystem::is_directory(blocked));
    CHECK_EQ(std::distance(std::filesystem::directory_iterator(dir), std::filesystem::directory_iterator{}), 4);
    std::filesystem::remove_all(dir);
    return 0;
}

NS_TEST(storage, history_roundtrip) {
    auto dir = temp_dir("history");
    storage::HistoryStore store(dir);
    CHECK(store.append_batch({sample_result(), sample_result()}).ok());
    auto loaded = store.load();
    CHECK_EQ(loaded.size(), 2u);
    CHECK_EQ(loaded[0].actual_path, sample_result().actual_path);
    CHECK_EQ(loaded[0].error.code, core::ErrorCode::ProxyFailure);
    CHECK_EQ(loaded[0].icmp_rtt_ms.size(), 2u);
    CHECK_EQ(loaded[0].stages.size(), 2u);
    CHECK_EQ(loaded[0].http_status.value_or(0), 502);
    CHECK_EQ(loaded[0].path, core::ProbePathKind::HttpProxy);
    CHECK_EQ(loaded[0].error.code, sample_result().error.code);
    CHECK_EQ(loaded[0].error.stage, sample_result().error.stage);
    CHECK_EQ(loaded[0].error.raw_code, sample_result().error.raw_code);
    // Error message is stored redacted: credentials in the original message must never persist.
    CHECK_EQ(loaded[0].error.message, "http://***:***@127.0.0.1:1080 failed");
    CHECK(loaded[0].error.message.find("topsecret") == std::string::npos);
    // Append a malformed line; loader must skip it safely.
    {
        std::ofstream out(dir / "history.jsonl", std::ios::app);
        out << "{broken json\n";
    }
    CHECK_EQ(store.load().size(), 2u);
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    return 0;
}

NS_TEST(storage, interrupted_tail_does_not_swallow_new_samples) {
    auto dir = temp_dir("tail");
    storage::HistoryStore store(dir);
    auto first = sample_result();
    first.target_id = "first";
    CHECK(store.append(first).ok());
    {
        std::ofstream out(dir / "history.jsonl", std::ios::binary | std::ios::app);
        out << "{\"partially_written\":";
    }
    CHECK(store.append_batch({sample_result(), sample_result()}).ok());
    const auto restored = store.load();
    CHECK_EQ(restored.size(), 3u);
    CHECK_EQ(restored.front().target_id, "first");
    std::filesystem::remove_all(dir);
    return 0;
}

NS_TEST(storage, checked_history_counts_tail_skips_and_read_errors) {
    auto dir = temp_dir("checked");
    storage::HistoryStore store(dir);
    const auto missing = store.load_checked(std::chrono::hours(1));
    CHECK(missing.ok() && missing->total == 0);
    CHECK(!storage::read_history_file(store.file()).ok());
    {
        std::ofstream out(store.file(), std::ios::binary);
        out << "\xEF\xBB\xBF" << storage::result_to_json(sample_result()).dump() << "\r\n";
        out << "{bad\n{}\n";
    }
    auto old = sample_result();
    old.timestamp -= std::chrono::hours(3);
    CHECK(store.append(old).ok());
    for (int i = 0; i < 7; ++i) {
        auto row = sample_result();
        row.target_id = std::to_string(i);
        CHECK(store.append(row).ok());
    }
    const auto recent = store.load_checked(std::chrono::hours(1), 3);
    CHECK(recent.ok());
    CHECK_EQ(recent->total, 8u);
    CHECK_EQ(recent->skipped, 2u);
    CHECK_EQ(recent->results.size(), 3u);
    CHECK_EQ(recent->results.front().target_id, "4");
    CHECK_EQ(recent->results.back().target_id, "6");
    const auto all = storage::read_history_file(store.file());
    CHECK(all.ok() && all->total == 9 && all->results.size() == 9);
    core::CancellationToken token;
    token.cancel();
    const auto cancelled = store.load_checked(std::chrono::hours(1), 3, token);
    CHECK(!cancelled.ok());
    CHECK_EQ(cancelled.error().code, core::ErrorCode::Cancelled);
    const auto link = dir / "alias.csv";
    std::filesystem::create_hard_link(store.file(), link);
    CHECK(!storage::validate_export_path(link, store.file()).ok());
    CHECK(storage::validate_export_path(dir / "report.json", store.file()).ok());
    std::filesystem::remove_all(dir);
    return 0;
}

NS_TEST(storage, large_history_keeps_file_order_across_batches) {
    const auto dir = temp_dir("batches");
    storage::HistoryStore store(dir);
    std::vector<std::string> expected;
    std::size_t invalid = 0;
    {
        std::ofstream out(store.file(), std::ios::binary);
        auto row = sample_result();
        for (int i = 0; i < 2419; ++i) {
            if (i % 71 == 0) {
                out << "{truncated\n";
                ++invalid;
            }
            if (i % 31 == 0) out << "\r\n";
            row.target_id = std::to_string(i);
            const bool old = i % 17 == 0;
            row.timestamp = core::Clock::now() - std::chrono::hours(old ? 3 : 0);
            if (!old) expected.push_back(row.target_id);
            if (i == 820) row.target_label = std::string(80000, 'x');
            else row.target_label = "sample";
            out << storage::result_to_json(row).dump();
            if (i != 2418) out << "\r\n";
        }
    }
    const auto recent = store.load_checked(std::chrono::hours(1), 300);
    CHECK(recent.ok());
    CHECK_EQ(recent->total, expected.size());
    CHECK_EQ(recent->skipped, invalid);
    CHECK_EQ(recent->results.size(), 300u);
    for (std::size_t i = 0; i < recent->results.size(); ++i)
        CHECK_EQ(recent->results[i].target_id, expected[expected.size() - 300 + i]);
    const auto all = storage::read_history_file(store.file());
    CHECK(all.ok() && all->results.size() == 2419u && all->skipped == invalid);
    for (std::size_t i = 0; i < all->results.size(); ++i)
        CHECK_EQ(all->results[i].target_id, std::to_string(i));
    CHECK_EQ(all->results[820].target_label.size(), 80000u);
    std::filesystem::remove_all(dir);
    return 0;
}

NS_TEST(storage, history_append_failure_preserves_exportable_result) {
    auto dir = temp_dir("unwritable_history");
    // Make history.jsonl a directory so create_directories succeeds but opening the file fails.
    std::filesystem::create_directories(dir / "history.jsonl");
    storage::HistoryStore store(dir);
    auto r = sample_result();
    auto rec = store.append(r);
    CHECK(!rec.ok());
    CHECK_EQ(rec.error().code, core::ErrorCode::Internal);
    CHECK_EQ(rec.error().stage, "history");
    // In-memory result stays intact and exportable even when local history is unwritable.
    auto json_file = dir / "fallback.json";
    auto csv_file = dir / "fallback.csv";
    CHECK(storage::export_json({r}, json_file).ok());
    CHECK(storage::export_csv({r}, csv_file).ok());
    const std::string jtext = [&] {
        std::ifstream in(json_file, std::ios::binary);
        std::stringstream ss; ss << in.rdbuf(); return ss.str();
    }();
    const std::string ctext = [&] {
        std::ifstream in(csv_file, std::ios::binary);
        std::stringstream ss; ss << in.rdbuf(); return ss.str();
    }();
    CHECK(jtext.find("12345") != std::string::npos);
    CHECK(ctext.find("12345") != std::string::npos);
    CHECK(jtext.find("topsecret") == std::string::npos);
    CHECK(ctext.find("topsecret") == std::string::npos);
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    return 0;
}
