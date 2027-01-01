// Jolt job system on native Vita threads. std::thread gives no control over stack size or core, and on this
// console a thread only reaches a chosen core if it pins itself.
#pragma once
#include <Jolt/Jolt.h>
#include <Jolt/Core/JobSystemWithBarrier.h>
#include <Jolt/Core/FixedSizeFreeList.h>
#include <psp2/kernel/threadmgr.h>

class JobSystemVita final : public JPH::JobSystemWithBarrier {
public:
    JobSystemVita(JPH::uint max_jobs, JPH::uint max_barriers, int workers) : JobSystemWithBarrier(max_barriers), n_(workers) {
        jobs_.Init(max_jobs, max_jobs);
        cap_ = max_jobs;
        ring_ = new Job*[cap_];
        sceKernelCreateLwMutex(&mx_, "jobs_mx", 0, 0, nullptr);
        sem_ = sceKernelCreateSema("jobs_sem", 0, 0, 0x7fffffff, nullptr);
        for (int i = 0; i < n_; ++i) {
            Start s{this, i};
            th_[i] = sceKernelCreateThread("jolt_worker", worker, 0x10000100, 256 * 1024, 0, 0, nullptr);
            sceKernelStartThread(th_[i], sizeof s, &s);
        }
    }
    ~JobSystemVita() override {
        quit_ = true;
        sceKernelSignalSema(sem_, n_);
        for (int i = 0; i < n_; ++i) { sceKernelWaitThreadEnd(th_[i], nullptr, nullptr); sceKernelDeleteThread(th_[i]); }
        sceKernelDeleteSema(sem_);
        sceKernelDeleteLwMutex(&mx_);
        delete[] ring_;
    }
    int GetMaxConcurrency() const override { return n_ + 1; }
    JobHandle CreateJob(const char* name, JPH::ColorArg color, const JobFunction& fn, JPH::uint32 deps) override {
        JPH::uint32 idx;
        while ((idx = jobs_.ConstructObject(name, color, this, fn, deps)) == decltype(jobs_)::cInvalidObjectIndex) sceKernelDelayThread(50);
        Job* job = &jobs_.Get(idx);
        JobHandle h(job);
        if (deps == 0) QueueJob(job);
        return h;
    }

protected:
    void QueueJob(Job* j) override { QueueJobs(&j, 1); }
    void QueueJobs(Job** j, JPH::uint n) override {
        JPH::uint put = 0;
        while (put < n) {
            sceKernelLockLwMutex(&mx_, 1, nullptr);
            JPH::uint before = put;
            for (; put < n && count_ < cap_; ++put, ++count_) { j[put]->AddRef(); ring_[(head_ + count_) % cap_] = j[put]; }
            sceKernelUnlockLwMutex(&mx_, 1);
            if (put > before) sceKernelSignalSema(sem_, static_cast<int>(put - before));
            else sceKernelDelayThread(50);
        }
    }
    void FreeJob(Job* j) override { jobs_.DestructObject(j); }

private:
    struct Start { JobSystemVita* self; int i; };
    static int worker(SceSize, void* arg) {
        Start s = *static_cast<Start*>(arg);
        sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), 0x20000 << s.i);  // cores 1, 2, 3
        for (;;) {
            sceKernelWaitSema(s.self->sem_, 1, nullptr);
            if (s.self->quit_) return 0;
            Job* j = nullptr;
            sceKernelLockLwMutex(&s.self->mx_, 1, nullptr);
            if (s.self->count_) { j = s.self->ring_[s.self->head_]; s.self->head_ = (s.self->head_ + 1) % s.self->cap_; --s.self->count_; }
            sceKernelUnlockLwMutex(&s.self->mx_, 1);
            if (j) { j->Execute(); j->Release(); }
        }
    }
    JPH::FixedSizeFreeList<Job> jobs_;
    Job** ring_;
    JPH::uint cap_ = 0, head_ = 0, count_ = 0;
    SceKernelLwMutexWork mx_;
    SceUID sem_, th_[3];
    int n_;
    volatile bool quit_ = false;
};
