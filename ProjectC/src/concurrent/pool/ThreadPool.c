#include "ThreadPool.h"     // must stay first

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(PCCORE_OS_WINDOWS)
#include <malloc.h>
#endif

// ------------------------------------------------------------------ atomic shorthands
#define LD(p, mo)              atomic_load_explicit(ATOMIC_PTR(p), mo)
#define ST(p, v, mo)           atomic_store_explicit(ATOMIC_PTR(p), v, mo)
#define FADD(p, v, mo)         atomic_fetch_add_explicit(ATOMIC_PTR(p), v, mo)
#define FSUB(p, v, mo)         atomic_fetch_sub_explicit(ATOMIC_PTR(p), v, mo)
#define XCHG(p, v, mo)         atomic_exchange_explicit(ATOMIC_PTR(p), v, mo)
#define CAS_W(p, e, d, s, f)   atomic_compare_exchange_weak_explicit(ATOMIC_PTR(p), e, d, s, f)
#define CAS_S(p, e, d, s, f)   atomic_compare_exchange_strong_explicit(ATOMIC_PTR(p), e, d, s, f)

#define DEP_NIL 0xFFFFFFFFu
#define NOT_A_WORKER ((size_t)-1)
#define MAX_DETECT_CPUS 256

_Static_assert((TQ_CAPACITY & (TQ_CAPACITY - 1)) == 0, "TQ_CAPACITY must be a power of two");
_Static_assert((ARENA_CAPACITY & (ARENA_CAPACITY - 1)) == 0, "ARENA_CAPACITY must be a power of two");
_Static_assert(ARENA_CAPACITY <= TQ_CAPACITY, "a queue must never be able to overflow");
_Static_assert(TASK_STATE_FREE == 0, "a zeroed arena must mean FREE");
_Static_assert(ATOMIC_INT_LOCK_FREE == 2, "int must be lock-free");
_Static_assert(ATOMIC_LLONG_LOCK_FREE == 2, "64-bit atomics must be lock-free");
_Static_assert(sizeof(TaskHandle) % CL == 0, "TaskHandle must be a whole number of cache lines");

static _Thread_local Thrd*  g_worker_pool = NULL;
static _Thread_local size_t g_worker_thread_id = NOT_A_WORKER;

static INLINE void pc_yield(void) {
#if defined(PCCORE_OS_WINDOWS)
    SwitchToThread();
#else
    sched_yield();
#endif
}

static void* pc_aligned_alloc(size_t align, size_t size) {
#if defined(PCCORE_OS_WINDOWS)
    return _aligned_malloc(size, align);
#else
    return aligned_alloc(align, (size + align - 1) & ~(align - 1));
#endif
}

static void pc_aligned_free(void* p) {
#if defined(PCCORE_OS_WINDOWS)
    _aligned_free(p);
#else
    free(p);
#endif
}

static void execute_task_handle(TaskHandle* task);

// ------------------------------------------------------------------ bounded MPMC queue (Vyukov)
static void init_mpmc_queue(MPMCQueue* q) {
    for (size_t i = 0; i < TQ_CAPACITY; i++) {
        ST(&q->ring[i].sequence, i, memory_order_relaxed);
        q->ring[i].task = NULL;
    }
    ST(&q->head, 0, memory_order_relaxed);
    ST(&q->tail, 0, memory_order_relaxed);
}

static bool mpmc_push(MPMCQueue* q, TaskHandle* task) {
    size_t pos = LD(&q->tail, memory_order_relaxed);
    for (;;) {
        QueueCell* cell = &q->ring[pos & (TQ_CAPACITY - 1)];
        size_t seq = LD(&cell->sequence, memory_order_acquire);
        intptr_t dif = (intptr_t)seq - (intptr_t)pos;
        if (dif == 0) {
            if (CAS_W(&q->tail, &pos, pos + 1, memory_order_relaxed, memory_order_relaxed)) {
                cell->task = task;
                ST(&cell->sequence, pos + 1, memory_order_release);
                return true;
            }
        } else if (dif < 0) {
            return false;                       // full (or a pop on this cell is still finishing)
        } else {
            pos = LD(&q->tail, memory_order_relaxed);
        }
    }
}

static TaskHandle* mpmc_pop(MPMCQueue* q) {
    size_t pos = LD(&q->head, memory_order_relaxed);
    for (;;) {
        QueueCell* cell = &q->ring[pos & (TQ_CAPACITY - 1)];
        size_t seq = LD(&cell->sequence, memory_order_acquire);
        intptr_t dif = (intptr_t)seq - (intptr_t)(pos + 1);
        if (dif == 0) {
            if (CAS_W(&q->head, &pos, pos + 1, memory_order_relaxed, memory_order_relaxed)) {
                TaskHandle* t = cell->task;
                ST(&cell->sequence, pos + TQ_CAPACITY, memory_order_release);
                return t;
            }
        } else if (dif < 0) {
            return NULL;                        // empty
        } else {
            pos = LD(&q->head, memory_order_relaxed);
        }
    }
}

static INLINE MPMCQueue* queue_for(Thrd* pool, TaskPriority prio, CoreType core) {
    return core == CORE_TYPE_PCORE ? &pool->p_queue[prio] : &pool->e_queue[prio];
}

// A queue cannot be truly full (ARENA_CAPACITY <= TQ_CAPACITY); a false return is a transient race, so retry.
static void queue_push(Thrd* pool, TaskPriority prio, CoreType core, TaskHandle* t) {
    MPMCQueue* q = queue_for(pool, prio, core);
    while (!mpmc_push(q, t)) cpu_relax();
}

static INLINE TaskHandle* pop_prio_range(Thrd* pool, CoreType core, int first_prio) {
    for (int p = first_prio; p < TASK_PRIO_COUNT; p++) {
        TaskHandle* t = mpmc_pop(queue_for(pool, (TaskPriority)p, core));
        if (t) return t;
    }
    return NULL;
}

// Stealing rules:
//   PCORE worker: P queues, then E queues (anything).
//   ECORE worker: E queues, then P queues EXCEPT CRITICAL (keeps the critical path on fast cores).
// wake_for_task() below must stay consistent with these rules.
static INLINE TaskHandle* find_task(Thrd* pool, bool is_p_core) {
    TaskHandle* t;
    if (is_p_core) {
        t = pop_prio_range(pool, CORE_TYPE_PCORE, 0);
        return t ? t : pop_prio_range(pool, CORE_TYPE_ECORE, 0);
    }
    t = pop_prio_range(pool, CORE_TYPE_ECORE, 0);
    return t ? t : pop_prio_range(pool, CORE_TYPE_PCORE, TASK_PRIO_CRITICAL + 1);
}

// ------------------------------------------------------------------ waking sleepers (eventcount over a futex)
//
// Sleeper : seq = load(seq); sleepers++; fence; re-check everything; futex_wait(seq, seq0); sleepers--
// Producer: publish work;     fence;       if (sleepers) { seq++; futex_wake }
// The fences make sure one side always sees the other, so a wakeup can never be lost.
static INLINE bool wake_type(Thrd* pool, int t, int32_t n) {
    atomic_thread_fence(memory_order_seq_cst);
    if (LD(&pool->wake[t].sleepers, memory_order_relaxed) > 0) {
        FADD(&pool->wake[t].seq, 1, memory_order_release);
        sys_futex_wake(&pool->wake[t].seq, n);
        return true;
    }
    return false;
}

static INLINE void wake_all(Thrd* pool) {
    atomic_thread_fence(memory_order_seq_cst);
    for (int t = 0; t < 2; t++) {
        if (LD(&pool->wake[t].sleepers, memory_order_relaxed) > 0) {
            FADD(&pool->wake[t].seq, 1, memory_order_release);
            sys_futex_wake(&pool->wake[t].seq, INT32_MAX);
        }
    }
}

static INLINE void wake_for_task(Thrd* pool, CoreType target, TaskPriority prio) {
    if (wake_type(pool, (int)target, 1)) return;
    // nobody of the right type is asleep: try the type that is allowed to steal it
    bool other_may_steal = (target == CORE_TYPE_PCORE) ? (prio != TASK_PRIO_CRITICAL) : true;
    if (other_may_steal) wake_type(pool, target == CORE_TYPE_PCORE ? CORE_TYPE_ECORE : CORE_TYPE_PCORE, 1);
}

// ------------------------------------------------------------------ dependency node pool (Treiber stack, tagged)
static void dep_pool_init(Thrd* pool) {
    MemoryArena* a = &pool->memory_arena;
    for (uint32_t i = 0; i < DEP_NODE_CAPACITY; i++) {
        ST(&a->dep_nodes[i].free_next, i + 1 < DEP_NODE_CAPACITY ? i + 1 : DEP_NIL, memory_order_relaxed);
    }
    ST(&a->dep_free_head, (uint64_t)0, memory_order_relaxed);   // tag 0, index 0
}

static DependencyNode* dep_node_alloc(Thrd* pool) {
    MemoryArena* a = &pool->memory_arena;
    uint64_t head = LD(&a->dep_free_head, memory_order_acquire);
    for (;;) {
        uint32_t idx = (uint32_t)head;
        if (idx == DEP_NIL) return NULL;
        uint32_t next = LD(&a->dep_nodes[idx].free_next, memory_order_relaxed);
        uint64_t tag = (uint32_t)((head >> 32) + 1);
        uint64_t nh = (tag << 32) | next;
        if (CAS_W(&a->dep_free_head, &head, nh, memory_order_acq_rel, memory_order_acquire))
            return &a->dep_nodes[idx];
    }
}

static void dep_node_free(Thrd* pool, DependencyNode* n) {
    MemoryArena* a = &pool->memory_arena;
    uint32_t idx = (uint32_t)(n - a->dep_nodes);
    uint64_t head = LD(&a->dep_free_head, memory_order_relaxed);
    uint64_t nh;
    do {
        ST(&n->free_next, (uint32_t)head, memory_order_relaxed);
        uint64_t tag = (uint32_t)((head >> 32) + 1);
        nh = (tag << 32) | idx;
    } while (!CAS_W(&a->dep_free_head, &head, nh, memory_order_release, memory_order_relaxed));
}

// ------------------------------------------------------------------ task arena
static void arena_free_task(TaskHandle* t) {
    ST(&t->state, TASK_STATE_FREE, memory_order_release);
}

// Returned task has dependency_count == 1: the "submission hold", released by pool_submit_task.
static TaskHandle* arena_alloc_task(Thrd* pool) {
    size_t misses = 0;
    for (;;) {
        size_t idx = FADD(&pool->memory_arena.arena_idx, 1, memory_order_relaxed);
        TaskHandle* t = &pool->memory_arena.pool_arena[idx & (ARENA_CAPACITY - 1)];

        if (LD(&t->state, memory_order_relaxed) == TASK_STATE_FREE) {
            TaskState expected = TASK_STATE_FREE;
            if (CAS_S(&t->state, &expected, TASK_STATE_WAITING_DEP, memory_order_acq_rel, memory_order_relaxed)) {
                t->func = NULL;
                t->arg = NULL;
                t->simple_func = NULL;
                t->counter = NULL;
                t->feature_result = NULL;
                t->parent = NULL;
                t->pool = pool;
                t->priority = TASK_PRIO_NORMAL;
                t->target_core = CORE_TYPE_PCORE;
                ST(&t->dependents_head, (DependencyNode*)NULL, memory_order_relaxed);
                ST(&t->dependency_count, 1, memory_order_relaxed);
                ST(&t->active, 0, memory_order_relaxed);
                return t;
            }
        }

        // A whole lap without a free slot: the arena is full. Run a task ourselves so the pool keeps draining.
        if (++misses >= ARENA_CAPACITY) {
            misses = 0;
            TaskHandle* h = find_task(pool, true);
            if (h) execute_task_handle(h);
            else   pc_yield();
        } else {
            cpu_relax();
        }
    }
}

// ------------------------------------------------------------------ running tasks
static void schedule_task(TaskHandle* t) {
    // read everything first: once pushed, another worker may run and recycle `t`
    Thrd* pool = t->pool;
    TaskPriority prio = t->priority;
    CoreType target = t->target_core;
    ST(&t->state, TASK_STATE_READY, memory_order_release);
    queue_push(pool, prio, target, t);
    wake_for_task(pool, target, prio);
}

static void execute_task_handle(TaskHandle* task) {
    Thrd* pool = task->pool;
    ST(&task->state, TASK_STATE_EXECUTING, memory_order_release);

    void* res = NULL;
    if (task->simple_func)  task->simple_func(task->arg);
    else if (task->func)    res = task->func(task, task->arg);

    if (task->feature_result) ST(task->feature_result, res, memory_order_release);
    ST(&task->state, TASK_STATE_FINISHED, memory_order_release);

    // Fan-out: release dependents. The list is detached with one exchange.
    DependencyNode* node = XCHG(&task->dependents_head, (DependencyNode*)NULL, memory_order_acq_rel);
    while (node) {
        DependencyNode* next = node->next;
        TaskHandle* dep = node->task;
        dep_node_free(pool, node);
        if (FSUB(&dep->dependency_count, 1, memory_order_acq_rel) == 1) schedule_task(dep);
        node = next;
    }

    TaskHandle* parent = task->parent;
    pc_counter_t* counter = task->counter;

    arena_free_task(task);                      // `task` must not be touched after this line

    if (parent && FSUB(&parent->active, 1, memory_order_acq_rel) == 1) {
        wake_all(pool);                         // a pool_fork_active() caller may be asleep
    }
    if (counter && FSUB(counter, 1, memory_order_acq_rel) == 1) {
        sys_futex_wake(counter, INT32_MAX);     // pool_wait() sleepers
        wake_all(pool);                         // pool_wait_active() sleepers
    }
}

// Run tasks until *c <= 0; sleep (on the worker wake word) only when there is nothing to run.
static void help_until_zero(Thrd* pool, pc_counter_t* c) {
    const bool is_worker = (g_worker_pool == pool);
    const CoreType me = is_worker ? pool->info[g_worker_thread_id].core_type : CORE_TYPE_PCORE;
    const bool is_p = (me == CORE_TYPE_PCORE);
    WakeSlot* slot = &pool->wake[me];
    uint32_t idle = 0;

    while (LD(c, memory_order_acquire) > 0 && !LD(&pool->shutdown, memory_order_acquire)) {
        TaskHandle* t = find_task(pool, is_p);
        if (t) { execute_task_handle(t); idle = 0; continue; }
        if (idle++ < 200) { cpu_relax(); continue; }

        int32_t seq = LD(&slot->seq, memory_order_acquire);
        FADD(&slot->sleepers, 1, memory_order_seq_cst);
        atomic_thread_fence(memory_order_seq_cst);

        t = NULL;
        bool no_need_to_sleep = LD(c, memory_order_acquire) <= 0 ||
                                LD(&pool->shutdown, memory_order_acquire) ||
                                (t = find_task(pool, is_p)) != NULL;
        if (!no_need_to_sleep) sys_futex_wait(&slot->seq, seq);
        FSUB(&slot->sleepers, 1, memory_order_relaxed);

        if (t) execute_task_handle(t);
        idle = 0;
    }
}

// ------------------------------------------------------------------ PDE (parallel-for with barrier)
static void pde_run_chunk(Thrd* pool, size_t thread_id) {
    size_t total = pool->pde.total_elements;
    size_t chunk = (total + pool->thread_count - 1) / pool->thread_count;
    size_t start = thread_id * chunk;
    size_t end = (start + chunk > total) ? total : start + chunk;

    if (start < total && pool->pde.func) {
        ParallelRange range = {
            .start_idx = start, .end_idx = end, .thread_id = thread_id,
            .user_data = pool->pde.user_data, .pool = pool
        };
        pool->pde.func(&range);
    }
    if (FSUB(&pool->pde.pending_workers, 1, memory_order_acq_rel) == 1) {
        sys_futex_wake(&pool->pde.pending_workers, INT32_MAX);
    }
}

// ------------------------------------------------------------------ topology detection
typedef struct {
    uint32_t cpu_index;
    uint32_t core_id;
    CoreType type;
    bool smt;
} CpuDesc;

// "0-3,8,10-11" -> mask
static void parse_cpulist(const char* s, bool* mask, size_t cap) {
    while (*s) {
        while (*s && (*s < '0' || *s > '9')) s++;
        if (!*s) break;
        char* end;
        long a = strtol(s, &end, 10), b = a;
        s = end;
        if (*s == '-') { s++; b = strtol(s, &end, 10); s = end; }
        for (long i = a; i <= b; i++) if (i >= 0 && (size_t)i < cap) mask[i] = true;
    }
}

// order: physical-core primaries (fast first, then slow), SMT siblings last
static int cpu_cmp(const void* pa, const void* pb) {
    const CpuDesc* a = (const CpuDesc*)pa;
    const CpuDesc* b = (const CpuDesc*)pb;
    if (a->smt != b->smt) return a->smt ? 1 : -1;
    if (a->type != b->type) return (int)a->type - (int)b->type;
    return (a->cpu_index > b->cpu_index) - (a->cpu_index < b->cpu_index);
}

// Sorts/filters `cpus` in place and returns how many workers to start.
static size_t topology_select(CpuDesc* cpus, size_t n, size_t want, unsigned flags) {
    if (flags & POOL_FLAG_NO_SMT) {
        size_t k = 0;
        for (size_t i = 0; i < n; i++) if (!cpus[i].smt) cpus[k++] = cpus[i];
        n = k;
    }
    if (n == 0) return 0;
    qsort(cpus, n, sizeof(CpuDesc), cpu_cmp);
    if (want == 0 || want > n) want = n;
    if (want > MAX_POOL_THREADS) want = MAX_POOL_THREADS;

    // Process restricted to slow cores only? Then they are the fast ones for us.
    bool any_p = false;
    for (size_t i = 0; i < want; i++) if (cpus[i].type == CORE_TYPE_PCORE) any_p = true;
    if (!any_p) for (size_t i = 0; i < want; i++) cpus[i].type = CORE_TYPE_PCORE;
    return want;
}

#if defined(PCCORE_OS_LINUX)
static bool read_text_file(const char* path, char* buf, size_t cap) {
    FILE* f = fopen(path, "r");
    if (!f) return false;
    bool ok = fgets(buf, (int)cap, f) != NULL;
    fclose(f);
    return ok;
}

static size_t detect_cpus(CpuDesc* out, size_t max) {
    cpu_set_t allowed;
    CPU_ZERO(&allowed);
    if (sched_getaffinity(0, sizeof allowed, &allowed) != 0) {
        long onln = sysconf(_SC_NPROCESSORS_ONLN);
        for (long i = 0; i < onln && i < CPU_SETSIZE; i++) CPU_SET((int)i, &allowed);
    }

    // Intel hybrid exposes the P-core set here; AMD / non-hybrid CPUs do not have this file.
    static bool perf[CPU_SETSIZE];
    char buf[1024];
    bool hybrid = false;
    memset(perf, 0, sizeof perf);
    if (read_text_file("/sys/devices/cpu_core/cpus", buf, sizeof buf)) {
        parse_cpulist(buf, perf, CPU_SETSIZE);
        hybrid = true;
    }

    size_t n = 0;
    for (int cpu = 0; cpu < CPU_SETSIZE && n < max; cpu++) {
        if (!CPU_ISSET(cpu, &allowed)) continue;
        uint32_t leader = (uint32_t)cpu;
        char path[128];
        snprintf(path, sizeof path, "/sys/devices/system/cpu/cpu%d/topology/thread_siblings_list", cpu);
        if (read_text_file(path, buf, sizeof buf)) {
            const char* s = buf;
            while (*s && (*s < '0' || *s > '9')) s++;
            if (*s) leader = (uint32_t)strtol(s, NULL, 10);     // lowest sibling = the core's primary thread
        }
        out[n].cpu_index = (uint32_t)cpu;
        out[n].core_id = leader;
        out[n].smt = ((uint32_t)cpu != leader);
        out[n].type = (hybrid && !perf[cpu]) ? CORE_TYPE_ECORE : CORE_TYPE_PCORE;
        n++;
    }
    return n;
}

void pool_bind_thread_affinity(size_t cpu_index) {
    if (cpu_index >= CPU_SETSIZE) return;
    cpu_set_t set;
    CPU_ZERO(&set);
    CPU_SET((int)cpu_index, &set);
    (void)pthread_setaffinity_np(pthread_self(), sizeof set, &set);     // best effort
}

#elif defined(PCCORE_OS_WINDOWS)
static size_t detect_cpus(CpuDesc* out, size_t max) {
    size_t n = 0;
    DWORD len = 0;
    GetLogicalProcessorInformationEx(RelationProcessorCore, NULL, &len);
    BYTE* buf = (len && GetLastError() == ERROR_INSUFFICIENT_BUFFER) ? (BYTE*)malloc(len) : NULL;

    if (buf && GetLogicalProcessorInformationEx(RelationProcessorCore,
                                                (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)buf, &len)) {
        DWORD_PTR proc_mask = 0, sys_mask = 0;
        bool have_mask = (GetActiveProcessorGroupCount() == 1) &&
                         GetProcessAffinityMask(GetCurrentProcess(), &proc_mask, &sys_mask);

        // EfficiencyClass: higher = faster. Homogeneous CPUs (Ryzen, non-hybrid Intel) report one class.
        BYTE max_class = 0;
        for (BYTE* p = buf; p < buf + len; p += ((PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)p)->Size) {
            PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX e = (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)p;
            if (e->Relationship == RelationProcessorCore && e->Processor.EfficiencyClass > max_class)
                max_class = e->Processor.EfficiencyClass;
        }

        uint32_t core_counter = 0;
        for (BYTE* p = buf; p < buf + len; p += ((PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)p)->Size) {
            PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX e = (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)p;
            if (e->Relationship != RelationProcessorCore) continue;

            GROUP_AFFINITY ga = e->Processor.GroupMask[0];
            bool first = true;
            for (unsigned bit = 0; bit < 64 && n < max; bit++) {
                if (!((ga.Mask >> bit) & 1)) continue;
                if (have_mask && ga.Group == 0 && !((proc_mask >> bit) & 1)) continue;
                out[n].cpu_index = (uint32_t)ga.Group * 64u + bit;
                out[n].core_id = core_counter;
                out[n].smt = !first;
                out[n].type = (e->Processor.EfficiencyClass == max_class) ? CORE_TYPE_PCORE : CORE_TYPE_ECORE;
                first = false;
                n++;
            }
            core_counter++;
        }
    }
    free(buf);

    if (n == 0) {                                   // fallback: treat every CPU as a plain fast core
        SYSTEM_INFO si;
        GetSystemInfo(&si);
        for (DWORD i = 0; i < si.dwNumberOfProcessors && n < max && i < 64; i++) {
            out[n].cpu_index = i; out[n].core_id = i; out[n].smt = false; out[n].type = CORE_TYPE_PCORE; n++;
        }
    }
    return n;
}

void pool_bind_thread_affinity(size_t cpu_index) {
    GROUP_AFFINITY ga;
    memset(&ga, 0, sizeof ga);
    ga.Group = (WORD)(cpu_index / 64);
    ga.Mask = (KAFFINITY)1 << (cpu_index % 64);
    (void)SetThreadGroupAffinity(GetCurrentThread(), &ga, NULL);        // best effort
}
#endif

// ------------------------------------------------------------------ worker
typedef struct { Thrd* pool; size_t id; } WorkerInit;

#if defined(PCCORE_OS_WINDOWS)
static DWORD WINAPI worker_thread_entry(LPVOID arg)
#else
static void* worker_thread_entry(void* arg)
#endif
{
    WorkerInit* init = (WorkerInit*)arg;
    Thrd* pool = init->pool;
    const size_t tid = init->id;
    free(init);

    g_worker_pool = pool;
    g_worker_thread_id = tid;
#if defined(PCCORE_OS_LINUX)
    pool->info[tid].os_tid = (pid_t)syscall(SYS_gettid);
#else
    pool->info[tid].os_tid = GetCurrentThreadId();
#endif
    if (!(pool->flags & POOL_FLAG_NO_AFFINITY)) pool_bind_thread_affinity(pool->info[tid].cpu_index);

    const CoreType me = pool->info[tid].core_type;
    const bool is_p = (me == CORE_TYPE_PCORE);
    WakeSlot* slot = &pool->wake[me];
    uint32_t pde_gen = 0;

    while (!LD(&pool->shutdown, memory_order_acquire)) {

        // 1. PDE round: once per generation
        uint32_t gen = LD(&pool->pde.generation, memory_order_acquire);
        if (gen != pde_gen) {
            pde_gen = gen;
            pde_run_chunk(pool, tid);
            continue;
        }

        // 2. DAG / work stealing
        TaskHandle* task = find_task(pool, is_p);
        if (task) { execute_task_handle(task); continue; }

        // 3. fast cores spin a little before sleeping
        if (is_p) {
            for (uint32_t spin = 0; spin < 2500 && !task; spin++) {
                cpu_relax();
                task = pop_prio_range(pool, CORE_TYPE_PCORE, 0);
                if (!task && (spin & 63) == 63 && LD(&pool->pde.generation, memory_order_relaxed) != pde_gen) break;
            }
            if (task) { execute_task_handle(task); continue; }
        }

        // 4. sleep, with every wake condition re-checked after announcing ourselves
        int32_t seq = LD(&slot->seq, memory_order_acquire);
        FADD(&slot->sleepers, 1, memory_order_seq_cst);
        atomic_thread_fence(memory_order_seq_cst);

        task = NULL;
        bool no_need_to_sleep = LD(&pool->shutdown, memory_order_acquire) ||
                                LD(&pool->pde.generation, memory_order_acquire) != pde_gen ||
                                (task = find_task(pool, is_p)) != NULL;
        if (!no_need_to_sleep) sys_futex_wait(&slot->seq, seq);
        FSUB(&slot->sleepers, 1, memory_order_relaxed);

        if (task) execute_task_handle(task);
    }

#if defined(PCCORE_OS_WINDOWS)
    return 0;
#else
    return NULL;
#endif
}

// ------------------------------------------------------------------ lifecycle
Thrd* pool_make(void) { return pool_create_ex(0, 0); }
Thrd* pool_create(size_t thread_count) { return pool_create_ex(thread_count, 0); }

size_t pool_thread_count(const Thrd* pool) { return pool ? pool->thread_count : 0; }
const ThreadInfo* pool_thread_info(const Thrd* pool, size_t i) {
    return (pool && i < pool->thread_count) ? &pool->info[i] : NULL;
}

// fills pool->info[] from the selected CPUs
static void pool_apply_topology(Thrd* pool, const CpuDesc* cpus, size_t count) {
    pool->thread_count = count;
    for (size_t i = 0; i < count; i++) {
        pool->info[i].thread_id = i;
        pool->info[i].cpu_index = cpus[i].cpu_index;
        pool->info[i].core_id = cpus[i].core_id;
        pool->info[i].core_type = cpus[i].type;
        pool->info[i].is_smt_thread = cpus[i].smt;
        pool->info[i].os_tid = 0;
    }
}

Thrd* pool_create_ex(size_t thread_count, unsigned flags) {
    CpuDesc cpus[MAX_DETECT_CPUS];
#ifdef PCCORE_TEST_DETECT                       // test hook: inject a synthetic topology
    size_t n = PCCORE_TEST_DETECT(cpus, MAX_DETECT_CPUS);
#else
    size_t n = detect_cpus(cpus, MAX_DETECT_CPUS);
#endif
    size_t count = topology_select(cpus, n, thread_count, flags);
    if (count == 0) return NULL;

    Thrd* pool = (Thrd*)pc_aligned_alloc(CL, sizeof(Thrd));
    if (!pool) return NULL;
    memset(pool, 0, sizeof(Thrd));              // zero = every arena slot FREE
    pool->flags = flags;
    pool_apply_topology(pool, cpus, count);

    for (int p = 0; p < TASK_PRIO_COUNT; p++) {
        init_mpmc_queue(&pool->p_queue[p]);
        init_mpmc_queue(&pool->e_queue[p]);
    }
    dep_pool_init(pool);

    for (size_t i = 0; i < count; i++) {
        WorkerInit* init = (WorkerInit*)malloc(sizeof(WorkerInit));
        bool ok = (init != NULL);
        if (ok) {
            init->pool = pool;
            init->id = i;
#if defined(PCCORE_OS_WINDOWS)
            pool->threads[i] = CreateThread(NULL, 0, worker_thread_entry, init, 0, NULL);
            ok = (pool->threads[i] != NULL);
#else
            ok = (pthread_create(&pool->threads[i], NULL, worker_thread_entry, init) == 0);
#endif
            if (!ok) free(init);
        }
        if (!ok) {
            pool->thread_count = i;             // only join the threads that really started
            pool_destroy(pool);
            return NULL;
        }
    }
    return pool;
}

void pool_destroy(Thrd* pool) {
    if (!pool) return;

    ST(&pool->shutdown, true, memory_order_seq_cst);
    for (int t = 0; t < 2; t++) {               // unconditional: shutdown is rechecked after sleepers++ so none is missed
        FADD(&pool->wake[t].seq, 1, memory_order_seq_cst);
        sys_futex_wake(&pool->wake[t].seq, INT32_MAX);
    }
    // a PDE caller blocked on busy/pending is the caller's bug; nothing to do for it here

    for (size_t i = 0; i < pool->thread_count; i++) {
#if defined(PCCORE_OS_WINDOWS)
        WaitForSingleObject(pool->threads[i], INFINITE);
        CloseHandle(pool->threads[i]);
#else
        pthread_join(pool->threads[i], NULL);
#endif
    }
    pc_aligned_free(pool);
}

// ------------------------------------------------------------------ tasks
TaskHandle* pool_create_task_ex(Thrd* pool, TaskFunc func, void* arg, TaskPriority prio, CoreType target) {
    TaskHandle* task = arena_alloc_task(pool);  // dependency_count == 1 (submission hold)
    task->func = func;
    task->arg = arg;
    task->priority = prio;
    task->target_core = target;
    return task;
}

bool pool_add_dependency(TaskHandle* parent, TaskHandle* dependent) {
    if (!parent || !dependent) return false;
    DependencyNode* node = dep_node_alloc(parent->pool);
    if (!node) return false;
    node->task = dependent;

    FADD(&dependent->dependency_count, 1, memory_order_relaxed);

    DependencyNode* old_head = LD(&parent->dependents_head, memory_order_relaxed);
    do {
        node->next = old_head;
    } while (!CAS_W(&parent->dependents_head, &old_head, node, memory_order_release, memory_order_relaxed));
    return true;
}

void pool_submit_task(TaskHandle* task, pc_counter_t* counter, _Atomic(void*)* future_out) {
    task->counter = counter;
    task->feature_result = future_out;
    if (counter) FADD(counter, 1, memory_order_relaxed);

    // Release the submission hold. Whoever takes the count 1 -> 0 schedules the task, exactly once.
    if (FSUB(&task->dependency_count, 1, memory_order_acq_rel) == 1) schedule_task(task);
}

void pool_pcore_dag_excute_direct(TaskHandle* root_task, pc_counter_t* counter) {
    if (!root_task) return;
    root_task->counter = counter;
    if (counter) FADD(counter, 1, memory_order_relaxed);
    if (FSUB(&root_task->dependency_count, 1, memory_order_acq_rel) == 1) execute_task_handle(root_task);
}

void pool_submit(Thrd* pool, void (*func)(void*), void* args, pc_counter_t* counter) {
    TaskHandle* task = pool_create_task_ex(pool, NULL, args, TASK_PRIO_NORMAL, CORE_TYPE_PCORE);
    task->simple_func = func;
    pool_submit_task(task, counter, NULL);
}

void pool_wait(pc_counter_t* counter) {
    if (!counter) return;
    int32_t val;
    while ((val = LD(counter, memory_order_acquire)) > 0) sys_futex_wait(counter, val);
}

void pool_wait_active(Thrd* pool, pc_counter_t* counter) {
    if (!pool || !counter) return;
    help_until_zero(pool, counter);
}

void pool_fork_active(TaskHandle* parent_task, TaskFunc sub_func, void** arg_array, size_t subtask_count) {
    if (!parent_task || subtask_count == 0) return;
    Thrd* pool = parent_task->pool;
    ST(&parent_task->active, (int32_t)subtask_count, memory_order_relaxed);

    for (size_t i = 0; i < subtask_count; i++) {
        TaskHandle* sub = pool_create_task_ex(pool, sub_func, arg_array[i], parent_task->priority, CORE_TYPE_PCORE);
        sub->parent = parent_task;
        pool_submit_task(sub, NULL, NULL);
    }
    help_until_zero(pool, &parent_task->active);
}

bool pool_pop_task(Thrd* pool, TaskHandle** out_task) {
    if (!pool || !out_task) return false;
    TaskHandle* t = find_task(pool, true);
    if (!t) return false;
    *out_task = t;
    return true;
}

// ------------------------------------------------------------------ PDE API
void pool_pde_parallel(Thrd* pool, size_t total_element, ParallelFunc func, void* user_data) {
    if (!pool || !func || total_element == 0) return;
    if (g_worker_pool == pool) abort();         // would wait for itself

    const size_t tc = pool->thread_count;
    const size_t chunk = (total_element + tc - 1) / tc;
    const size_t participating = (total_element + chunk - 1) / chunk;   // workers that actually get a range

    // one round at a time (futex wait, no OS mutex)
    for (;;) {
        int32_t expected = 0;
        if (CAS_S(&pool->pde.busy, &expected, 1, memory_order_acq_rel, memory_order_relaxed)) break;
        sys_futex_wait(&pool->pde.busy, 1);
    }

    pool->pde.func = func;
    pool->pde.user_data = user_data;
    pool->pde.total_elements = total_element;
    pool->pde.barrier.total_thread = participating;
    ST(&pool->pde.barrier.in_barrier, (size_t)0, memory_order_relaxed);
    ST(&pool->pde.pending_workers, (int32_t)tc, memory_order_relaxed);
    FADD(&pool->pde.generation, 1, memory_order_release);

    wake_all(pool);

    int32_t v;
    while ((v = LD(&pool->pde.pending_workers, memory_order_acquire)) > 0)
        sys_futex_wait(&pool->pde.pending_workers, v);

    ST(&pool->pde.busy, 0, memory_order_release);
    sys_futex_wake(&pool->pde.busy, 1);
}

// Reusable barrier: futex_val is a generation counter, so a fast thread entering the next
// barrier can't confuse a slow waiter from the previous one.
void pool_pde_barrier(ParallelRange* range) {
    Barrier* b = &range->pool->pde.barrier;

    int32_t gen = LD(&b->futex_val, memory_order_acquire);
    size_t arrival = FADD(&b->in_barrier, 1, memory_order_acq_rel);

    if (arrival == b->total_thread - 1) {
        ST(&b->in_barrier, (size_t)0, memory_order_relaxed);
        FADD(&b->futex_val, 1, memory_order_release);
        sys_futex_wake(&b->futex_val, INT32_MAX);
    } else {
        while (LD(&b->futex_val, memory_order_acquire) == gen) {
            sys_futex_wait(&b->futex_val, gen);
        }
    }
}

// ------------------------------------------------------------------ FFI
FFMContext* ffi_create_context(void* java_in, void* java_out, size_t size) {
    FFMContext* ctx = (FFMContext*)malloc(sizeof(FFMContext));
    if (!ctx) return NULL;

    ctx->java_in_buffer = java_in;
    ctx->java_out_buffer = java_out;
    ctx->data_size = size;

    // NOTE: this rounds UP inside the same buffer, so only data_size - (aligned - raw) bytes are usable from here.
    uintptr_t raw = (uintptr_t)java_in;
    ctx->pcore_aligned_ptr = (void*)((raw + (CL - 1)) & ~(uintptr_t)(CL - 1));
    ctx->flags = 0;
    return ctx;
}

void ffi_bridge_free_context(FFMContext* ctx) { free(ctx); }

bool pool_submit_ffi_dag_pipeline(Thrd* pool, FFMContext* ffi_ctx, TaskFunc pcore_compute_func, pc_counter_t* counter) {
    TaskHandle* prep = pool_create_task_ex(pool, NULL, ffi_ctx, TASK_PRIO_HIGH, CORE_TYPE_ECORE);
    TaskHandle* comp = pool_create_task_ex(pool, pcore_compute_func, ffi_ctx, TASK_PRIO_CRITICAL, CORE_TYPE_PCORE);
    if (!pool_add_dependency(prep, comp)) {     // before prep is submitted
        arena_free_task(prep);
        arena_free_task(comp);
        return false;
    }
    pool_submit_task(comp, counter, NULL);      // either submit order is safe
    pool_submit_task(prep, counter, NULL);
    return true;
}
