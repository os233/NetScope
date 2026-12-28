#include "Engine.hpp"
#include "TaskScheduler.hpp"
#include <algorithm>
#include <mutex>
#include <set>
#include <tuple>

namespace netscope::core {

Result<ProbeConfig> validate_config(const ProbeConfig& config) {
    if (config.timeout_ms < 200 || config.timeout_ms > 60000) {
        return make_error(ErrorCode::InvalidArgument, "config", "timeout_ms must be in [200, 60000]");
    }
    if (config.samples < 1 || config.samples > 20) {
        return make_error(ErrorCode::InvalidArgument, "config", "samples must be in [1, 20]");
    }
    if (config.sample_interval_ms < 0 || config.sample_interval_ms > 5000) {
        return make_error(ErrorCode::InvalidArgument, "config", "sample_interval_ms must be in [0, 5000]");
    }
    if (config.max_concurrency < 1 || config.max_concurrency > 16) {
        return make_error(ErrorCode::InvalidArgument, "config", "max_concurrency must be in [1, 16]");
    }
    if (!config.icmp_enabled && !config.tcp_enabled && !config.http_enabled) {
        return make_error(ErrorCode::InvalidArgument, "config", "at least one probe stage must be enabled");
    }
    return config;
}

Result<SystemSnapshot> Engine::system_snapshot(const CancellationToken& token) {
    return backend_.snapshot(token);
}

std::vector<ProbeResult> Engine::run(const std::vector<ProbeJob>& jobs,
                                     const ProbeConfig& config,
                                     const CancellationToken& token,
                                     const std::function<void(const ProbeResult&)>& on_result) {
    std::vector<ProbeResult> results;
    if (jobs.empty()) return results;
    auto cfg = validate_config(config);
    if (!cfg.ok()) {
        ProbeResult err;
        err.target_id = jobs.front().target.id;
        err.host = jobs.front().target.host;
        err.error = cfg.error();
        err.actual_path = "invalid_config";
        err.timestamp = Clock::now();
        results.push_back(std::move(err));
        return results;
    }

    std::mutex mu;
    {
        TaskScheduler scheduler(static_cast<std::size_t>(cfg.value().max_concurrency));
        for (const auto& job : jobs) {
            scheduler.submit([&, job](const CancellationToken& worker_token) {
                if (token.is_cancelled() || worker_token.is_cancelled()) return;
                auto outcome = backend_.probe(job.target, cfg.value(), job.proxy, token);
                ProbeResult r;
                if (outcome.ok()) {
                    r = outcome.value();
                } else {
                    r.target_id = job.target.id;
                    r.target_label = job.target.label;
                    r.host = job.target.host;
                    r.port = job.target.port;
                    r.path = job.proxy ? job.proxy->kind : ProbePathKind::Direct;
                    r.actual_path = job.proxy ? job.proxy->display() : "direct";
                    r.timestamp = Clock::now();
                    r.error = outcome.error();
                }
                {
                    std::lock_guard<std::mutex> lock(mu);
                    results.push_back(r);
                    if (on_result) on_result(r);
                }
            });
        }
        scheduler.wait(token);
    } // all worker threads joined before reading results

    // Emit explicit Cancelled placeholders for jobs that never ran, so callers get a stable result count.
    std::set<std::tuple<std::string, int>> completed;
    for (const auto& r : results) completed.insert({r.target_id, static_cast<int>(r.path)});
    if (token.is_cancelled()) {
        for (const auto& job : jobs) {
            auto key = std::make_tuple(job.target.id, static_cast<int>(job.proxy ? job.proxy->kind : ProbePathKind::Direct));
            if (completed.count(key)) continue;
            ProbeResult r;
            r.target_id = job.target.id;
            r.target_label = job.target.label;
            r.host = job.target.host;
            r.port = job.target.port;
            r.path = job.proxy ? job.proxy->kind : ProbePathKind::Direct;
            r.actual_path = job.proxy ? job.proxy->display() : "direct";
            r.timestamp = Clock::now();
            r.error = make_error(ErrorCode::Cancelled, "run", "cancelled before start");
            results.push_back(std::move(r));
        }
    }
    return results;
}

} // namespace netscope::core
