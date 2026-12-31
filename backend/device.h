// SPDX-License-Identifier: BSD-2-Clause-Patent
// The backend's parts and how they hang together. Locks are taken in the order they appear here.
#pragma once
#include <atomic>
#include <deque>
#include <map>
#include <mutex>
#include <unordered_map>
#include <vector>

#include "adreno.h"
#include "job_tracker.h"
#include "tu_buffer.h"
#include "tu_device.h"
#include "tu_knl_darwin.h"
#include "util/vma.h"

namespace adreno {

struct Queue : tu_darwin_queue {
    unsigned unfinished = 0;                           // of its jobs in Jobs
    bool closed = false;
};

// The jobs the GPU has not finished, oldest first. The kernel keeps whole allocations until the jobs that use them are done; this tells
// when a part of one, a range of a shared block or a slot of the heap, can be used again.
class Jobs {
public:
    uint64_t newest() const { return tracker.newest(); }
    std::vector<uint64_t> pendingSerials();
    static bool done(std::span<const uint64_t> pending, uint64_t since, uint64_t until) {
        return JobTracker<Queue>::done(pending, since, until);
    }
    void add(Queue *, uint64_t value, bool signalsEvent = false);
    void touch();

    Queue *open(tu_device *);
    void close(Queue *);                               // for good once its last job is done

private:
    static void drop(Queue *);

    JobTracker<Queue> tracker;
};

// Memory cut into ranges, for requests too small to have their own.
struct Block {
    Allocation whole;
    bool cached;
    util_vma_heap ranges;                              // of GPU addresses
};

struct Pool {
    std::mutex mutex;
    std::vector<Block *> blocks;
    struct Range { uint64_t since, until; Block *block; uint64_t address, bytes; };
    std::unordered_map<uint64_t, uint64_t> allocatedAt;     // GPU address -> Jobs::newest() at allocation
    std::deque<Range> freed;                           // and maybe still in use by the GPU
};

struct SamplerHash { size_t operator()(const shader::SamplerState &) const; };

struct Heap {
    std::mutex mutex;
    Allocation memory{};
    std::atomic<uint64_t> address = 0;                 // changes only while State::submitting is held
    uint32_t capacity = 0, touched = 0;                // slots
    std::vector<uint32_t> free[2 + maxLevels];         // by how many slots there are in a row
    std::vector<uint8_t> counts;                       // which is kept at the first of them: zero for a pool
    std::vector<uint64_t> allocatedAt;                 // Jobs::newest() when slot was last reserved
    std::unordered_map<uint32_t, uint32_t> pools;      // how many slots that has
    std::multimap<uint32_t, uint32_t> freePools;       // how many, and the first
    struct Freed { uint64_t since, until; uint32_t slot; };
    std::deque<Freed> freed;
    struct Sampler { uint32_t slot, uses; };
    std::unordered_map<shader::SamplerState, Sampler, SamplerHash> samplers;
    std::unordered_map<uint32_t, shader::SamplerState> samplerAt;
};

struct State : Device {
    tu_device *tu;

    Heap heap;
    Pool writeCombined, cached;
    std::mutex commandsMutex;
    VkCommandPool commands;
    std::mutex submitting;
    Jobs jobs;
    std::mutex stepsMutex;                             // for the builders too
    VkPipeline steps[size_t(Step::Count)] = {};        // made when they are first used
};

// A buffer that lies wherever it is wanted, for as long as a call takes.
struct BufferAt : tu_buffer {
    BufferAt() : tu_buffer{} { vk.base.type = VK_OBJECT_TYPE_BUFFER; }
    BufferAt(uint64_t address, uint64_t bytes) : BufferAt() {
        vk.device_address = address;
        vk.size = bytes;
    }
    operator VkBuffer() { return tu_buffer_to_handle(this); }
};

inline State &state(Device *device) { return *static_cast<State *>(device); }

VkPipeline makeBuiltin(Device *, std::span<const uint8_t> code);        // of a shader that builtin_shaders.cc compiled
bool makeHeap(Device *);
uint64_t heapAddress(Device *);

}  // namespace adreno
