// Apart from main.cpp because Jolt is built without run-time type information, which a class derived from its own needs.
#include "../probe/jobs_vita.h"

#include "jobs.h"

JPH::JobSystem* physics_jobs() {
    static JobSystemVita jobs(2048, 8, 3);
    return &jobs;
}
