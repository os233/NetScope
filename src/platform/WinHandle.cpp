#include "WinHandle.hpp"

namespace netscope::platform {

WinsockInit::WinsockInit() {
    WSADATA data{};
    (void)WSAStartup(MAKEWORD(2, 2), &data);
}

WinsockInit::~WinsockInit() {
    WSACleanup();
}

ScopedSocket::~ScopedSocket() { reset(); }

ScopedSocket& ScopedSocket::operator=(ScopedSocket&& other) noexcept {
    if (this != &other) reset(other.release());
    return *this;
}

SOCKET ScopedSocket::release() noexcept {
    SOCKET s = s_;
    s_ = INVALID_SOCKET;
    return s;
}

void ScopedSocket::reset(SOCKET s) noexcept {
    if (s_ != INVALID_SOCKET) closesocket(s_);
    s_ = s;
}

ScopedHandle::~ScopedHandle() {
    if (h_ != nullptr && h_ != INVALID_HANDLE_VALUE) CloseHandle(h_);
}

HANDLE ScopedHandle::release() noexcept {
    HANDLE h = h_;
    h_ = nullptr;
    return h;
}

ScopedInternet::~ScopedInternet() {
    if (h_ != nullptr) WinHttpCloseHandle(h_);
}

HINTERNET ScopedInternet::release() noexcept {
    HINTERNET h = h_;
    h_ = nullptr;
    return h;
}

} // namespace netscope::platform
