#pragma once

#include "vsync_pacer.hpp"
#if defined(__linux__)
#include <sys/timerfd.h>
#include <unistd.h>
#endif

namespace machlator::frameworks::vsync {

// An optional one-shot alarm for the drawable limiter. A blocking read avoids a
// spin tail and keeps the thread's scheduling policy and timer slack unchanged.
class DeadlineTimer {
public:
    DeadlineTimer() = default;
    DeadlineTimer(const DeadlineTimer&) = delete;
    DeadlineTimer& operator=(const DeadlineTimer&) = delete;
    ~DeadlineTimer() {
#if defined(__linux__)
        if (fd_ >= 0) close(fd_);
#endif
    }

    bool wait(int64_t target_ns) {
#if defined(__linux__)
        if (fd_ < 0) return false;
        itimerspec alarm{};
        alarm.it_value.tv_sec = static_cast<time_t>(target_ns / 1'000'000'000);
        alarm.it_value.tv_nsec = static_cast<long>(target_ns % 1'000'000'000);
        if (timerfd_settime(fd_, TFD_TIMER_ABSTIME, &alarm, nullptr) == 0) {
            uint64_t count = 0;
            ssize_t n;
            do {
                n = read(fd_, &count, sizeof(count));
            } while (n < 0 && errno == EINTR);
            if (n == sizeof(count) && count > 0) return true;
        }
        // A failing backend stays disabled for this thread.
        close(fd_);
        fd_ = -1;
#else
        (void)target_ns;
#endif
        return false;
    }

private:
#if defined(__linux__)
    int fd_ = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC);
#endif
};

enum class LimitWait { skipped, standard, timer, fallback };

template <typename Timer, typename Sleep>
inline LimitWait wait_for_limit(int64_t now_ns, int64_t target_ns, bool trial, Timer timer, Sleep sleep) {
    if (now_ns >= target_ns) return LimitWait::skipped;
    if (trial && timer(target_ns)) return LimitWait::timer;
    // Keep exactly the original deadline even if arming or reading the timer failed.
    sleep_to_slot(now_ns, target_ns, sleep);
    return trial ? LimitWait::fallback : LimitWait::standard;
}

}  // namespace machlator::frameworks::vsync
