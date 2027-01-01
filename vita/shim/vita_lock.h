// Locks for Jolt on the Vita. Its physics locks are held for well under a microsecond and rarely contested; newlib's
// std::mutex and std::shared_mutex cost more than the work they guard. Spins briefly, then sleeps, so that a thread
// of higher priority on the same core (sound) cannot hang it.
#pragma once
#include <psp2/kernel/threadmgr.h>

#include <atomic>

class VitaSharedLock {
public:
    VitaSharedLock() = default;
    VitaSharedLock(const VitaSharedLock&) = delete;
    VitaSharedLock& operator=(const VitaSharedLock&) = delete;
    bool try_lock() {
        int free = 0;
        return state_.compare_exchange_strong(free, -1, std::memory_order_acquire, std::memory_order_relaxed);
    }
    void lock() {
        for (int n = 0; !try_lock(); ++n) wait(n);
    }
    void unlock() { state_.store(0, std::memory_order_release); }
    bool try_lock_shared() {
        int s = state_.load(std::memory_order_relaxed);
        return s >= 0 && state_.compare_exchange_strong(s, s + 1, std::memory_order_acquire, std::memory_order_relaxed);
    }
    void lock_shared() {
        for (int n = 0; !try_lock_shared(); ++n) wait(n);
    }
    void unlock_shared() { state_.fetch_sub(1, std::memory_order_release); }

private:
    static void wait(int n) {
        if (n > 200) sceKernelDelayThread(20);
    }
    std::atomic<int> state_{0};  // -1: written; n: read by n threads
};
