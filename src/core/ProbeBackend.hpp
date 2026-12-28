#pragma once
#include "CancellationToken.hpp"
#include "Error.hpp"
#include "Types.hpp"
#include <functional>
#include <optional>
#include <vector>

namespace netscope::core {

// Platform boundary: core never includes Win32 or Qt headers.
class IProbeBackend {
public:
    virtual ~IProbeBackend() = default;
    virtual Result<SystemSnapshot> snapshot(const CancellationToken& token) = 0;
    virtual Result<ProbeResult> probe(const ProbeTarget& target,
                                      const ProbeConfig& config,
                                      const std::optional<ProxySpec>& proxy,
                                      const CancellationToken& token) = 0;
};

} // namespace netscope::core
