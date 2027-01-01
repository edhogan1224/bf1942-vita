// The line to a server on the Vita: the socket, the session, and a thread that keeps both going whatever the
// main thread does (a level load takes a minute; the server must hear from us all the while).
// Everything of `s` is touched only under Hold, by either thread.
#pragma once
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/rng.h>
#include <psp2/kernel/threadmgr.h>

#include <string>

#include "net_session.h"
#include "net_udp.h"

class NetLine {
public:
    obf::net::Session s;
    std::string why;  // why there is no line

    explicit NetLine(const obf::net::Address& to) : to_(to) {
        if (!udp_.ok()) {
            why = udp_.why().empty() ? "no socket" : udp_.why();
            return;
        }
        if (!obf::net::net_connected()) {
            why = "the console is not on a network";
            return;
        }
        ready_ = true;
    }
    // Asks the server in: the player's name, the owner's key (never sent itself) and objects.rfa's checksum.
    bool open(const std::string& name, const std::string& key, uint32_t objects_crc) {
        if (!ready_ || live_) return false;
        lock_ = sceKernelCreateMutex("bf_net", 0, 0, nullptr);
        s.link.send = [this](const obf::net::Bytes& d) { udp_.send(to_, d.data(), d.size()), ++sent; };
        uint32_t any = 0;  // "any number (the original takes its clock's)"
        sceKernelGetRandomNumber(&any, sizeof any);
        s.random = any ^ static_cast<uint32_t>(sceKernelGetProcessTimeWide());
        s.name = name, s.key = key, s.objects_crc = objects_crc;
        s.open("", now());
        NetLine* self = this;
        thread_ = sceKernelCreateThread("bf_net", entry, 0x10000100 - 4, 64 * 1024, 0, 0, nullptr);
        live_ = lock_ >= 0 && thread_ >= 0 && sceKernelStartThread(thread_, sizeof self, &self) >= 0;
        if (!live_) why = "no thread for the network";
        return live_;
    }
    ~NetLine() {
        if (live_) {
            {
                Hold h(*this);
                s.close(), stop_ = true;  // the goodbye goes out with this
            }
            sceKernelWaitThreadEnd(thread_, nullptr, nullptr);
        }
        if (thread_ >= 0) sceKernelDeleteThread(thread_);
        if (lock_ >= 0) sceKernelDeleteMutex(lock_);
    }
    NetLine(const NetLine&) = delete;
    NetLine& operator=(const NetLine&) = delete;

    bool ready() const { return ready_; }  // a socket, and the console on a network
    bool live() const { return live_; }
    static uint32_t now() { return static_cast<uint32_t>(sceKernelGetProcessTimeWide() / 1000) + 1000; }  // ms; never 0
    struct Hold {
        explicit Hold(NetLine& l) : l_(l) { sceKernelLockMutex(l_.lock_, 1, nullptr); }
        ~Hold() { sceKernelUnlockMutex(l_.lock_, 1); }
        Hold(const Hold&) = delete;
        Hold& operator=(const Hold&) = delete;

    private:
        NetLine& l_;
    };
    obf::net::Session::Stage stage() {
        Hold h(*this);
        return s.stage();
    }
    unsigned sent = 0, got = 0;  // packets, for the log

private:
    static int entry(SceSize, void* arg) {
        NetLine* self = *static_cast<NetLine**>(arg);
        // Core 1: the physics thread's, which has nothing to do while a server runs the battle.
        sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), 0x20000);
        obf::net::Bytes d;
        for (;;) {
            {
                Hold h(*self);
                if (self->stop_) return 0;
                obf::net::Address from;
                while (self->udp_.recv(from, d))
                    if (from == self->to_) self->s.got(d.data(), d.size(), now()), ++self->got;
                self->s.tick(now());
            }
            sceKernelDelayThread(4000);  // 4 ms: the session sends at most one packet a 33 ms frame
        }
    }
    obf::net::Udp udp_;
    obf::net::Address to_;
    SceUID lock_ = -1, thread_ = -1;
    bool ready_ = false, live_ = false, stop_ = false;
};
