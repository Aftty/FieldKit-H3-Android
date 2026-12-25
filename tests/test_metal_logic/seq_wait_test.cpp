// metal_runtime_seq_wait.hpp: threads that wait for the end of numbered submissions are woken for theirs, always, and not for
// each of the others.
#include "../../runtime/graphics/metal/metal_runtime_seq_wait.hpp"

#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <mutex>
#include <thread>
#include <vector>

using namespace machlator::gfx::metal::seq_wait;

static int g_failed = 0;
static void check(bool ok, const char* what) {
    if (!ok) ++g_failed;
    std::printf("%s: %s\n", ok ? "ok" : "FAILED", what);
}

int main() {
    {
        std::atomic<uint64_t> at{0};
        uint64_t wanted = kNobody;
        check(!reached(at, wanted, 1), "nobody waits: no signal");
        check(there(at, wanted, 1) && wanted == kNobody, "a number that is there is not waited for");
        check(!there(at, wanted, 9) && !there(at, wanted, 5) && wanted == 5, "the lowest number is on record");
        check(!reached(at, wanted, 4) && reached(at, wanted, 6) && wanted == kNobody, "a signal once it is reached or passed");
        check(there(at, wanted, 5) && !there(at, wanted, 9) && wanted == 9, "who waits for a later one says so again");
        check(reached(at, wanted, 9), "and is woken for it");
    }
    // Several waiters on numbers of their own, as the present thread and -waitUntilCompleted are; none may time out.
    std::mutex mtx;
    std::condition_variable cv;
    std::atomic<uint64_t> at{0};
    uint64_t wanted = kNobody;
    constexpr uint64_t kLast = 40000;
    std::atomic<int> late{0};
    std::atomic<uint64_t> looks{0};
    uint64_t signals = 0;
    std::vector<std::thread> threads;
    for (uint64_t step : {uint64_t{5}, uint64_t{7}, uint64_t{11}, uint64_t{20}}) {
        threads.emplace_back([&, step] {
            for (uint64_t seq = step; seq <= kLast; seq += step) {
                std::unique_lock lock(mtx);
                if (!cv.wait_for(lock, std::chrono::seconds(20), [&] { looks.fetch_add(1); return there(at, wanted, seq); })) late.fetch_add(1);
            }
        });
    }
    for (uint64_t seq = 1; seq <= kLast; ++seq) {
        bool wake = false;
        {
            std::lock_guard lock(mtx);
            wake = reached(at, wanted, seq);
        }
        if (wake) cv.notify_all(), ++signals;
        if (seq % 64 == 0) std::this_thread::yield();
    }
    for (auto& t : threads) t.join();
    check(late.load() == 0, "no wait ran out of time");
    check(signals < kLast, "fewer signals than submissions");
    std::printf("%llu submissions, %llu signals, %llu looks\n", static_cast<unsigned long long>(kLast),
                static_cast<unsigned long long>(signals), static_cast<unsigned long long>(looks.load()));
    return g_failed ? 1 : 0;
}
