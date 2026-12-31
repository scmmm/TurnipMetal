// SPDX-License-Identifier: BSD-2-Clause-Patent
// Cross-queue job reclamation: a stalled queue neither leaks finished queues nor stalls reuse of newer allocations,
// while older allocations (and resources handed across event signals) stay protected until the stalled queue finishes.
#include "../backend/job_tracker.h"

#include <cstdio>
#include <deque>

namespace {

struct FakeQueue {
    unsigned unfinished = 0;
    bool closed = false;
    uint64_t completed = 0;
    int dropped = 0;
};

int failures;
void expect(const char *what, bool right) {
    if (right) return;
    failures++;
    fprintf(stderr, "%s: no\n", what);
}

auto completedOf(const FakeQueue *q) { return q->completed; }
void dropQueue(FakeQueue *q) { q->dropped++; }

void finishedQueueDropsBehindStalledFront() {
    JobTracker<FakeQueue> tracker;
    FakeQueue slow, fast;

    tracker.add(&slow, 1);                             // serial 1, stays pending
    tracker.add(&fast, 1);                             // serial 2
    fast.closed = true;
    fast.completed = 1;

    const std::vector<uint64_t> pending = tracker.sweep(false, completedOf, dropQueue);
    expect("only slow serial remains pending", pending.size() == 1 && pending[0] == 1);
    expect("closed fast queue drops immediately", fast.unfinished == 0 && fast.dropped == 1);
    expect("slow queue stays alive", slow.unfinished == 1 && slow.dropped == 0);

    slow.closed = true;
    slow.completed = 1;
    const std::vector<uint64_t> empty = tracker.sweep(false, completedOf, dropQueue);
    expect("slow queue drops once complete", empty.empty() && slow.unfinished == 0 && slow.dropped == 1);
}

void closedQueueWaitsForAllOwnJobs() {
    JobTracker<FakeQueue> tracker;
    FakeQueue q;
    tracker.add(&q, 1);
    tracker.add(&q, 2);
    q.closed = true;

    q.completed = 1;
    const std::vector<uint64_t> half = tracker.sweep(false, completedOf, dropQueue);
    expect("first job swept, second stays pending", half.size() == 1 && half[0] == 2);
    expect("closed queue does not drop while second job runs", q.unfinished == 1 && q.dropped == 0);

    q.completed = 2;
    const std::vector<uint64_t> empty = tracker.sweep(false, completedOf, dropQueue);
    expect("closed queue drops once all own jobs finish", empty.empty() && q.unfinished == 0 && q.dropped == 1);
}

void causalIntervalSeparatesOldAndNewAllocations() {
    JobTracker<FakeQueue> tracker;
    FakeQueue slow, fast;

    // Resource A allocated before slow job #1, freed after fast job #2.
    const uint64_t aSince = tracker.newest();          // 0
    tracker.add(&slow, 1);                             // serial 1 (stalled)

    // Resource B allocated after slow job #1, used by fast job #2, then freed.
    const uint64_t bSince = tracker.newest();          // 1
    tracker.add(&fast, 1);                             // serial 2
    const uint64_t aUntil = tracker.newest();          // 2
    const uint64_t bUntil = tracker.newest();          // 2

    // Resource C allocated and freed with no submissions in between.
    const uint64_t cSince = tracker.newest();          // 2
    const uint64_t cUntil = tracker.newest();          // 2

    // Before fast finishes, neither A nor B may be reclaimed, while C has no intervening submission.
    const std::vector<uint64_t> bothPending = tracker.sweep(false, completedOf, dropQueue);
    expect("A waits while slow and fast run", !JobTracker<FakeQueue>::done(bothPending, aSince, aUntil));
    expect("B waits while fast runs", !JobTracker<FakeQueue>::done(bothPending, bSince, bUntil));
    expect("C with zero intervening jobs reclaims at once", JobTracker<FakeQueue>::done(bothPending, cSince, cUntil));

    // Once fast finishes (slow still pending): B is safe to reclaim, A must remain protected.
    fast.completed = 1;
    const std::vector<uint64_t> slowOnly = tracker.sweep(false, completedOf, dropQueue);
    expect("A stays protected against slow job #1", !JobTracker<FakeQueue>::done(slowOnly, aSince, aUntil));
    expect("B reclaims despite stalled slow job #1", JobTracker<FakeQueue>::done(slowOnly, bSince, bUntil));

    // Once slow finishes: A reclaims too.
    slow.completed = 1;
    const std::vector<uint64_t> none = tracker.sweep(false, completedOf, dropQueue);
    expect("A reclaims once slow job #1 finishes", JobTracker<FakeQueue>::done(none, aSince, aUntil));
}

void intervalBoundaryEndpoints() {
    const uint64_t pending[] = {1, 5};
    expect("left-open: serial == since is ignored", JobTracker<FakeQueue>::done(pending, 1, 4));
    expect("right-closed: serial == until blocks", !JobTracker<FakeQueue>::done(pending, 1, 5));
    expect("straddling pending serial blocks", !JobTracker<FakeQueue>::done(pending, 0, 1));
    expect("gap between pending serials is done", JobTracker<FakeQueue>::done(pending, 2, 4));
    expect("inverted interval since > until is done", JobTracker<FakeQueue>::done(pending, 5, 2));
}

void eventSignalProtectsLaterAllocationFromWaitingJob() {
    JobTracker<FakeQueue> tracker;
    FakeQueue slow, signaller;

    tracker.add(&slow, 1);                             // serial 1 (waiting on event)
    const uint64_t cpuAllocSince = tracker.newest();   // 1
    // CPU signal may unblock slow and hand it cpuAlloc.
    tracker.touch();                                   // advances slow to serial 2
    const uint64_t cpuAllocUntil = tracker.newest();   // 2
    const std::vector<uint64_t> afterCpuSignal = tracker.sweep(false, completedOf, dropQueue);
    expect("CPU signal advances waiting job serial", afterCpuSignal.size() == 1 && afterCpuSignal[0] == 2);
    expect("resource freed after CPU signal stays protected",
           !JobTracker<FakeQueue>::done(afterCpuSignal, cpuAllocSince, cpuAllocUntil));

    // GPU signal submission similarly advances waiting job serials.
    const uint64_t gpuAllocSince = tracker.newest();   // 2
    tracker.add(&signaller, 1, true);                  // serial 3; advances slow to 3 as well
    const uint64_t gpuAllocUntil = tracker.newest();   // 3
    signaller.completed = 1;
    const std::vector<uint64_t> afterGpuSignal = tracker.sweep(false, completedOf, dropQueue);
    expect("slow stays at serial 3 after signaller finishes", afterGpuSignal.size() == 1 && afterGpuSignal[0] == 3);
    expect("resource freed after GPU signal stays protected",
           !JobTracker<FakeQueue>::done(afterGpuSignal, gpuAllocSince, gpuAllocUntil));

    slow.completed = 1;
    const std::vector<uint64_t> drained = tracker.sweep(false, completedOf, dropQueue);
    expect("both resources reclaim once slow finishes",
           JobTracker<FakeQueue>::done(drained, cpuAllocSince, cpuAllocUntil) &&
           JobTracker<FakeQueue>::done(drained, gpuAllocSince, gpuAllocUntil));
}

void outOfOrderFreedListDoesNotHeadOfLineBlock() {
    JobTracker<FakeQueue> tracker;
    FakeQueue slow, fast;
    struct Freed { uint64_t since, until; int id; };
    std::deque<Freed> freed;

    const uint64_t oldSince = tracker.newest();
    tracker.add(&slow, 1);                             // serial 1 (stalled)
    freed.push_back({oldSince, tracker.newest(), 100});

    for (int i = 1; i <= 16; i++) {
        const uint64_t since = tracker.newest();
        tracker.add(&fast, uint64_t(i));
        freed.push_back({since, tracker.newest(), i});
    }
    fast.completed = 16;

    const std::vector<uint64_t> pending = tracker.sweep(false, completedOf, dropQueue);
    int reclaimed = 0;
    std::erase_if(freed, [&](const Freed &entry) {
        if (!JobTracker<FakeQueue>::done(pending, entry.since, entry.until)) return false;
        reclaimed++;
        return true;
    });
    expect("all 16 newer entries reclaim behind blocked head", reclaimed == 16);
    expect("blocked old head remains protected", freed.size() == 1 && freed.front().id == 100);
}

void lostDeviceDrainsEverything() {
    JobTracker<FakeQueue> tracker;
    FakeQueue slow;
    slow.closed = true;
    tracker.add(&slow, 1);
    const std::vector<uint64_t> pending = tracker.sweep(true, completedOf, dropQueue);
    expect("lost device drains pending and drops closed queue", pending.empty() && slow.unfinished == 0 && slow.dropped == 1);
}

}  // namespace

int main() {
    finishedQueueDropsBehindStalledFront();
    closedQueueWaitsForAllOwnJobs();
    causalIntervalSeparatesOldAndNewAllocations();
    intervalBoundaryEndpoints();
    eventSignalProtectsLaterAllocationFromWaitingJob();
    outOfOrderFreedListDoesNotHeadOfLineBlock();
    lostDeviceDrainsEverything();
    return failures != 0;
}
