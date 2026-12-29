#include "CancellationToken.hpp"
#include "Engine.hpp"
#include "Error.hpp"
#include "Statistics.hpp"
#include "Types.hpp"
#include "Validation.hpp"
#include "Exporter.hpp"
#include "HistoryStore.hpp"
#include "Json.hpp"
#include <charconv>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif
#ifdef NETSCOPE_HAVE_PLATFORM
#include "ProbeBackendWin32.hpp"
#endif

using namespace netscope;

namespace {

// The console handler can run on a system thread until process exit.
core::CancellationToken process_token;

#ifdef _WIN32
BOOL WINAPI console_ctrl_handler(DWORD type) {
    if (type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT || type == CTRL_CLOSE_EVENT) {
        process_token.cancel();
        return TRUE;
    }
    return FALSE;
}
#endif

struct Options {
    std::string command;
    std::vector<std::string> targets;
    std::vector<std::string> urls;
    std::vector<std::string> labels;
    std::vector<std::string> http_proxies;
    std::vector<std::string> socks5_proxies;
    std::string proxy_user;
    std::string proxy_pass;
    std::filesystem::path data_dir;
    std::filesystem::path export_csv;
    std::filesystem::path export_json;
    std::filesystem::path input;
    std::filesystem::path output;
    std::string format;
    std::optional<int> history_window_s;
    int timeout_ms = 3000;
    int samples = 5;
    int interval_ms = 100;
    int concurrency = 4;
    std::optional<int> stats_window_s;
    bool direct = true;
    bool allow_public_net = false;
    bool no_history = false;
    bool json_output = false;
    bool help = false;
};

void print_help() {
    std::cout <<
        "NetScope 0.1 - Windows 只读网络诊断工具（非 VPN/代理客户端）\n\n"
        "用法:\n"
        "  netscope_cli snapshot [--json]\n"
        "  netscope_cli probe [选项]\n"
        "  netscope_cli history [--window SEC] [--stats-window SEC] [--data-dir DIR] [--json] [--export-csv FILE] [--export-json FILE]\n"
        "  netscope_cli export --input FILE --format csv|json --output FILE\n\n"
        "history 默认读取近 365 天，--window 指定读取及导出秒数，--stats-window 只影响统计。\n"
        "export 的输入为本地 NDJSON 历史文件，默认导出全部有效记录。\n\n"
        "probe 选项:\n"
        "  --target HOST[:PORT]        目标主机（可重复；默认仅本机回环需显式指定）\n"
        "  --url URL                   对应目标的 HTTP(S) URL（可重复，与 --target 一一对应）\n"
        "  --label TEXT                目标标签（可重复）\n"
        "  --direct                    包含直连路径（默认启用；强制 NO_PROXY）\n"
        "  --http-proxy URL            显式 HTTP 代理 http://host:port（可重复）\n"
        "  --socks5-proxy URL          显式 SOCKS5 代理 socks5://host:port（可重复）\n"
        "  --proxy-user / --proxy-pass 代理凭据（仅内存，不写历史/导出；不推荐命令行传明文）\n"
        "  --timeout MS                单阶段超时（默认 3000，范围 200-60000）\n"
        "  --samples N                 ICMP 样本数（默认 5，范围 1-20）\n"
        "  --interval MS               ICMP 间隔（默认 100）\n"
        "  --concurrency N             有限并发上限（默认 4，范围 1-16）\n"
        "  --stats-window SEC          统计时间窗（默认 60）\n"
        "  --allow-public-net          明确允许访问非本机/非私网目标与代理端点（低频诊断）\n"
        "  --no-history                不写入本地历史\n"
        "  --export-csv FILE / --export-json FILE   用户主动导出\n"
        "  --data-dir DIR              本地历史目录（默认 %LOCALAPPDATA%\\NetScope）\n"
        "  --json                      stdout 输出 JSON\n\n"
        "隐私与局限: 不上传日志/IP/凭据；不修改系统网络配置；直连不能绕过系统级 TUN。\n";
}

bool parse_int(const std::string& s, int& out) {
    const auto* end = s.data() + s.size();
    const auto result = std::from_chars(s.data(), end, out);
    return result.ec == std::errc{} && result.ptr == end;
}

#ifdef _WIN32
using Argument = wchar_t;
std::string utf8(std::wstring_view value) {
    if (value.empty()) return {};
    const int size = static_cast<int>(value.size());
    const int bytes = WideCharToMultiByte(CP_UTF8, 0, value.data(), size, nullptr, 0, nullptr, nullptr);
    std::string text(static_cast<std::size_t>(bytes), '\0');
    WideCharToMultiByte(CP_UTF8, 0, value.data(), size, text.data(), bytes, nullptr, nullptr);
    return text;
}
#else
using Argument = char;
std::string utf8(std::string_view value) { return std::string(value); }
#endif

bool parse_options(int argc, Argument** argv, Options& o, std::string& error) {
    if (argc < 2) { o.help = true; return true; }
    o.command = utf8(argv[1]);
    if (o.command == "--help" || o.command == "-h") { o.help = true; return true; }
    for (int i = 2; i < argc; ++i) {
        const std::string a = utf8(argv[i]);
        auto take = [&](auto& out) {
            if (i + 1 >= argc) { error = "missing value for " + a; return false; }
            if constexpr (std::is_same_v<std::decay_t<decltype(out)>, std::filesystem::path>) {
                out = argv[++i];
                if (out.empty()) { error = "missing path for " + a; return false; }
            } else {
                out = utf8(argv[++i]);
            }
            return true;
        };
        if (a == "--help" || a == "-h") o.help = true;
        else if (a == "--target") { std::string v; if (!take(v)) return false; o.targets.push_back(v); }
        else if (a == "--url") { std::string v; if (!take(v)) return false; o.urls.push_back(v); }
        else if (a == "--label") { std::string v; if (!take(v)) return false; o.labels.push_back(v); }
        else if (a == "--http-proxy") { std::string v; if (!take(v)) return false; o.http_proxies.push_back(v); }
        else if (a == "--socks5-proxy") { std::string v; if (!take(v)) return false; o.socks5_proxies.push_back(v); }
        else if (a == "--proxy-user") { if (!take(o.proxy_user)) return false; }
        else if (a == "--proxy-pass") { if (!take(o.proxy_pass)) return false; }
        else if (a == "--data-dir") { if (!take(o.data_dir)) return false; }
        else if (a == "--export-csv") { if (!take(o.export_csv)) return false; }
        else if (a == "--export-json") { if (!take(o.export_json)) return false; }
        else if (a == "--input" && o.command == "export") { if (!take(o.input)) return false; }
        else if (a == "--format" && o.command == "export") { if (!take(o.format)) return false; }
        else if (a == "--output" && o.command == "export") { if (!take(o.output)) return false; }
        else if (a == "--timeout") { std::string v; if (!take(v) || !parse_int(v, o.timeout_ms)) { error = "invalid --timeout"; return false; } }
        else if (a == "--samples") { std::string v; if (!take(v) || !parse_int(v, o.samples)) { error = "invalid --samples"; return false; } }
        else if (a == "--interval") { std::string v; if (!take(v) || !parse_int(v, o.interval_ms)) { error = "invalid --interval"; return false; } }
        else if (a == "--concurrency") { std::string v; if (!take(v) || !parse_int(v, o.concurrency)) { error = "invalid --concurrency"; return false; } }
        else if (a == "--stats-window" || (a == "--window" && o.command == "history")) {
            std::string v;
            int seconds = 0;
            if (!take(v) || !parse_int(v, seconds) || seconds <= 0) { error = "invalid " + a; return false; }
            if (a == "--window") o.history_window_s = seconds;
            else o.stats_window_s = seconds;
        }
        else if (a == "--direct") o.direct = true;
        else if (a == "--allow-public-net") o.allow_public_net = true;
        else if (a == "--no-history") o.no_history = true;
        else if (a == "--json") o.json_output = true;
        else { error = "unknown option: " + a; return false; }
    }
    return true;
}

std::vector<core::ProbeTarget> default_targets() {
    return {
        {"www.baidu.com", "www.baidu.com", 443, "https://www.baidu.com/", "国内网页(默认)"},
        {"registry.npmmirror.com", "registry.npmmirror.com", 443, "https://registry.npmmirror.com/", "国内开发源(默认)"},
        {"github.com", "github.com", 443, "https://github.com/", "海外开发服务(默认)"}
    };
}

void print_text_results(const std::vector<core::ProbeResult>& results,
                        const std::vector<core::WindowStats>& stats) {
    std::cout << "\n=== 探测结果 ===\n";
    for (const auto& r : results) {
        std::cout << "[" << core::format_time_iso(r.timestamp) << "] " << r.target_label
                  << " | path=" << r.actual_path
                  << " | " << (r.success ? "OK" : error_code_name(r.error.code))
                  << " | total=" << r.total_duration_ms << "ms";
        if (r.tcp_connect_ms) std::cout << " | tcp=" << *r.tcp_connect_ms << "ms";
        if (r.http_status) std::cout << " | http=" << *r.http_status;
        if (r.http_ttfb_ms) std::cout << " | response_headers=" << *r.http_ttfb_ms << "ms";
        if (!r.icmp_interpretation.empty()) std::cout << " | icmp=" << r.icmp_interpretation;
        if (!r.error.ok()) std::cout << " | err=" << r.error.stage << ":" << r.error.message
                                     << " (raw=" << r.error.raw_code << ")";
        std::cout << "\n";
    }
    std::cout << "\n=== 时间窗统计 (" << (stats.empty() ? 0 : stats.front().window_seconds) << "s) ===\n";
    for (const auto& s : stats) {
        std::cout << s.target_id << " [" << core::path_kind_name(s.path) << " | " << s.actual_path << "] n=" << s.samples
                  << " success=" << (s.success_rate * 100.0) << "%";
        std::cout << " | p50=" << (s.p50_ms ? std::to_string(*s.p50_ms) : "未知")
                  << " | p95=" << (s.p95_ms ? std::to_string(*s.p95_ms) : "未知");
        std::cout << " | loss=" << (s.loss_rate ? std::to_string(*s.loss_rate * 100.0) + "%" : "未知")
                  << " | jitter=" << (s.jitter_ms ? std::to_string(*s.jitter_ms) + "ms" : "未知");
        if (!s.error_counts.empty()) {
            std::cout << " | errors:";
            for (const auto& [k, v] : s.error_counts) std::cout << " " << k << "=" << v;
        }
        std::cout << "\n";
    }
}

bool check_destination(const std::filesystem::path& destination, const std::filesystem::path& source) {
    auto check = storage::validate_export_path(destination, source);
    if (!check.ok()) std::cerr << "导出路径无效，不能覆盖历史、输入或其他输出文件。\n";
    return check.ok();
}

bool export_requested(const Options& o, const std::vector<core::ProbeResult>& results) {
    if (!o.export_csv.empty()) {
        auto res = storage::export_csv(results, o.export_csv);
        if (!res.ok()) { std::cerr << "CSV 导出失败 " << res.error().message << "\n"; return false; }
    }
    if (!o.export_json.empty()) {
        auto res = storage::export_json(results, o.export_json);
        if (!res.ok()) { std::cerr << "JSON 导出失败 " << res.error().message << "\n"; return false; }
    }
    return true;
}

int export_file(const Options& o, const storage::HistoryStore& store, const core::CancellationToken& token) {
    if (o.input.empty() || o.output.empty() || (o.format != "csv" && o.format != "json")) {
        std::cerr << "netscope_cli export --input FILE --format csv|json --output FILE\n";
        return 2;
    }
    if (!check_destination(o.output, o.input) || !check_destination(o.output, store.file())) return 2;
    auto history = storage::read_history_file(o.input, token);
    if (!history.ok()) { std::cerr << "读取输入失败 " << history.error().message << "\n"; return 1; }
    if (history->skipped) {
        std::cerr << "已跳过 " << history->skipped << " 条无效记录。\n";
        if (history->total == 0) return 1;
    }
    auto result = o.format == "csv" ? storage::export_csv(history->results, o.output)
                                   : storage::export_json(history->results, o.output);
    if (!result.ok()) { std::cerr << "导出失败 " << result.error().message << "\n"; return 1; }
    std::cout << "已导出 " << history->total << " 条记录到 " << utf8(o.output.native()) << "\n";
    return 0;
}

int show_history(const Options& o, const storage::HistoryStore& store, const core::CancellationToken& token) {
    using namespace std::chrono;
    const auto age = o.history_window_s ? seconds(*o.history_window_s) : hours(24 * 365);
    auto history = store.load_checked(age, 0, token);
    if (!history.ok()) { std::cerr << "读取历史失败 " << history.error().message << "\n"; return 1; }
    if (o.json_output) {
        std::cout << "{\"count\":" << history->total << ",\"results\":";
        storage::write_results_array(std::cout, history->results);
        if (history->skipped) std::cout << ",\"skipped\":" << history->skipped;
        std::cout << "}\n";
        if (!std::cout) return 1;
    } else {
        std::cout << "本地历史共 " << history->total << " 条 (" << utf8(store.file().native()) << ")\n";
        if (history->skipped) std::cerr << "已跳过 " << history->skipped << " 条无效记录。\n";
        const auto stats_age = seconds(o.stats_window_s.value_or(o.history_window_s.value_or(60)));
        print_text_results({}, core::compute_stats(history->results, stats_age));
    }
    if (history->skipped && !history->total && (!o.export_json.empty() || !o.export_csv.empty())) return 1;
    return export_requested(o, history->results) ? 0 : 1;
}

} // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
#else
int main(int argc, char** argv) {
#endif
    Options o;
    std::string parse_error;
    if (!parse_options(argc, argv, o, parse_error)) {
        std::cerr << "参数错误: " << parse_error << "\n";
        return 2;
    }
    if (o.help || o.command.empty() || (o.command != "snapshot" && o.command != "probe" &&
        o.command != "history" && o.command != "export")) {
        print_help();
        return o.help ? 0 : 2;
    }

#ifdef _WIN32
    SetConsoleCtrlHandler(console_ctrl_handler, TRUE);
#endif
    const auto& token = process_token;
    storage::HistoryStore store(o.data_dir.empty() ? storage::default_data_dir() : o.data_dir);
    if (o.command == "export") return export_file(o, store, token);
    if (o.command == "probe" || o.command == "history") {
        if ((!o.export_csv.empty() && !check_destination(o.export_csv, store.file())) ||
            (!o.export_json.empty() && !check_destination(o.export_json, store.file())) ||
            (!o.export_csv.empty() && !o.export_json.empty() && !check_destination(o.export_csv, o.export_json))) {
            return 2;
        }
    }
    if (o.command == "history") return show_history(o, store, token);

#ifdef NETSCOPE_HAVE_PLATFORM
    auto backend = platform::make_probe_backend_win32();
#else
    std::cerr << "当前构建未包含 Win32 平台后端\n";
    return 2;
#endif
    core::Engine engine(*backend);

    if (o.command == "snapshot") {
        auto snap = engine.system_snapshot(token);
        if (!snap.ok()) {
            std::cerr << "快照失败: " << snap.error().message << "\n";
            return 1;
        }
        if (o.json_output) std::cout << storage::snapshot_to_json(snap.value()).dump() << "\n";
        else {
            std::cout << "=== 只读系统快照 (" << core::format_time_iso(snap.value().timestamp) << ") ===\n";
            for (const auto& a : snap.value().adapters) {
                std::cout << "网卡: " << a.name << " (" << (a.up ? "UP" : "DOWN") << ") mac=" << a.mac_masked << "\n";
                for (const auto& ip : a.ipv4) std::cout << "  IPv4: " << ip << "\n";
                for (const auto& ip : a.ipv6) std::cout << "  IPv6: " << ip << "\n";
            }
            for (const auto& r : snap.value().routes) {
                std::cout << "默认路由: " << r.destination << " via " << r.gateway
                          << " dev " << r.interface_name << " metric=" << r.metric << "\n";
            }
            for (const auto& d : snap.value().dns) {
                if (!d.servers.empty()) {
                    std::cout << "DNS(" << d.suffix << "): ";
                    for (const auto& s : d.servers) std::cout << s << " ";
                    std::cout << "\n";
                }
            }
            std::cout << "系统代理: " << (snap.value().proxy.enabled ? "启用" : "未启用")
                      << " server=" << snap.value().proxy.server_redacted
                      << " bypass=" << snap.value().proxy.bypass << "\n";
            std::cout << "提示: 直连探测无法绕过系统级 TUN/路由。\n";
        }
        return 0;
    }

    // command == "probe"
    std::vector<core::ProbeTarget> targets;
    if (o.targets.empty()) {
        if (!o.allow_public_net) {
            std::cerr << "未提供 --target；默认公网目标需显式加 --allow-public-net（低频诊断）。\n";
            return 2;
        }
        targets = default_targets();
    } else {
        if (o.urls.size() > o.targets.size()) {
            std::cerr << "--url 数量不能超过 --target 数量。\n";
            return 2;
        }
        for (std::size_t i = 0; i < o.targets.size(); ++i) {
            std::optional<std::string> url = (i < o.urls.size()) ? std::optional<std::string>(o.urls[i]) : std::nullopt;
            std::optional<std::string> label = (i < o.labels.size()) ? std::optional<std::string>(o.labels[i]) : std::nullopt;
            auto t = core::parse_target_spec(o.targets[i], url.value_or(""), label.value_or(""));
            if (!t.ok()) { std::cerr << t.error().message << "\n"; return 2; }
            targets.push_back(t.value());
        }
    }
    for (const auto& t : targets) {
        auto scope = core::validate_network_scope(t.host, t.port, o.allow_public_net, "目标");
        if (!scope.ok()) { std::cerr << scope.error().message << "\n"; return 2; }
    }

    std::vector<core::ProxySpec> http_specs, socks_specs;
    for (const auto& p : o.http_proxies) {
        auto parsed = core::parse_proxy_spec(p, core::ProbePathKind::HttpProxy, false);
        if (!parsed.ok()) { std::cerr << "HTTP 代理无效: " << parsed.error().message << "\n"; return 2; }
        auto scope = core::validate_network_scope(parsed.value().host, parsed.value().port,
                                                  o.allow_public_net, "HTTP 代理");
        if (!scope.ok()) { std::cerr << scope.error().message << "\n"; return 2; }
        parsed.value().username = o.proxy_user;
        parsed.value().password = o.proxy_pass;
        http_specs.push_back(std::move(parsed.value()));
    }
    for (const auto& p : o.socks5_proxies) {
        auto parsed = core::parse_proxy_spec(p, core::ProbePathKind::Socks5Proxy, false);
        if (!parsed.ok()) { std::cerr << "SOCKS5 代理无效: " << parsed.error().message << "\n"; return 2; }
        auto scope = core::validate_network_scope(parsed.value().host, parsed.value().port,
                                                  o.allow_public_net, "SOCKS5 代理");
        if (!scope.ok()) { std::cerr << scope.error().message << "\n"; return 2; }
        parsed.value().username = o.proxy_user;
        parsed.value().password = o.proxy_pass;
        socks_specs.push_back(std::move(parsed.value()));
    }

    std::vector<core::ProbeJob> jobs;
    for (const auto& t : targets) {
        if (o.direct) jobs.push_back({t, std::nullopt});
        for (const auto& p : http_specs) jobs.push_back({t, p});
        for (const auto& p : socks_specs) jobs.push_back({t, p});
        if (!o.direct && o.http_proxies.empty() && o.socks5_proxies.empty()) {
            std::cerr << "至少需要一条探测路径（--direct / --http-proxy / --socks5-proxy）。\n";
            return 2;
        }
    }

    core::ProbeConfig cfg;
    cfg.timeout_ms = o.timeout_ms;
    cfg.samples = o.samples;
    cfg.sample_interval_ms = o.interval_ms;
    cfg.max_concurrency = o.concurrency;
    cfg.allow_public_net = o.allow_public_net;
    auto validated = core::validate_config(cfg);
    if (!validated.ok()) { std::cerr << validated.error().message << "\n"; return 2; }

    if (!o.proxy_user.empty() || !o.proxy_pass.empty()) {
        std::cerr << "提示: 代理凭据仅用于当前进程内存，不会写入历史或导出文件。\n";
    }
    if (!o.allow_public_net && !o.json_output) {
        std::cout << "离线/本机模式：仅探测本机或私网目标，未授权公网访问。\n";
    }

    auto results = engine.run(jobs, cfg, token);
    if (!o.no_history) {
        auto rec = store.append_batch(results);
        if (!rec.ok()) std::cerr << "警告: 本地历史写入失败: " << rec.error().message << "\n";
    }
    auto stats = core::compute_stats(results, std::chrono::seconds(o.stats_window_s.value_or(60)));

    if (o.json_output) {
        storage::Json root;
        root["generated_at"] = core::format_time_iso(core::Clock::now());
        root["allow_public_net"] = o.allow_public_net;
        root["note"] = "Read-only diagnostics. Direct path cannot bypass OS-level TUN.";
        storage::Json arr(storage::Json::Array{});
        for (const auto& r : results) arr.push_back(storage::result_to_json(r));
        root["results"] = std::move(arr);
        storage::Json sarr(storage::Json::Array{});
        for (const auto& s : stats) {
            storage::Json sj;
            sj["target_id"] = s.target_id;
            sj["path"] = core::path_kind_name(s.path);
            sj["actual_path"] = s.actual_path;
            sj["window_seconds"] = s.window_seconds;
            sj["samples"] = static_cast<int>(s.samples);
            sj["success_rate"] = s.success_rate;
            sj["p50_ms"] = s.p50_ms ? storage::Json(*s.p50_ms) : storage::Json(nullptr);
            sj["p95_ms"] = s.p95_ms ? storage::Json(*s.p95_ms) : storage::Json(nullptr);
            sj["loss_rate"] = s.loss_rate ? storage::Json(*s.loss_rate) : storage::Json(nullptr);
            sj["jitter_ms"] = s.jitter_ms ? storage::Json(*s.jitter_ms) : storage::Json(nullptr);
            storage::Json errs(storage::Json::Object{});
            for (const auto& [k, v] : s.error_counts) errs[k] = v;
            sj["error_counts"] = std::move(errs);
            sarr.push_back(std::move(sj));
        }
        root["stats"] = std::move(sarr);
        std::cout << root.dump() << "\n";
    } else {
        print_text_results(results, stats);
    }

    return export_requested(o, results) ? 0 : 1;
}
