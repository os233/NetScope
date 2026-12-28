#include "CancellationToken.hpp"
#include "Engine.hpp"
#include "Error.hpp"
#include "Statistics.hpp"
#include "Types.hpp"
#include "Validation.hpp"
#include "Exporter.hpp"
#include "HistoryStore.hpp"
#include "Json.hpp"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <optional>
#include <string>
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

std::atomic<core::CancellationToken*> g_cancel_token{nullptr};

#ifdef _WIN32
BOOL WINAPI console_ctrl_handler(DWORD type) {
    if (type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT || type == CTRL_CLOSE_EVENT) {
        if (auto* t = g_cancel_token.load()) t->cancel();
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
    std::string data_dir;
    std::string export_csv;
    std::string export_json;
    int timeout_ms = 3000;
    int samples = 5;
    int interval_ms = 100;
    int concurrency = 4;
    int stats_window_s = 60;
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
        "  netscope_cli history [--window SEC] [--export-csv FILE] [--export-json FILE]\n"
        "  netscope_cli export --input FILE --format csv|json --output FILE\n\n"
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
    try {
        std::size_t idx = 0;
        int v = std::stoi(s, &idx);
        if (idx != s.size()) return false;
        out = v;
        return true;
    } catch (...) {
        return false;
    }
}

bool next_arg(int argc, char** argv, int& i, std::string& value) {
    if (i + 1 >= argc) return false;
    value = argv[++i];
    return true;
}

bool parse_options(int argc, char** argv, Options& o, std::string& error) {
    if (argc < 2) { o.help = true; return true; }
    o.command = argv[1];
    for (int i = 2; i < argc; ++i) {
        std::string a = argv[i];
        auto take = [&](std::string& out) {
            if (!next_arg(argc, argv, i, out)) { error = "missing value for " + a; return false; }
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
        else if (a == "--input") { if (!take(o.data_dir)) return false; o.export_csv = "INPUT:" + o.data_dir; }
        else if (a == "--format") { if (!take(o.export_json)) return false; }
        else if (a == "--output") { if (!take(o.export_csv)) return false; }
        else if (a == "--timeout") { std::string v; if (!take(v) || !parse_int(v, o.timeout_ms)) { error = "invalid --timeout"; return false; } }
        else if (a == "--samples") { std::string v; if (!take(v) || !parse_int(v, o.samples)) { error = "invalid --samples"; return false; } }
        else if (a == "--interval") { std::string v; if (!take(v) || !parse_int(v, o.interval_ms)) { error = "invalid --interval"; return false; } }
        else if (a == "--concurrency") { std::string v; if (!take(v) || !parse_int(v, o.concurrency)) { error = "invalid --concurrency"; return false; } }
        else if (a == "--stats-window") { std::string v; if (!take(v) || !parse_int(v, o.stats_window_s)) { error = "invalid --stats-window"; return false; } }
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

} // namespace

int main(int argc, char** argv) {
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
    core::CancellationToken token;
    g_cancel_token.store(&token);

#ifdef NETSCOPE_HAVE_PLATFORM
    auto backend = platform::make_probe_backend_win32();
#else
    std::cerr << "当前构建未包含 Win32 平台后端\n";
    return 2;
#endif
    core::Engine engine(*backend);
    const std::filesystem::path data_dir = o.data_dir.empty()
        ? storage::default_data_dir() : std::filesystem::path(o.data_dir);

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

    if (o.command == "export") {
        std::string input = o.export_csv.rfind("INPUT:", 0) == 0 ? o.export_csv.substr(6) : "";
        std::string fmt = o.export_json;
        std::string output = o.export_csv.rfind("INPUT:", 0) == 0 ? "" : o.export_csv;
        if (input.empty() || output.empty() || (fmt != "csv" && fmt != "json")) {
            std::cerr << "用法: netscope_cli export --input FILE --format csv|json --output FILE\n";
            return 2;
        }
        storage::HistoryStore store(input);
        auto results = store.load(std::chrono::hours(24 * 365));
        auto res = (fmt == "csv") ? storage::export_csv(results, output)
                                  : storage::export_json(results, output);
        if (!res.ok()) { std::cerr << "导出失败: " << res.error().message << "\n"; return 1; }
        std::cout << "已导出 " << results.size() << " 条记录到 " << output << "\n";
        return 0;
    }

    if (o.command == "history") {
        storage::HistoryStore store(data_dir);
        auto results = store.load(std::chrono::hours(24 * 365));
        auto stats = core::compute_stats(results, std::chrono::seconds(o.stats_window_s));
        if (o.json_output) {
            storage::Json root;
            root["count"] = static_cast<int>(results.size());
            storage::Json arr;
            for (const auto& r : results) arr.push_back(storage::result_to_json(r));
            root["results"] = std::move(arr);
            std::cout << root.dump() << "\n";
        } else {
            std::cout << "本地历史记录: " << results.size() << " 条 (" << store.data_dir() / "history.jsonl" << ")\n";
            print_text_results({}, stats);
        }
        if (!o.export_csv.empty()) {
            auto res = storage::export_csv(results, o.export_csv);
            if (!res.ok()) { std::cerr << "CSV 导出失败: " << res.error().message << "\n"; return 1; }
        }
        if (!o.export_json.empty()) {
            auto res = storage::export_json(results, o.export_json);
            if (!res.ok()) { std::cerr << "JSON 导出失败: " << res.error().message << "\n"; return 1; }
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
    if (!o.allow_public_net) {
        std::cout << "离线/本机模式：仅探测本机或私网目标，未授权公网访问。\n";
    }

    auto results = engine.run(jobs, cfg, token);
    if (!o.no_history) {
        auto rec = storage::HistoryStore(data_dir).append_batch(results);
        if (!rec.ok()) std::cerr << "警告: 本地历史写入失败: " << rec.error().message << "\n";
    }
    auto stats = core::compute_stats(results, std::chrono::seconds(o.stats_window_s));

    if (o.json_output) {
        storage::Json root;
        root["generated_at"] = core::format_time_iso(core::Clock::now());
        root["allow_public_net"] = o.allow_public_net;
        root["note"] = "Read-only diagnostics. Direct path cannot bypass OS-level TUN.";
        storage::Json arr;
        for (const auto& r : results) arr.push_back(storage::result_to_json(r));
        root["results"] = std::move(arr);
        storage::Json sarr;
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
            storage::Json errs;
            for (const auto& [k, v] : s.error_counts) errs[k] = v;
            sj["error_counts"] = std::move(errs);
            sarr.push_back(std::move(sj));
        }
        root["stats"] = std::move(sarr);
        std::cout << root.dump() << "\n";
    } else {
        print_text_results(results, stats);
    }

    if (!o.export_csv.empty()) {
        auto res = storage::export_csv(results, o.export_csv);
        if (!res.ok()) { std::cerr << "CSV 导出失败: " << res.error().message << "\n"; return 1; }
    }
    if (!o.export_json.empty()) {
        auto res = storage::export_json(results, o.export_json);
        if (!res.ok()) { std::cerr << "JSON 导出失败: " << res.error().message << "\n"; return 1; }
    }
    g_cancel_token.store(nullptr);
    return 0;
}
