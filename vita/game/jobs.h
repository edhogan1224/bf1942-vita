// Jolt's work on the calling thread and three more, on cores 1, 2 and 3. Call after Jolt is set up (a Physics exists).
#pragma once
namespace JPH { class JobSystem; }
JPH::JobSystem* physics_jobs();
