// One low-priority thread on core 2 for work that may take a few pictures (the bots' routes): jobs in the order given.
#pragma once
#include <psp2/kernel/threadmgr.h>

#include <deque>
#include <functional>

class Background {
public:
    Background() {
        lock_ = sceKernelCreateMutex("bf_jobs", 0, 0, nullptr), go_ = sceKernelCreateSema("bf_job", 0, 0, 4096, nullptr);
        Background* self = this;
        thread_ = sceKernelCreateThread("bf_background", entry, 0x10000100 + 31, 128 * 1024, 0, 0, nullptr);
        live_ = lock_ >= 0 && go_ >= 0 && thread_ >= 0 && sceKernelStartThread(thread_, sizeof self, &self) >= 0;
    }
    ~Background() {
        sceKernelLockMutex(lock_, 1, nullptr);
        stop_ = true, jobs_.clear();
        sceKernelUnlockMutex(lock_, 1);
        sceKernelSignalSema(go_, 1);
        if (live_) sceKernelWaitThreadEnd(thread_, nullptr, nullptr);
        if (thread_ >= 0) sceKernelDeleteThread(thread_);
        sceKernelDeleteSema(go_), sceKernelDeleteMutex(lock_);
    }
    Background(const Background&) = delete;
    Background& operator=(const Background&) = delete;

    bool live() const { return live_; }
    void add(std::function<void()> job) {
        if (!live_) return job();
        sceKernelLockMutex(lock_, 1, nullptr);
        jobs_.push_back(std::move(job));
        sceKernelUnlockMutex(lock_, 1);
        sceKernelSignalSema(go_, 1);
    }

private:
    static int entry(SceSize, void* arg) {
        Background* self = *static_cast<Background**>(arg);
        sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), 0x40000);
        for (;;) {
            sceKernelWaitSema(self->go_, 1, nullptr);
            std::function<void()> job;
            sceKernelLockMutex(self->lock_, 1, nullptr);
            const bool stop = self->stop_;
            if (!self->jobs_.empty()) job = std::move(self->jobs_.front()), self->jobs_.pop_front();
            sceKernelUnlockMutex(self->lock_, 1);
            if (stop) return 0;
            if (job) job();
        }
    }
    SceUID lock_, go_, thread_ = -1;
    bool live_ = false, stop_ = false;
    std::deque<std::function<void()>> jobs_;
};
