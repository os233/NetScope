#pragma once
#include "ProbeBackend.hpp"
#include <memory>

namespace netscope::platform {
std::unique_ptr<core::IProbeBackend> make_probe_backend_win32();
} // namespace netscope::platform
