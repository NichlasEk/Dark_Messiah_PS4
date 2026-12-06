#pragma once

#include "recomp_cpu.h"

/* Sample the active dispatch on the presenting context once per launch. */
void sc2_ps4_profile_guest(RecompCpu *cpu);

#ifdef __PS4__
#include <orbis/libkernel.h>

typedef struct Sc2WorkerClock {
    clockid_t clock;
    uint32_t tid, entry, frame;
    uint64_t wall_us, cpu_us;
    int valid;
} Sc2WorkerClock;

int sc2_gap_com_enter(RecompCpu *cpu, uint32_t ret);
/* Short intervals measured about 15k calls, busy Mar Sara intervals about 105k. */
#define SC2_BUSY_GAP_CALLS 80000u
#define SC2_GAP_START_RET 0x009ff1d0u
#define SC2_GAP_END_RET   0x009fd605u
void sc2_gap_com_leave(RecompCpu *cpu, uint32_t ret);

typedef struct {
    uint64_t import_start, before_gate, lock_us, condition_us;
    unsigned entries;
} Sc2QueryTiming;
extern __thread Sc2QueryTiming *sc2_query_timing;

void sc2_worker_checkpoint(void);
void sc2_worker_enter(Sc2WorkerClock *worker, uint32_t tid, uint32_t entry);
void sc2_worker_leave(Sc2WorkerClock *worker);
#endif
