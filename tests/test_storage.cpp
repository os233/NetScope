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
