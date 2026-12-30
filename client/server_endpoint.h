// The game connection's already-resolved UDP destination. Numeric formatting never asks DNS.
#pragma once

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <netdb.h>
#include <sys/socket.h>
#endif

#include <string>

namespace server_endpoint {

inline std::string numeric(const sockaddr_storage& address, int length) {
    const bool v6 = address.ss_family == AF_INET6;
    if (!v6 && address.ss_family != AF_INET) return {};
    const int size = v6 ? static_cast<int>(sizeof(sockaddr_in6)) : static_cast<int>(sizeof(sockaddr_in));
    if (length < size || length > static_cast<int>(sizeof(address))) return {};

    char host[NI_MAXHOST]{}, service[NI_MAXSERV]{};
    if (getnameinfo(reinterpret_cast<const sockaddr*>(&address), length, host, sizeof(host), service, sizeof(service),
                    NI_NUMERICHOST | NI_NUMERICSERV) != 0)
        return {};
    return v6 ? std::string("[") + host + "]:" + service : std::string(host) + ":" + service;
}

// Whether the address is this PC's own (127.0.0.0/8, ::1, or the IPv4 one written as IPv6).
inline bool loopback(const sockaddr_storage& address, int length) {
    if (address.ss_family == AF_INET && length >= static_cast<int>(sizeof(sockaddr_in)))
        return (ntohl(reinterpret_cast<const sockaddr_in&>(address).sin_addr.s_addr) >> 24) == 127;
    if (address.ss_family != AF_INET6 || length < static_cast<int>(sizeof(sockaddr_in6))) return false;
    const unsigned char* b = reinterpret_cast<const sockaddr_in6&>(address).sin6_addr.s6_addr;
    for (int i = 0; i < 10; ++i)
        if (b[i]) return false;
    if (b[10] == 0xFF && b[11] == 0xFF) return b[12] == 127;
    for (int i = 10; i < 15; ++i)
        if (b[i]) return false;
    return b[15] == 1;
}

// Whether this server lets us use the test tools: the native console, the F8 console's test commands, the marks over
// other players, the test bench. `said`: what it told us in vimp_dev_tools (server/src/devtools.rs), empty when it
// said nothing (an older server): shut. "local": it sees us on its own PC, which a tunnel makes of every player, so
// the address we joined has to be this PC too.
inline bool devToolsOpen(const std::string& said, bool joined, bool loopbackServer) {
    return joined && (said == "on" || (said == "local" && loopbackServer));
}

}  // namespace server_endpoint
