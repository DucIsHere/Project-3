//
// Created by BaoZhuang in 31/10/2026
//
//
// ThreadPool.h - lock-free thread pool (no mutex, no condition variable)
//
// * Include this header FIRST in every .c file (it defines _GNU_SOURCE on Linux).
// * Windows: link with synchronization (MinGW: -lsynchronization, CMake: target_link_libraries(x synchronization)).
// * Topology (P/E cores, SMT) is detected at runtime; nothing here assumes a particular CPU.
//
#pragma once

#if defined(__linux__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif

#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdalign.h>

#if defined(_WIN32) || defined(_WIN64)
#define PCCORE_OS_WINDOWS
#define WIN32_LEAN_AND_MEAN
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#include <windows.h>
#if defined(_MSC_VER)
#pragma comment(lib, "synchronization.lib")
#endif
#elif defined(__linux__)
#define PCCORE_OS_LINUX
#include <sched.h>
#include <pthread.h>
#include <unistd.h>
#include <sys/syscall.h>
#include <linux/futex.h>
#else
#error "Platform not supported."
#endif

#if defined(__x86_64__) || defined(__i386__) || defined(_M_X64) || defined(_M_IX86)
#include <immintrin.h>
#endif

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00  // Định nghĩa mục tiêu là Windows 10 / 11 (0x0A00)
#endif

#ifndef WINVER
#define WINVER 0x0A00
#endif

#if defined(__GNUC__) || defined(__clang__)
#define INLINE inline __attribute__((always_inline))
#elif defined(_MSC_VER)
#define INLINE inline __forceinline
#else
#define INLINE inline
#endif

#define CL 64                                   // cache line
#define TQ_CAPACITY 8192                        // slots per MPMC queue (power of two)
#define ARENA_CAPACITY TQ_CAPACITY              // max live tasks. Must be <= TQ_CAPACITY so a queue can never overflow
#define DEP_NODE_CAPACITY (TQ_CAPACITY * 2)     // max live dependency edges
#define MAX_POOL_THREADS 64                     // upper bound only; the real count is detected at runtime

#define POOL_FLAG_NO_SMT      1u                // do not use SMT sibling threads
#define POOL_FLAG_NO_AFFINITY 2u                // do not pin workers to CPUs

// GCC's <stdatomic.h> accepts plain pointers, clang's needs the _Atomic pointer.
// This keeps both (and clangd parsing GCC headers) happy.
#if defined(__clang__) && defined(__CLANG_STDATOMIC_H)
#define ATOMIC_PTR(p) (p)
#else
#define ATOMIC_PTR(p) ((__typeof__((void)0, *(p))*)(p))
#endif

#define INI(p, mo)             atomic_init(ATOMIC_PTR(p), mo)
#define LD(p, mo)              atomic_load_explicit(ATOMIC_PTR(p), mo)
#define ST(p, v, mo)           atomic_store_explicit(ATOMIC_PTR(p), v, mo)
#define FADD(p, v, mo)         atomic_fetch_add_explicit(ATOMIC_PTR(p), v, mo)
#define FSUB(p, v, mo)         atomic_fetch_sub_explicit(ATOMIC_PTR(p), v, mo)
#define XCHG(p, v, mo)         atomic_exchange_explicit(ATOMIC_PTR(p), v, mo)
#define CAS_W(p, e, d, s, f)   atomic_compare_exchange_weak_explicit(ATOMIC_PTR(p), e, d, s, f)
#define CAS_S(p, e, d, s, f)   atomic_compare_exchange_strong_explicit(ATOMIC_PTR(p), e, d, s, f)

#if defined(PCCORE_OS_WINDOWS)
typedef HANDLE native_thread_t;
typedef DWORD native_thread_id_t;
#elif defined(PCCORE_OS_LINUX)
typedef pthread_t native_thread_t;
typedef pid_t native_thread_id_t;
#endif

typedef _Atomic(int32_t) pc_counter_t;          // wait counter, also the futex word

typedef struct Thrd Thrd;
typedef struct TaskHandle TaskHandle;
typedef struct DependencyNode DependencyNode;
typedef struct FFMContext FFMContext;
typedef struct ParallelRange ParallelRange;
typedef struct QueueCell QueueCell;
typedef struct MPMCQueue MPMCQueue;
typedef struct Barrier Barrier;
typedef struct MemoryArena MemoryArena;
typedef struct WakeSlot WakeSlot;
typedef struct pde pde;
typedef void (*ParallelFunc)(ParallelRange* range);
typedef void* (*TaskFunc)(TaskHandle* self, void* arg);

// PCORE = the fastest core class on this machine (on a homogeneous CPU such as Ryzen: every core).
// ECORE = any slower class. The value doubles as an index (0/1).
typedef enum { CORE_TYPE_PCORE = 0, CORE_TYPE_ECORE = 1 } CoreType;

typedef enum {
    TASK_PRIO_CRITICAL = 0,
    TASK_PRIO_HIGH = 1,
    TASK_PRIO_NORMAL = 2,
    TASK_PRIO_LOW = 3,
    TASK_PRIO_COUNT = 4
} TaskPriority;

typedef enum {
    TASK_STATE_FREE = 0,
    TASK_STATE_WAITING_DEP,
    TASK_STATE_READY,
    TASK_STATE_EXECUTING,
    TASK_STATE_FINISHED
} TaskState;

typedef struct {
    size_t thread_id;
    size_t cpu_index;           // OS logical CPU (Windows: group * 64 + bit)
    size_t core_id;             // physical core id, SMT siblings share it
    CoreType core_type;
    bool is_smt_thread;
    native_thread_id_t os_tid;
} ThreadInfo;

struct DependencyNode {
    TaskHandle* task;
    DependencyNode* next;               // dependents list
    _Atomic(uint32_t) free_next;        // node free list (only meaningful while free)
};

struct TaskHandle {
    // line 0
    alignas(CL) _Atomic(int32_t) dependency_count;      // starts at 1 = "submission hold"
    // line 1
    alignas(CL) _Atomic(DependencyNode*) dependents_head;
    TaskFunc func;
    void* arg;
    pc_counter_t* counter;                              // optional wait counter, set by pool_submit_task
    _Atomic(void*)* feature_result;                     // optional slot receiving func's return value
    TaskHandle* parent;
    _Atomic(int32_t) active;                            // live children (pool_fork_active)
    Thrd* pool;
    // line 2
    _Atomic(TaskState) state;
    TaskPriority priority;
    CoreType target_core;
    void (*simple_func)(void*);                         // pool_submit fast path (no allocation)
} __attribute__((aligned(CL)));

struct QueueCell {
    _Atomic(size_t) sequence;
    TaskHandle* task;
};

struct MPMCQueue {
    alignas(CL) _Atomic(size_t) head;
    alignas(CL) _Atomic(size_t) tail;
    alignas(CL) QueueCell ring[TQ_CAPACITY];
};

struct FFMContext {
    void* java_in_buffer;
    void* java_out_buffer;
    void* pcore_aligned_ptr;
    size_t data_size;
    uint32_t flags;
};

struct Barrier {
    _Atomic(int32_t) futex_val;         // generation counter, also the futex word
    _Atomic(size_t) in_barrier;
    size_t total_thread;
};

struct ParallelRange {
    size_t start_idx;
    size_t end_idx;
    size_t thread_id;
    void* user_data;
    Thrd* pool;
};

struct MemoryArena {
    alignas(CL) _Atomic(size_t) arena_idx;
    alignas(CL) _Atomic(uint64_t) dep_free_head;        // tagged index (ABA safe) of the dependency node free list
    alignas(CL) TaskHandle pool_arena[ARENA_CAPACITY];
    DependencyNode dep_nodes[DEP_NODE_CAPACITY];
};

struct pde {
    ParallelFunc func;
    void* user_data;
    size_t total_elements;
    alignas(CL) pc_counter_t pending_workers;
    alignas(CL) _Atomic(uint32_t) generation;
    Barrier barrier;
    alignas(CL) _Atomic(int32_t) busy;                  // one PDE round at a time
};

// One per core type: sleeping workers wait on `seq`
struct WakeSlot {
    alignas(CL) _Atomic(int32_t) seq;
    alignas(CL) _Atomic(int32_t) sleepers;
};

struct Thrd {
    native_thread_t threads[MAX_POOL_THREADS];
    ThreadInfo info[MAX_POOL_THREADS];
    size_t thread_count;
    unsigned flags;

    alignas(CL) _Atomic(bool) shutdown;
    WakeSlot wake[2];                                   // [CORE_TYPE_PCORE], [CORE_TYPE_ECORE]

    MPMCQueue p_queue[TASK_PRIO_COUNT];
    MPMCQueue e_queue[TASK_PRIO_COUNT];

    MemoryArena memory_arena;
    pde pde;
};

// ---------------------------------------------------------------- primitives
static INLINE void cpu_relax(void) {
#if defined(__x86_64__) || defined(__i386__) || defined(_M_X64) || defined(_M_IX86)
    _mm_pause();
#elif defined(__aarch64__) || defined(__arm__)
    __asm__ __volatile__("yield" ::: "memory");
#else
    atomic_signal_fence(memory_order_seq_cst);
#endif
}

static INLINE void sys_futex_wait(pc_counter_t* addr, int32_t val) {
#if defined(PCCORE_OS_LINUX)
    syscall(SYS_futex, (int32_t*)addr, FUTEX_WAIT_PRIVATE, val, NULL, NULL, 0);
#elif defined(PCCORE_OS_WINDOWS)
    int32_t expected = val;
    WaitOnAddress((volatile void*)addr, &expected, sizeof(int32_t), INFINITE);
#endif
}

static INLINE void sys_futex_wake(pc_counter_t* addr, int32_t count) {
#if defined(PCCORE_OS_LINUX)
    syscall(SYS_futex, (int32_t*)addr, FUTEX_WAKE_PRIVATE, count, NULL, NULL, 0);
#elif defined(PCCORE_OS_WINDOWS)
    if (count == 1) WakeByAddressSingle((void*)addr);
    else            WakeByAddressAll((void*)addr);
#endif
}

// ---------------------------------------------------------------- API
// thread_count == 0 -> one worker per usable logical CPU. Never more than the CPUs available to the process.
[[nodiscard]] Thrd* pool_create(size_t thread_count);
[[nodiscard]] Thrd* pool_create_ex(size_t thread_count, unsigned flags);
[[nodiscard]] Thrd* pool_make(void);
void pool_destroy(Thrd* pool);          // drops tasks still queued; wait for your counters first
size_t pool_thread_count(const Thrd* pool);
const ThreadInfo* pool_thread_info(const Thrd* pool, size_t index);

void pool_bind_thread_affinity(size_t cpu_index);

void pool_submit(Thrd* pool, void (*func)(void*), void* args, pc_counter_t* counter);
void pool_wait(pc_counter_t* counter);                       // sleeps (futex)
void pool_wait_active(Thrd* pool, pc_counter_t* counter);    // helps run tasks while waiting

// Contract: pool_add_dependency(parent, dep) must be called BEFORE `parent` is submitted.
// Returns false when the dependency node pool is exhausted.
[[nodiscard]] TaskHandle* pool_create_task_ex(Thrd* pool, TaskFunc func, void* arg, TaskPriority prio, CoreType target);
bool pool_add_dependency(TaskHandle* parent, TaskHandle* dependent);
void pool_submit_task(TaskHandle* task, pc_counter_t* counter, _Atomic(void*)* future_out);

void pool_fork_active(TaskHandle* parent_task, TaskFunc sub_func, void** arg_array, size_t subtask_count);

// Like pool_submit_task, but if the task is already runnable it runs on the calling thread.
void pool_pcore_dag_excute_direct(TaskHandle* root_task, pc_counter_t* counter);

[[nodiscard]] FFMContext* ffi_create_context(void* java_in, void* java_out, size_t size);
void ffi_bridge_free_context(FFMContext* ctx);
bool pool_submit_ffi_dag_pipeline(Thrd* pool, FFMContext* ffi_ctx, TaskFunc pcore_compute_func, pc_counter_t* counter);

// Must NOT be called from a worker thread. Concurrent callers are serialised (futex wait, no OS mutex).
void pool_pde_parallel(Thrd* pool, size_t total_element, ParallelFunc func, void* user_data);
void pool_pde_barrier(ParallelRange* range);

bool pool_pop_task(Thrd* pool, TaskHandle** out_task);
