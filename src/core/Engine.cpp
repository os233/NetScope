#include "Engine.hpp"
#include "TaskScheduler.hpp"
#include <algorithm>
#include <mutex>
#include <utility>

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
    const auto failure = [&](std::size_t index, const ProbeError& error) {
        const auto& job = jobs[index];
        ProbeResult r;
        r.target_id = job.target.id;
        r.target_label = job.target.label;
        r.host = job.target.host;
        r.port = job.target.port;
        r.path = job.proxy ? job.proxy->kind : ProbePathKind::Direct;
        r.actual_path = describe_path(job.proxy);
        r.error = error;
        return r;
    };
    const auto cfg = validate_config(config);
    if (!cfg.ok()) {
        results.push_back(failure(0, cfg.error()));
        results.back().actual_path = "invalid_config";
        if (on_result) on_result(results.back());
        return results;
    }

    // A submission, not a target or path, identifies one result. Jobs can be identical.
    results.reserve(jobs.size());
    std::vector<bool> completed(jobs.size());
    std::mutex mu;
    const auto publish = [&](std::size_t index, ProbeResult result) {
        std::lock_guard lock(mu);
        completed[index] = true;
        results.push_back(std::move(result));
        if (on_result) on_result(results.back());
    };
    if (!token.is_cancelled()) {
        TaskScheduler scheduler(std::min(jobs.size(), static_cast<std::size_t>(cfg->max_concurrency)));
        for (std::size_t i = 0; i < jobs.size() && !token.is_cancelled(); ++i) {
            scheduler.submit([&, i](const CancellationToken& worker_token) {
                if (token.is_cancelled() || worker_token.is_cancelled()) return;
                const auto& job = jobs[i];
                auto outcome = backend_.probe(job.target, cfg.value(), job.proxy, token);
                publish(i, outcome.ok() ? std::move(outcome.value()) : failure(i, outcome.error()));
            });
        }
        scheduler.wait(token);
    } // Join before examining the per-submission flags or publishing cancelled jobs.

    if (token.is_cancelled()) {
        const auto error = make_error(ErrorCode::Cancelled, "run", "cancelled before start");
        for (std::size_t i = 0; i < jobs.size(); ++i) {
            if (!completed[i]) publish(i, failure(i, error));
        }
    }
    return results;
}

} // namespace netscope::core
