#include "server_endpoint.h"

#include <cstdio>
#include <cstring>

#ifndef _WIN32
#include <arpa/inet.h>
#endif

int main() {
#ifdef _WIN32
    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return 1;
#endif
    int failures = 0;
    const auto check = [&](bool ok, const char* what) {
        if (!ok) { std::fprintf(stderr, "FAILED: %s\n", what); ++failures; }
    };
    sockaddr_storage address{};
    check(server_endpoint::numeric(address, sizeof(address)).empty(), "unset family");

    sockaddr_in v4{};
    v4.sin_family = AF_INET;
    v4.sin_port = htons(7788);
    v4.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    std::memcpy(&address, &v4, sizeof(v4));
    check(server_endpoint::numeric(address, sizeof(v4)) == "127.0.0.1:7788", "numeric IPv4");
    check(server_endpoint::numeric(address, sizeof(v4) - 1).empty(), "short IPv4");
    check(server_endpoint::loopback(address, sizeof(v4)), "127.0.0.1 is this PC");
    check(!server_endpoint::loopback(address, sizeof(v4) - 1), "a short address is not");
    check(server_endpoint::numeric(address, -1).empty(), "negative address length");
    check(server_endpoint::numeric(address, sizeof(address) + 1).empty(), "oversized address length");

    sockaddr_in6 v6{};
    v6.sin6_family = AF_INET6;
    v6.sin6_port = htons(7790);
    v6.sin6_addr.s6_addr[15] = 1;
    std::memcpy(&address, &v6, sizeof(v6));
    check(server_endpoint::numeric(address, sizeof(v6)) == "[::1]:7790", "bracketed numeric IPv6");
    check(server_endpoint::numeric(address, sizeof(v6) - 1).empty(), "short IPv6");
    check(server_endpoint::loopback(address, sizeof(v6)), "::1 is this PC");
    const auto v6Is = [&](const char* text) {
        inet_pton(AF_INET6, text, &v6.sin6_addr);
        std::memcpy(&address, &v6, sizeof(v6));
        return server_endpoint::loopback(address, sizeof(v6));
    };
    check(v6Is("::ffff:127.0.0.1"), "127.0.0.1 written as IPv6");
    check(!v6Is("::ffff:192.168.1.5"), "a LAN address written as IPv6");
    check(!v6Is("2001:db8::1"), "a public IPv6");
    v4.sin_addr.s_addr = htonl(0xC0A80105);  // 192.168.1.5
    std::memcpy(&address, &v4, sizeof(v4));
    check(!server_endpoint::loopback(address, sizeof(v4)), "a LAN address");

    using server_endpoint::devToolsOpen;
    check(devToolsOpen("on", true, false), "the server allows them");
    check(devToolsOpen("local", true, true), "our own server");
    check(!devToolsOpen("local", true, false), "a server behind a tunnel");
    check(!devToolsOpen("off", true, true), "the server says no");
    check(!devToolsOpen("", true, true), "a server that says nothing");
    check(!devToolsOpen("on", false, true), "not in a server");
#ifdef _WIN32
    WSACleanup();
#endif
    return failures ? 1 : 0;
}
