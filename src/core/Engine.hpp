#pragma once
#include "ProbeBackend.hpp"
#include "Types.hpp"
#include <functional>
#include <optional>
#include <vector>

namespace netscope::core {

struct ProbeJob {
    ProbeTarget target;
    std::optional<ProxySpec> proxy; // nullopt => direct
};

class Engine {
public:
    explicit Engine(IProbeBackend& backend) : backend_(backend) {}

    Result<SystemSnapshot> system_snapshot(const CancellationToken& token);
    // Runs target x path jobs with bounded concurrency; delivers each result via on_result (may be empty).
    std::vector<ProbeResult> run(const std::vector<ProbeJob>& jobs,
                                 const ProbeConfig& config,
                                 const CancellationToken& token,
                                 const std::function<void(const ProbeResult&)>& on_result = {});

private:
    IProbeBackend& backend_;
};

Result<ProbeConfig> validate_config(const ProbeConfig& config);

} // namespace netscope::core
