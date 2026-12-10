// OCTAVOX round 12 -- steady-state allocation counter (test/bench harness).
// Overrides the global operator new/delete; the suites assert that the
// allocation count does NOT move between two points inside process() after
// warm-up (steady state is allocation-free by design).
//
// R52 (the Bank Kernel): arm() is now THREAD-LOCAL. The reason is the
// process-wide worker pool: once a bank activates, pool workers legally
// allocate (engine prepare at job recycle -- never on the audio thread,
// by design). A process-global armed counter would count those worker
// allocations and the audio-path gate would be un-gateable. The gate's
// LAW is "the AUDIO PATH never allocates" -- so the arm flag lives in
// thread-local storage: the harness arms it on the thread that drives
// process() (the simulated audio thread), and every other thread's
// allocations (pool workers) stay invisible to g_count while the
// always-on process-wide totals (g_total_new/g_total_del) keep recording
// them for the diagnostics. Pre-R52 suites armed on their single drive
// thread: semantics unchanged for them.

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <new>

namespace octavox {
namespace allocs {

std::atomic<long> g_count{0};
// R18-P1: always-on process-wide totals (never armed, never a gate).
// They exist so the --diag trace can prove the per-case allocation state
// stays bounded across the aggregate suite (the armed g_count semantics
// above are unchanged and remain what the cases assert against).
// R52: these totals are ALSO the honest record of the pool workers'
// legal allocations (the thread-local gate below intentionally excludes
// them from g_count).
std::atomic<long> g_total_new{0};
std::atomic<long> g_total_del{0};

// R52: the armed flag is per-thread (see the file header). Every harness
// arms it on ITS drive thread; pool workers never arm theirs.
static thread_local bool t_armed = false;

long count() { return g_count.load(std::memory_order_relaxed); }
void arm(bool on) { t_armed = on; }
void reset() { g_count.store(0, std::memory_order_relaxed); }
long totalNew() { return g_total_new.load(std::memory_order_relaxed); }
long totalDelete() { return g_total_del.load(std::memory_order_relaxed); }

}  // namespace allocs
}  // namespace octavox

void* operator new(std::size_t sz) {
    octavox::allocs::g_total_new.fetch_add(1, std::memory_order_relaxed);
    if (octavox::allocs::t_armed)
        octavox::allocs::g_count.fetch_add(1, std::memory_order_relaxed);
    void* p = std::malloc(sz);
    if (!p) throw std::bad_alloc();
    return p;
}

void operator delete(void* p) noexcept {
    octavox::allocs::g_total_del.fetch_add(1, std::memory_order_relaxed);
    std::free(p);
}
void operator delete(void* p, std::size_t) noexcept {
    octavox::allocs::g_total_del.fetch_add(1, std::memory_order_relaxed);
    std::free(p);
}
void* operator new[](std::size_t sz) { return operator new(sz); }
void operator delete[](void* p) noexcept {
    octavox::allocs::g_total_del.fetch_add(1, std::memory_order_relaxed);
    std::free(p);
}
void operator delete[](void* p, std::size_t) noexcept {
    octavox::allocs::g_total_del.fetch_add(1, std::memory_order_relaxed);
    std::free(p);
}
