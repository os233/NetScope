#pragma once
#include "CancellationToken.hpp"
#include "Error.hpp"
#include "Types.hpp"
#include "WinHandle.hpp"
#include <iphlpapi.h>
#include <netioapi.h>
#include <type_traits>

namespace netscope::platform {

class SnapshotWin32 {
public:
    static core::Result<core::SystemSnapshot> collect(const core::CancellationToken& token);
};

} // namespace netscope::platform
