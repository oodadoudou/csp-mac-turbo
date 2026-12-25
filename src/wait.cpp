#include "wait.h"

#include <mach/mach_time.h>
#include <pthread.h>
#include <unistd.h>

#include "csp_layout.h"
#include "pool.h"

namespace turbo {
namespace {

using csp::at;
constexpr double kNudgeUs = 50;    // how long a worker may take to start before it is called again
constexpr double kPatientUs = 4000;  // a nap can last longer than a whole stamp takes
constexpr useconds_t kNapUs = 20;

struct Worker {
    void* raw;
    // The worker holds this mutex from the moment it wakes up until it sleeps again.
    pthread_mutex_t* mutex() const { return &at<pthread_mutex_t>(raw, 0xc8); }
    void* signal() const { return static_cast<char*>(raw) + 0x108; }
    bool busy() const {
        return __atomic_load_n(&at<int>(raw, 0x178), __ATOMIC_ACQUIRE) || __atomic_load_n(&at<int>(raw, 0x17c), __ATOMIC_ACQUIRE);
    }
    void call() const { csp::function<void (*)(void*)>(address::callWorker)(signal()); }
    // Work that is waiting while the worker is asleep means that it missed the first call.
    void callIfAsleep() const {
        if (pthread_mutex_trylock(mutex())) return;
        pthread_mutex_unlock(mutex());
        if (busy()) call();
    }
    void settle() const {
        pthread_mutex_lock(mutex());
        pthread_mutex_unlock(mutex());
    }
};

uint64_t ticks(double us) {
    static const double perUs = [] {
        mach_timebase_info_data_t t;
        mach_timebase_info(&t);
        return 1e3 * t.denom / t.numer;
    }();
    return uint64_t(us * perUs);
}

}  // namespace

void waitForWorker(void* raw) {
    const Worker worker{raw};
    uint64_t called = mach_absolute_time(), useful = called;
    while (worker.busy()) {
        const bool helped = helpOnce();
        const uint64_t now = mach_absolute_time();
        if (helped) useful = now;
        if (now - called > ticks(kNudgeUs)) {
            worker.callIfAsleep();
            called = now;
        }
        if (now - useful > ticks(kPatientUs)) usleep(kNapUs);
        else if (!helped) relax();
    }
    worker.settle();
}

}  // namespace turbo
