#pragma once

#include "socket.h"

#ifndef _WIN32
#include <fcntl.h>
#ifdef __linux__
#include <sys/syscall.h>
#endif
#endif

#include <stdexcept>

// Break the relay's own sockets from outside. The relay exposes no handles, so
// find a socket by its bound port. Never close it: its number could be reused.
namespace udp_relay_tests {
inline void requireFault(bool success, const char *operation) {
    if (!success) {
        throw std::system_error(socketError(), std::system_category(), operation);
    }
}

inline auto findSocket(std::uint16_t port) -> NativeSocket {
#ifdef _WIN32
    // Handles are multiples of four. Other kinds of handle are rejected.
    constexpr NativeSocket first = 4, last = 1 << 20, step = 4;
#else
    constexpr NativeSocket first = 0, last = 4096, step = 1;
#endif
    for (auto candidate = first; candidate < last; candidate += step) {
        // A TCP socket or another address can use the same port number.
        int         type{};
        auto        typeLength = static_cast<SocketLength>(sizeof(type));
        sockaddr_in address{};
        auto        length = static_cast<SocketLength>(sizeof(address));
        if (::getsockopt(candidate, SOL_SOCKET, SO_TYPE, reinterpret_cast<char *>(&type), &typeLength) == 0 && type == SOCK_DGRAM &&
            ::getsockname(candidate, reinterpret_cast<sockaddr *>(&address), &length) == 0 && address.sin_family == AF_INET &&
            address.sin_addr.s_addr == htonl(INADDR_LOOPBACK) && address.sin_port == htons(port)) {
            return candidate;
        }
    }
    throw std::runtime_error("no socket is bound to the relay port");
}

inline void breakReceive(std::uint16_t port) {
    const auto socket = findSocket(port);
#ifdef _WIN32
    requireFault(::shutdown(socket, SD_RECEIVE) == 0, "stop receives");
#else
    // Replace the descriptor with one that isn't a socket.
    const int other = ::open("/dev/null", O_RDWR | O_CLOEXEC);
    requireFault(other >= 0, "open replacement descriptor");
#ifdef __linux__
    // ThreadSanitizer reports dup2() on a descriptor in use, which is the point here.
    const auto replaced = ::syscall(SYS_dup3, other, socket, O_CLOEXEC);
#else
    const auto replaced = ::dup2(other, socket);
#endif
    ::close(other);
    requireFault(replaced == socket, "replace relay descriptor");
#endif
}

// Make sends of more than a few bytes fail while receives keep working.
inline void breakSend(std::uint16_t port) {
    const auto socket = findSocket(port);
#ifdef _WIN32
    requireFault(::shutdown(socket, SD_SEND) == 0, "stop sends");
#elif defined(__linux__)
    // Linux reports ENOTCONN for an unconnected socket but still stops its sends.
    requireFault(::shutdown(socket, SHUT_WR) == 0 || errno == ENOTCONN, "stop sends");
#else
    // macOS ignores the shutdown, but rejects datagrams above the buffer size.
    const int size = 1;
    requireFault(::setsockopt(socket, SOL_SOCKET, SO_SNDBUF, &size, sizeof(size)) == 0, "shrink send buffer");
#endif
}

inline auto inheritedByChildren(std::uint16_t port) -> bool {
    const auto socket = findSocket(port);
#ifdef _WIN32
    DWORD flags = 0;
    if (!::GetHandleInformation(reinterpret_cast<HANDLE>(socket), &flags)) {
        throw std::system_error(static_cast<int>(::GetLastError()), std::system_category(), "read socket handle flags");
    }
    return (flags & HANDLE_FLAG_INHERIT) != 0;
#else
    const int flags = ::fcntl(socket, F_GETFD);
    requireFault(flags >= 0, "read socket descriptor flags");
    return (static_cast<unsigned>(flags) & static_cast<unsigned>(FD_CLOEXEC)) == 0;
#endif
}
} // namespace udp_relay_tests
