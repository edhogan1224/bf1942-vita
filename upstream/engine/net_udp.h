// A UDP socket for net.h's protocol. It never waits: recv() gives what has come or nothing.
// On the PC it is the POSIX one; on the Vita sceNet's, with the same class, so the session code is one.
#pragma once
#ifdef __vita__
#include <psp2/kernel/processmgr.h>
#include <psp2/net/net.h>
#include <psp2/net/netctl.h>
#include <psp2/sysmodule.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace obf::net {

struct Address {
    uint32_t ip = 0;  // host byte order
    uint16_t port = 0;
    std::string text() const {
        return std::to_string(ip >> 24) + "." + std::to_string(ip >> 16 & 255) + "." + std::to_string(ip >> 8 & 255) + "." + std::to_string(ip & 255) + ":" + std::to_string(port);
    }
    static bool parse(const std::string& s, uint16_t port, Address& a) {  // four numbers with dots; names are not looked up
        unsigned b[4];
        char rest;
        if (std::sscanf(s.c_str(), "%u.%u.%u.%u%c", &b[0], &b[1], &b[2], &b[3], &rest) != 4 || b[0] > 255 || b[1] > 255 || b[2] > 255 || b[3] > 255) return false;
        a.ip = b[0] << 24 | b[1] << 16 | b[2] << 8 | b[3], a.port = port;
        return true;
    }
    bool operator==(const Address& o) const { return ip == o.ip && port == o.port; }
};

// The console's network, once a run: the system's module, the library's own memory, the connection's state.
// why: what failed, with the system's code. Nothing is taken back: a fresh start of the app frees it.
inline bool net_start(std::string* why = nullptr) {
    static bool up = false;
    if (up) return true;
    auto fail = [&](const char* what, int code) {
        char line[96];
        std::snprintf(line, sizeof line, "%s: 0x%08X", what, static_cast<unsigned>(code));
        if (why) *why = line;
        return false;
    };
    if (sceSysmoduleIsLoaded(SCE_SYSMODULE_NET) != SCE_SYSMODULE_LOADED)
        if (const int r = sceSysmoduleLoadModule(SCE_SYSMODULE_NET); r < 0) return fail("the network module did not load", r);
    if (sceNetShowNetstat() == static_cast<int>(SCE_NET_ERROR_ENOTINIT)) {  // not started by anything else in this process
        const int size = 1024 * 1024;  // as the SDK's samples; one socket of small packets needs far less. unverified: a smaller pool
        static void* memory = std::malloc(static_cast<size_t>(size));
        if (!memory) return fail("no memory for the network", 0);
        SceNetInitParam param{memory, size, 0};
        if (const int r = sceNetInit(&param); r < 0) return fail("sceNetInit", r);
    }
    sceNetCtlInit();  // an error here means it is up already
    return up = true;
}

inline bool net_connected() {  // the console has an address (Wi-Fi up); false also before net_start
    int state = 0;
    return sceNetCtlInetGetState(&state) >= 0 && state == SCE_NETCTL_STATE_CONNECTED;
}

inline std::string net_own_address() {
    SceNetCtlInfo info{};
    return sceNetCtlInetGetInfo(SCE_NETCTL_INFO_GET_IP_ADDRESS, &info) >= 0 ? std::string(info.ip_address) : std::string();
}

class Udp {
public:
    explicit Udp(uint16_t port = 0, bool broadcast = false) {  // port 0: any free one
        if (!net_start(&why_)) return;
        fd_ = sceNetSocket("bf1942", SCE_NET_AF_INET, SCE_NET_SOCK_DGRAM, 0);
        if (fd_ < 0) {
            note("sceNetSocket", fd_);
            return;
        }
        const int yes = 1;
        if (broadcast) sceNetSetsockopt(fd_, SCE_NET_SOL_SOCKET, SCE_NET_SO_BROADCAST, &yes, sizeof yes);
        int r = sceNetSetsockopt(fd_, SCE_NET_SOL_SOCKET, SCE_NET_SO_NBIO, &yes, sizeof yes);  // never waits
        SceNetSockaddrIn me{};
        me.sin_len = sizeof me, me.sin_family = SCE_NET_AF_INET, me.sin_addr.s_addr = sceNetHtonl(SCE_NET_INADDR_ANY), me.sin_port = sceNetHtons(port);
        if (r >= 0) r = sceNetBind(fd_, reinterpret_cast<SceNetSockaddr*>(&me), sizeof me);
        if (r < 0) note("the socket's set-up", r), sceNetSocketClose(fd_), fd_ = -1;
    }
    ~Udp() {
        if (fd_ >= 0) sceNetSocketClose(fd_);
    }
    Udp(const Udp&) = delete;
    Udp& operator=(const Udp&) = delete;
    bool ok() const { return fd_ >= 0; }
    const std::string& why() const { return why_; }  // why there is no socket
    uint16_t port() const {
        SceNetSockaddrIn me{};
        unsigned int n = sizeof me;
        return fd_ >= 0 && sceNetGetsockname(fd_, reinterpret_cast<SceNetSockaddr*>(&me), &n) >= 0 ? sceNetNtohs(me.sin_port) : 0;
    }
    bool send(const Address& to, const void* d, size_t n) {
        SceNetSockaddrIn a{};
        a.sin_len = sizeof a, a.sin_family = SCE_NET_AF_INET, a.sin_addr.s_addr = sceNetHtonl(to.ip), a.sin_port = sceNetHtons(to.port);
        return fd_ >= 0 && sceNetSendto(fd_, d, static_cast<unsigned int>(n), 0, reinterpret_cast<const SceNetSockaddr*>(&a), sizeof a) == static_cast<int>(n);
    }
    bool recv(Address& from, std::vector<uint8_t>& d) {  // false: nothing has come
        SceNetSockaddrIn a{};
        unsigned int len = sizeof a;
        d.resize(2048);
        const int n = fd_ >= 0 ? sceNetRecvfrom(fd_, d.data(), static_cast<unsigned int>(d.size()), 0, reinterpret_cast<SceNetSockaddr*>(&a), &len) : -1;
        if (n < 0) return d.clear(), false;  // SCE_NET_ERROR_EWOULDBLOCK when there is nothing
        d.resize(static_cast<size_t>(n)), from.ip = sceNetNtohl(a.sin_addr.s_addr), from.port = sceNetNtohs(a.sin_port);
        return true;
    }

private:
    void note(const char* what, int code) {
        char line[96];
        std::snprintf(line, sizeof line, "%s: 0x%08X", what, static_cast<unsigned>(code));
        why_ = line;
    }
    int fd_ = -1;
    std::string why_;
};

}  // namespace obf::net
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/time.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cstdint>
#include <string>
#include <vector>

#ifndef MSG_NOSIGNAL  // not every system has it (the Vita's newlib)
#define MSG_NOSIGNAL 0
#endif

namespace obf::net {

struct Address {
    uint32_t ip = 0;  // host byte order
    uint16_t port = 0;
    std::string text() const {
        return std::to_string(ip >> 24) + "." + std::to_string(ip >> 16 & 255) + "." + std::to_string(ip >> 8 & 255) + "." + std::to_string(ip & 255) + ":" + std::to_string(port);
    }
    static bool parse(const std::string& s, uint16_t port, Address& a) {
        in_addr in{};
        if (inet_pton(AF_INET, s.c_str(), &in) != 1) return false;
        a.ip = ntohl(in.s_addr), a.port = port;
        return true;
    }
    bool operator==(const Address& o) const { return ip == o.ip && port == o.port; }
};

class Udp {
public:
    explicit Udp(uint16_t port = 0, bool broadcast = false) {  // port 0: any free one
        fd_ = socket(AF_INET, SOCK_DGRAM, 0);
        if (fd_ < 0) return;
        const int yes = 1;
        if (broadcast) setsockopt(fd_, SOL_SOCKET, SO_BROADCAST, &yes, sizeof yes);
        fcntl(fd_, F_SETFL, fcntl(fd_, F_GETFL, 0) | O_NONBLOCK);
        sockaddr_in me{};
        me.sin_family = AF_INET, me.sin_addr.s_addr = htonl(INADDR_ANY), me.sin_port = htons(port);
        if (bind(fd_, reinterpret_cast<sockaddr*>(&me), sizeof me) < 0) close(fd_), fd_ = -1;
    }
    ~Udp() {
        if (fd_ >= 0) close(fd_);
    }
    Udp(const Udp&) = delete;
    Udp& operator=(const Udp&) = delete;
    bool ok() const { return fd_ >= 0; }
    uint16_t port() const {
        sockaddr_in me{};
        socklen_t n = sizeof me;
        return fd_ >= 0 && getsockname(fd_, reinterpret_cast<sockaddr*>(&me), &n) == 0 ? ntohs(me.sin_port) : 0;
    }
    bool send(const Address& to, const void* d, size_t n) {
        sockaddr_in a{};
        a.sin_family = AF_INET, a.sin_addr.s_addr = htonl(to.ip), a.sin_port = htons(to.port);
        return fd_ >= 0 && sendto(fd_, d, n, 0, reinterpret_cast<sockaddr*>(&a), sizeof a) == static_cast<ssize_t>(n);
    }
    bool recv(Address& from, std::vector<uint8_t>& d) {  // false: nothing has come
        sockaddr_in a{};
        socklen_t len = sizeof a;
        d.resize(2048);
        const ssize_t n = fd_ >= 0 ? recvfrom(fd_, d.data(), d.size(), 0, reinterpret_cast<sockaddr*>(&a), &len) : -1;
        if (n < 0) return d.clear(), false;
        d.resize(static_cast<size_t>(n)), from.ip = ntohl(a.sin_addr.s_addr), from.port = ntohs(a.sin_port);
        return true;
    }

private:
    int fd_ = -1;
};

// One short conversation over TCP (the master's list): connect by name, send, read until the other side has said
// enough or the time is up. Blocking with a time limit; PC only.
class Tcp {
public:
    Tcp(const std::string& host, uint16_t port, int seconds = 6) {
        addrinfo hints{}, *found = nullptr;
        hints.ai_family = AF_INET, hints.ai_socktype = SOCK_STREAM;
        if (getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &found) != 0 || !found) return;
        fd_ = socket(AF_INET, SOCK_STREAM, 0);
        const timeval limit{seconds, 0};
        if (fd_ >= 0) setsockopt(fd_, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof limit), setsockopt(fd_, SOL_SOCKET, SO_SNDTIMEO, &limit, sizeof limit);
        if (fd_ >= 0 && connect(fd_, found->ai_addr, found->ai_addrlen) != 0) close(fd_), fd_ = -1;
        freeaddrinfo(found);
    }
    ~Tcp() {
        if (fd_ >= 0) close(fd_);
    }
    Tcp(const Tcp&) = delete;
    Tcp& operator=(const Tcp&) = delete;
    bool ok() const { return fd_ >= 0; }
    bool send(const std::string& s) { return fd_ >= 0 && ::send(fd_, s.data(), s.size(), MSG_NOSIGNAL) == static_cast<ssize_t>(s.size()); }
    bool more(std::string& to) {  // false: closed or the time is up
        char buf[2048];
        const ssize_t n = fd_ >= 0 ? ::recv(fd_, buf, sizeof buf, 0) : -1;
        if (n <= 0) return false;
        to.append(buf, static_cast<size_t>(n));
        return true;
    }

private:
    int fd_ = -1;
};

}  // namespace obf::net
#endif
