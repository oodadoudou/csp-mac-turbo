#include "pool.h"

#include <mach/mach_time.h>
#include <pthread.h>
#include <sys/sysctl.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <system_error>
#include <thread>

#include "log.h"

namespace turbo {
namespace {

constexpr int kCallers = 4;        // CSP uses two; one more caller than this works alone
constexpr double kSpinMs = 0.5;       // bridges the gap between two stamps; waking a thread costs more than a band of pixels

struct Job {
    void (*task)(void*, int);
    void* context;
    int count;
    bool fromMain;  // CSP's workers are probably idle, so their cores are free
    std::atomic<int> next{0}, done{0};

    // `longest` receives the time of the longest part done here.
    int work(uint64_t* longest = nullptr) noexcept {  // unwinding would pull the job from under the helpers
        int finished = 0;
        uint64_t began = longest ? mach_absolute_time() : 0;
        for (int i; (i = next.fetch_add(1)) < count; ++finished) {
            task(context, i);
            done.fetch_add(1);
            if (!longest) continue;
            const uint64_t now = mach_absolute_time();
            *longest = std::max(*longest, now - began);
            began = now;
        }
        return finished;
    }
};

// A helper announces itself before it reads `job`, so the owner knows when nobody can still be looking at it.
struct alignas(128) Slot {
    std::atomic<Job*> job{nullptr};
    std::atomic<int> visitors{0};
};

uint64_t ticks(double ms) {
    mach_timebase_info_data_t t;
    mach_timebase_info(&t);
    return uint64_t(ms * 1e6 * t.denom / t.numer);
}

// When other programs need the cores, macOS may suspend a helper in the middle of its part, and everybody waits for it.
// Such waits are longer than any part takes; fewer helpers then take part until it goes well again.
class Crew {
public:
    explicit Crew(int size) : size_(size), active_(size), slack_(ticks(kSlackMs)) {}
    // Those who are not needed sleep, instead of looking for work on cores that others want.
    void join(int helper) {
        for (int now; helper >= (now = active_.load());) active_.wait(now);
    }

    void report(uint64_t waited, uint64_t longestPart) {
        const int now = active_.load(std::memory_order_relaxed);
        if (waited > slack_ + 2 * longestPart) {
            good_.store(0, std::memory_order_relaxed);
            patience_.store(std::min(patience_.load(std::memory_order_relaxed) * 2, kLongestPatience), std::memory_order_relaxed);
            active_.store(now / 2);
        } else if (good_.fetch_add(1, std::memory_order_relaxed) + 1 >= patience_.load(std::memory_order_relaxed)) {
            good_.store(0, std::memory_order_relaxed);
            if (now == size_) return patience_.store(kPatience, std::memory_order_relaxed);
            active_.store(now + 1);
            active_.notify_all();
        }
    }

private:
    static constexpr double kSlackMs = 1;
    static constexpr int kPatience = 4, kLongestPatience = 64;  // jobs that go well before one more helper joins
    const int size_;
    std::atomic<int> active_, good_{0}, patience_{kPatience};
    const uint64_t slack_;
};

constexpr int kCspWorkers = 2;

int fastCores() {
    int fast = 0;
    size_t size = sizeof fast;
    return sysctlbyname("hw.perflevel0.logicalcpu", &fast, &size, nullptr, 0) ? 0 : fast;
}

// Everybody working on a stroke gets the same priority; otherwise waiting helpers push CSP's own workers off their cores.
void raisePriority() {
    thread_local const int result = pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
    (void)result;
}

class Pool {
public:
    Pool() : ticks_(ticks(kSpinMs)), crew_(std::max(fastCores() - 1, 0)) {
        const int fast = fastCores();
        for (int i = 0; fast >= 4 && i < fast - 1; ++i) {
            const bool standIn = i >= fast - 1 - kCspWorkers;
            try {
                std::thread([this, i, standIn] { loop(i, standIn); }).detach();
                ++helpers_;
            } catch (const std::system_error& e) {
                logf("only %d helper threads: %s", helpers_, e.what());
                break;
            }
        }
    }

    void run(Job& job) {
        Slot* slot = helpers_ ? publish(job) : nullptr;
        if (slot) {
            wake(helpersIdle_);
            if (job.fromMain) wake(standInsIdle_);
        }
        uint64_t longest = 0;
        const int mine = job.work(&longest);
        if (!slot) return;
        const uint64_t finished = mach_absolute_time();
        while (job.done.load() < job.count) relax();
        slot->job.store(nullptr);
        while (slot->visitors.load()) relax();
        if (mine) crew_.report(mach_absolute_time() - finished, longest);
    }

    // Stand-ins take the place of CSP's workers, so they leave alone what those workers have started.
    bool help(bool standIn = false) {
        bool any = false;
        for (Slot& slot : slots_) {
            if (!slot.job.load()) continue;
            slot.visitors.fetch_add(1);
            if (Job* job = slot.job.load(); job && (job->fromMain || !standIn)) any |= job->work() > 0;
            slot.visitors.fetch_sub(1);
        }
        return any;
    }

private:
    Slot* publish(Job& job) {
        for (Slot& slot : slots_) {
            Job* empty = nullptr;
            if (!slot.visitors.load() && slot.job.compare_exchange_strong(empty, &job)) return &slot;
        }
        return nullptr;
    }

    struct Idle {
        std::atomic<uint32_t> epoch{0};
        std::atomic<int> sleeping{0};
    };

    static void wake(Idle& idle) {
        idle.epoch.fetch_add(1);
        if (idle.sleeping.load()) idle.epoch.notify_all();
    }

    [[noreturn]] void loop(int helper, bool standIn) {
        pthread_setname_np("CSPMacTurbo");
        raisePriority();
        Idle& idle = standIn ? standInsIdle_ : helpersIdle_;
        for (uint64_t last = mach_absolute_time();;) {
            crew_.join(helper);
            const uint32_t seen = idle.epoch.load();
            if (help(standIn)) {
                last = mach_absolute_time();
            } else if (mach_absolute_time() - last < ticks_) {
                relax();
            } else {
                idle.sleeping.fetch_add(1);
                idle.epoch.wait(seen);
                idle.sleeping.fetch_sub(1);
                last = mach_absolute_time();
            }
        }
    }

    Slot slots_[kCallers];
    Idle helpersIdle_, standInsIdle_;
    uint64_t ticks_;
    Crew crew_;
    int helpers_ = 0;
};

// Never destroyed: helper threads outlive every static destructor.
Pool& pool() {
    static Pool* shared = new Pool;
    return *shared;
}

}  // namespace

void forkJoin(int count, void (*task)(void*, int), void* context) {
    raisePriority();
    Job job{task, context, count, pthread_main_np() != 0};
    pool().run(job);
}

bool helpOnce() { return pool().help(); }

}  // namespace turbo
