// SPDX-License-Identifier: BSD-2-Clause-Patent
// Tracks in-flight submissions across queues by monotonic serial so a stalled queue neither leaks finished queues nor stalls
// reclamation of resources allocated after it was submitted. tests/job_tracker.cpp tests this header with fake queues.
#pragma once
#include <algorithm>
#include <atomic>
#include <deque>
#include <mutex>
#include <span>
#include <stdint.h>
#include <vector>

template <typename Queue> class JobTracker {
public:
    uint64_t newest() const { return _added.load(std::memory_order_acquire); }

    // Records a new in-flight job. When signalsEvent is true, an event signalled by this submission may unblock an older
    // waiting job and hand it resources allocated since that older job was submitted, so advance all in-flight serials.
    void add(Queue *queue, uint64_t value, bool signalsEvent = false) {
        std::lock_guard lock(_mutex);
        const uint64_t serial = _nextSerial + 1;
        if (signalsEvent)
            for (Job &job : _unfinished) job.serial = serial;
        _unfinished.push_back({queue, value, serial});
        queue->unfinished++;
        _nextSerial = serial;
        _added.store(serial, std::memory_order_release);
    }

    // Called before a CPU event signal that may unblock an already-submitted waiting job and hand it newly allocated resources.
    void touch() {
        std::lock_guard lock(_mutex);
        if (_unfinished.empty()) return;
        const uint64_t serial = _nextSerial + 1;
        for (Job &job : _unfinished) job.serial = serial;
        _nextSerial = serial;
        _added.store(serial, std::memory_order_release);
    }

    // Sweeps completed jobs from every queue (not only the front), drops newly empty closed queues, and returns the
    // non-decreasing serials of all jobs still in flight.
    template <typename Completed, typename Drop>
    std::vector<uint64_t> sweep(bool lost, Completed &&completed, Drop &&drop) {
        std::lock_guard lock(_mutex);
        std::erase_if(_unfinished, [&](const Job &job) {
            if (!lost && completed(job.queue) < job.value) return false;
            if (!--job.queue->unfinished && job.queue->closed) drop(job.queue);
            return true;
        });
        std::vector<uint64_t> pending;
        pending.reserve(_unfinished.size());
        for (const Job &job : _unfinished) pending.push_back(job.serial);
        return pending;
    }

    // True when no in-flight job has serial in (since, until]: jobs with serial <= since were submitted before the resource was
    // allocated (and have not been woken by a later event signal), and jobs with serial > until were submitted after it was freed.
    static bool done(std::span<const uint64_t> pending, uint64_t since, uint64_t until) {
        if (since >= until || pending.empty()) return true;
        const auto it = std::upper_bound(pending.begin(), pending.end(), since);
        return it == pending.end() || *it > until;
    }

    template <typename Fn> decltype(auto) withLock(Fn &&fn) {
        std::lock_guard lock(_mutex);
        return fn();
    }

private:
    struct Job {
        Queue *queue;
        uint64_t value;
        uint64_t serial;
    };
    std::mutex _mutex;                                 // also guards Turnip's list of queues
    std::deque<Job> _unfinished;
    uint64_t _nextSerial = 0;
    std::atomic<uint64_t> _added = 0;
};
