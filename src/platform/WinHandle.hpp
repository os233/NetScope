#pragma once
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#ifndef WINVER
#define WINVER 0x0A00
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <winhttp.h>
#include <iphlpapi.h>
#include <netioapi.h>
#include <icmpapi.h>

namespace netscope::platform {

class WinsockInit {
public:
    WinsockInit();
    ~WinsockInit();
    WinsockInit(const WinsockInit&) = delete;
    WinsockInit& operator=(const WinsockInit&) = delete;
};

class ScopedSocket {
public:
    explicit ScopedSocket(SOCKET s = INVALID_SOCKET) noexcept : s_(s) {}
    ~ScopedSocket();
    ScopedSocket(const ScopedSocket&) = delete;
    ScopedSocket& operator=(const ScopedSocket&) = delete;
    ScopedSocket(ScopedSocket&& other) noexcept : s_(other.release()) {}
    ScopedSocket& operator=(ScopedSocket&& other) noexcept;
    SOCKET get() const noexcept { return s_; }
    SOCKET release() noexcept;
    void reset(SOCKET s = INVALID_SOCKET) noexcept;

private:
    SOCKET s_;
};

class ScopedHandle {
public:
    explicit ScopedHandle(HANDLE h = nullptr) noexcept : h_(h) {}
    ~ScopedHandle();
    ScopedHandle(const ScopedHandle&) = delete;
    ScopedHandle& operator=(const ScopedHandle&) = delete;
    HANDLE get() const noexcept { return h_; }
    HANDLE release() noexcept;

private:
    HANDLE h_;
};

class ScopedInternet {
public:
    explicit ScopedInternet(HINTERNET h = nullptr) noexcept : h_(h) {}
    ~ScopedInternet();
    ScopedInternet(const ScopedInternet&) = delete;
    ScopedInternet& operator=(const ScopedInternet&) = delete;
    HINTERNET get() const noexcept { return h_; }
    HINTERNET release() noexcept;

private:
    HINTERNET h_;
};

} // namespace netscope::platform
