#include "Exporter.hpp"
#include "Redaction.hpp"
#include <cmath>
#include <fstream>
#include <sstream>

namespace netscope::storage {
namespace {

std::string safe(std::string s) { return core::redact_credentials(std::move(s)); }

std::string csv_cell(std::string s) {
    s = safe(std::move(s));
    std::string out = "\"";
    for (char c : s) {
        if (c == '"') out += "\"\"";
        else out.push_back(c);
    }
    out.push_back('"');
    return out;
}

std::string opt_num(const std::optional<double>& v) {
    return v ? std::to_string(*v) : std::string();
}

} // namespace

Json result_to_json(const core::ProbeResult& r) {
    Json j;
    j["timestamp"] = core::format_time_iso(r.timestamp);
    j["target_id"] = safe(r.target_id);
    j["target_label"] = safe(r.target_label);
    j["host"] = safe(r.host);
    j["port"] = static_cast<int>(r.port);
    j["path"] = core::path_kind_name(r.path);
    j["actual_path"] = safe(r.actual_path);
    j["success"] = r.success;
    j["error_code"] = error_code_name(r.error.code);
    j["error_stage"] = safe(r.error.stage);
    j["error_message"] = safe(r.error.message);
    j["raw_code"] = r.error.raw_code;
    j["icmp_sent"] = r.icmp_sent;
    j["icmp_received"] = r.icmp_received;
    j["icmp_interpretation"] = safe(r.icmp_interpretation);
    Json rtts;
    for (double v : r.icmp_rtt_ms) rtts.push_back(v);
    j["icmp_rtt_ms"] = std::move(rtts);
    j["tcp_connect_ms"] = r.tcp_connect_ms ? Json(*r.tcp_connect_ms) : Json(nullptr);
    j["http_status"] = r.http_status ? Json(*r.http_status) : Json(nullptr);
    j["http_ttfb_ms"] = r.http_ttfb_ms ? Json(*r.http_ttfb_ms) : Json(nullptr);
    j["total_duration_ms"] = static_cast<double>(r.total_duration_ms);
    Json stages;
    for (const auto& st : r.stages) {
        Json sj;
        sj["name"] = safe(st.name);
        sj["ok"] = st.ok;
        sj["duration_ms"] = static_cast<double>(st.duration_ms);
        sj["http_status"] = st.http_status;
        sj["error_code"] = error_code_name(st.error.code);
        sj["error_message"] = safe(st.error.message);
        sj["raw_code"] = st.error.raw_code;
        stages.push_back(std::move(sj));
    }
    j["stages"] = std::move(stages);
    return j;
}

core::Result<core::ProbeResult> result_from_json(const Json& j) {
    if (!j.is_object()) return core::make_error(core::ErrorCode::Internal, "json", "expected object");
    try {
        const auto& o = j.as_object();
        core::ProbeResult r;
        r.timestamp = core::parse_time_iso(o.at("timestamp").as_string());
        r.target_id = o.at("target_id").as_string();
        r.target_label = o.at("target_label").as_string();
        r.host = o.at("host").as_string();
        r.port = static_cast<uint16_t>(o.at("port").as_number());
        const std::string path_s = o.at("path").as_string();
        r.path = (path_s == "socks5_proxy") ? core::ProbePathKind::Socks5Proxy
               : (path_s == "http_proxy") ? core::ProbePathKind::HttpProxy
               : core::ProbePathKind::Direct;
        r.actual_path = o.at("actual_path").as_string();
        r.success = o.at("success").as_bool();
        const std::string err = o.at("error_code").as_string();
        r.error.code = core::ErrorCode::Internal;
        for (int i = 0; i <= static_cast<int>(core::ErrorCode::Internal); ++i) {
            auto code = static_cast<core::ErrorCode>(i);
            if (error_code_name(code) == err) { r.error.code = code; break; }
        }
        r.error.stage = o.at("error_stage").as_string();
        r.error.message = o.at("error_message").as_string();
        r.error.raw_code = static_cast<int>(o.at("raw_code").as_number());
        r.icmp_sent = static_cast<int>(o.at("icmp_sent").as_number());
        r.icmp_received = static_cast<int>(o.at("icmp_received").as_number());
        r.icmp_interpretation = o.at("icmp_interpretation").as_string();
        for (const auto& v : o.at("icmp_rtt_ms").as_array()) r.icmp_rtt_ms.push_back(v.as_number());
        if (const auto* v = j.find("tcp_connect_ms")) if (v->is_number()) r.tcp_connect_ms = v->as_number();
        if (const auto* v = j.find("http_status")) if (v->is_number()) r.http_status = static_cast<int>(v->as_number());
        if (const auto* v = j.find("http_ttfb_ms")) if (v->is_number()) r.http_ttfb_ms = v->as_number();
        r.total_duration_ms = static_cast<int64_t>(o.at("total_duration_ms").as_number());
        for (const auto& sj : o.at("stages").as_array()) {
            const auto& so = sj.as_object();
            core::ProbeStage st;
            st.name = so.at("name").as_string();
            st.ok = so.at("ok").as_bool();
            st.duration_ms = static_cast<int64_t>(so.at("duration_ms").as_number());
            st.http_status = static_cast<int>(so.at("http_status").as_number());
            const std::string sc = so.at("error_code").as_string();
            st.error.code = core::ErrorCode::Internal;
            for (int i = 0; i <= static_cast<int>(core::ErrorCode::Internal); ++i) {
                auto code = static_cast<core::ErrorCode>(i);
                if (error_code_name(code) == sc) { st.error.code = code; break; }
            }
            st.error.message = so.at("error_message").as_string();
            st.error.raw_code = static_cast<int>(so.at("raw_code").as_number());
            r.stages.push_back(std::move(st));
        }
        return r;
    } catch (...) {
        return core::make_error(core::ErrorCode::Internal, "json", "malformed result object");
    }
}

Json snapshot_to_json(const core::SystemSnapshot& s) {
    Json j;
    j["timestamp"] = core::format_time_iso(s.timestamp);
    Json adapters;
    for (const auto& a : s.adapters) {
        Json aj;
        aj["name"] = safe(a.name);
        aj["description"] = safe(a.description);
        aj["mac_masked"] = a.mac_masked;
        aj["up"] = a.up;
        Json v4, v6;
        for (const auto& ip : a.ipv4) v4.push_back(safe(ip));
        for (const auto& ip : a.ipv6) v6.push_back(safe(ip));
        aj["ipv4"] = std::move(v4);
        aj["ipv6"] = std::move(v6);
        adapters.push_back(std::move(aj));
    }
    j["adapters"] = std::move(adapters);
    Json routes;
    for (const auto& rt : s.routes) {
        Json rj;
        rj["destination"] = safe(rt.destination);
        rj["gateway"] = safe(rt.gateway);
        rj["interface"] = safe(rt.interface_name);
        rj["metric"] = rt.metric;
        routes.push_back(std::move(rj));
    }
    j["default_routes"] = std::move(routes);
    Json dns;
    for (const auto& d : s.dns) {
        Json dj;
        dj["suffix"] = safe(d.suffix);
        Json arr;
        for (const auto& ip : d.servers) arr.push_back(safe(ip));
        dj["servers"] = std::move(arr);
        dns.push_back(std::move(dj));
    }
    j["dns"] = std::move(dns);
    Json pj;
    pj["enabled"] = s.proxy.enabled;
    pj["server_redacted"] = safe(s.proxy.server_redacted);
    pj["bypass"] = safe(s.proxy.bypass);
    pj["source"] = safe(s.proxy.source);
    j["system_proxy"] = std::move(pj);
    j["note"] = "Read-only snapshot. Direct probes cannot bypass OS-level TUN/routing.";
    return j;
}

core::Result<void> export_json(const std::vector<core::ProbeResult>& results,
                               const std::filesystem::path& file) {
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    if (!out) return core::make_error(core::ErrorCode::Internal, "export", "cannot open JSON output file");
    Json root;
    root["generated_at"] = core::format_time_iso(core::Clock::now());
    root["count"] = static_cast<int>(results.size());
    Json arr;
    for (const auto& r : results) arr.push_back(result_to_json(r));
    root["results"] = std::move(arr);
    out << root.dump() << "\n";
    if (!out) return core::make_error(core::ErrorCode::Internal, "export", "failed writing JSON output");
    return {};
}

core::Result<void> export_csv(const std::vector<core::ProbeResult>& results,
                              const std::filesystem::path& file) {
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    if (!out) return core::make_error(core::ErrorCode::Internal, "export", "cannot open CSV output file");
    out << "\xEF\xBB\xBF"; // UTF-8 BOM for Excel Chinese compatibility
    out << "timestamp,target_id,target_label,host,port,actual_path,success,error_code,error_stage,"
           "error_message,raw_code,dns_ms,icmp_sent,icmp_received,loss_pct,jitter_ms,tcp_connect_ms,"
           "http_status,http_ttfb_ms,total_duration_ms,icmp_interpretation\n";
    for (const auto& r : results) {
        int dns_ms = -1;
        for (const auto& st : r.stages) {
            if (st.name == "dns") { dns_ms = static_cast<int>(st.duration_ms); break; }
        }
        double loss = r.icmp_sent > 0
            ? 100.0 * static_cast<double>(r.icmp_sent - r.icmp_received) / static_cast<double>(r.icmp_sent)
            : -1.0;
        std::string jitter;
        if (r.icmp_rtt_ms.size() >= 2) {
            double total = 0.0;
            for (std::size_t i = 1; i < r.icmp_rtt_ms.size(); ++i) {
                total += std::abs(r.icmp_rtt_ms[i] - r.icmp_rtt_ms[i - 1]);
            }
            jitter = std::to_string(total / static_cast<double>(r.icmp_rtt_ms.size() - 1));
        }
        out << csv_cell(core::format_time_iso(r.timestamp)) << ','
            << csv_cell(r.target_id) << ',' << csv_cell(r.target_label) << ','
            << csv_cell(r.host) << ',' << r.port << ','
            << csv_cell(r.actual_path) << ',' << (r.success ? "true" : "false") << ','
            << csv_cell(error_code_name(r.error.code)) << ',' << csv_cell(r.error.stage) << ','
            << csv_cell(r.error.message) << ',' << r.error.raw_code << ',' << dns_ms << ','
            << r.icmp_sent << ',' << r.icmp_received << ','
            << (loss < 0 ? std::string() : std::to_string(loss)) << ','
            << jitter << ',' << opt_num(r.tcp_connect_ms) << ','
            << (r.http_status ? std::to_string(*r.http_status) : std::string()) << ','
            << opt_num(r.http_ttfb_ms) << ',' << r.total_duration_ms << ','
            << csv_cell(r.icmp_interpretation) << '\n';
    }
    if (!out) return core::make_error(core::ErrorCode::Internal, "export", "failed writing CSV output");
    return {};
}

} // namespace netscope::storage
