// Runs fn(0..n-1) over the calling thread and workers on their own cores: by default three, on cores 1, 2 and 3 (core 3
// needs CapUnlocker; without it its worker fails to pin itself and the system schedules it elsewhere). offset: their
// priority against the main thread's, lower is sooner; the renderer's (-16) go before the physics' (-8), whose step
// runs beside the drawing.
#pragma once
#include <psp2/kernel/threadmgr.h>
#include <pthread.h>

#include <atomic>

class Workers {
public:
    explicit Workers(int first_core = 1, int count = 3, int offset = -16) : count_(count < kThreads ? count : kThreads) {
        go_ = sceKernelCreateSema("obf_go", 0, 0, 64, nullptr), done_ = sceKernelCreateSema("obf_done", 0, 0, 64, nullptr);
        for (int i = 0; i < count_; ++i) {
            Start s{this, first_core + i};
            thread_[i] = sceKernelCreateThread("obf_worker", entry, 0x10000100 + offset, 128 * 1024, 0, 0, nullptr);
            if (thread_[i] >= 0 && sceKernelStartThread(thread_[i], sizeof s, &s) >= 0) ++live_;
        }
    }
    ~Workers() {
        fn_ = nullptr;
        sceKernelSignalSema(go_, live_);
        for (SceUID t : thread_)
            if (t >= 0) sceKernelWaitThreadEnd(t, nullptr, nullptr), sceKernelDeleteThread(t);
        sceKernelDeleteSema(go_), sceKernelDeleteSema(done_);
    }
    Workers(const Workers&) = delete;
    Workers& operator=(const Workers&) = delete;

    template <class F>
    void run(int n, F&& f) {
        if (n <= 0) return;
        int helpers = n - 1 < live_ ? n - 1 : live_;
        ctx_ = &f, n_ = n, next_.store(0, std::memory_order_relaxed);
        fn_ = [](void* c, int i) { (*static_cast<std::remove_reference_t<F>*>(c))(i); };
        if (helpers) sceKernelSignalSema(go_, helpers);
        take();
        if (helpers) sceKernelWaitSema(done_, helpers, nullptr);
    }

private:
    static constexpr int kThreads = 3;
    struct Start { Workers* self; int i; };
    void take() {
        for (int i; (i = next_.fetch_add(1)) < n_;) fn_(ctx_, i);
    }
    static int entry(SceSize, void* arg) {
        Start s = *static_cast<Start*>(arg);
        sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), 0x10000 << s.i);
        for (;;) {
            sceKernelWaitSema(s.self->go_, 1, nullptr);
            if (!s.self->fn_) return 0;
            s.self->take();
            sceKernelSignalSema(s.self->done_, 1);
        }
    }
    SceUID go_, done_, thread_[kThreads] = {-1, -1, -1};
    int count_, live_ = 0, n_ = 0;
    void (*fn_)(void*, int) = nullptr;
    void* ctx_ = nullptr;
    std::atomic<int> next_{0};
};

// One thread on a core of its own choosing that runs a job while its owner does something else: start(), then wait().
// Without a thread (none to be had) the job runs in start().
// A pthread, not a thread of the kernel's own making: its job may wait on a std::condition_variable (Jolt's barrier
// does), and this console's pthread layer crashes in that wait on a thread it did not make itself (seen 2026-12-24:
// data abort reading address 8 in pte_osSemaphoreCancellablePend, from std::condition_variable::wait).
class Aside {
public:
    Aside(int core, int offset, int stack) : core_(core), offset_(offset) {
        go_ = sceKernelCreateSema("obf_aside_go", 0, 0, 1, nullptr), done_ = sceKernelCreateSema("obf_aside_done", 0, 0, 1, nullptr);
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_attr_setstacksize(&attr, static_cast<size_t>(stack));
        live_ = go_ >= 0 && done_ >= 0 && pthread_create(&thread_, &attr, entry, this) == 0;
        pthread_attr_destroy(&attr);
    }
    ~Aside() {
        fn_ = nullptr;
        if (live_) sceKernelSignalSema(go_, 1), pthread_join(thread_, nullptr);
        sceKernelDeleteSema(go_), sceKernelDeleteSema(done_);
    }
    Aside(const Aside&) = delete;
    Aside& operator=(const Aside&) = delete;
    bool live() const { return live_; }

    template <class F>
    void start(F& f) {  // f lives until wait() returns
        ctx_ = &f, fn_ = [](void* c) { (*static_cast<F*>(c))(); };
        if (live_) sceKernelSignalSema(go_, 1), busy_ = true;
        else fn_(ctx_);
    }
    void wait() {
        if (busy_) sceKernelWaitSema(done_, 1, nullptr), busy_ = false;
    }

private:
    static void* entry(void* arg) {
        Aside* self = static_cast<Aside*>(arg);
        sceKernelChangeThreadPriority(sceKernelGetThreadId(), 0x10000100 + self->offset_);
        sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), 0x10000 << self->core_);
        for (;;) {
            sceKernelWaitSema(self->go_, 1, nullptr);
            if (!self->fn_) return nullptr;
            self->fn_(self->ctx_);
            sceKernelSignalSema(self->done_, 1);
        }
    }
    SceUID go_, done_;
    pthread_t thread_{};
    int core_, offset_;
    bool live_ = false, busy_ = false;
    void (*fn_)(void*) = nullptr;
    void* ctx_ = nullptr;
};
