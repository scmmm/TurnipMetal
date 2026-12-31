// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <algorithm>
#include "device.h"
#include "tu_cmd_buffer.h"

namespace adreno {

struct Event {
    uint64_t handle;
    uint32_t slot;
};

Queue *makeQueue(Device *d) { return state(d).jobs.open(state(d).tu); }
void freeQueue(Device *d, Queue *queue) { state(d).jobs.close(queue); }

static Event *event(const GpuEventCreate &request) {
    GpuEventCreated made;
    if (kernel::call(GpuMethodEventCreate, request, &made) != KERN_SUCCESS)
        return nullptr;
    return new Event{made.handle, made.value_slot};
}

Event *makeEvent(Device *, uint64_t value) { return event({.initial = value}); }
Event *openEvent(Device *, mach_port_t port) { return event({.port = port}); }

mach_port_t exportEvent(Device *, Event *event) {
    GpuPort port;
    return kernel::call(GpuMethodEventExport, GpuHandle{event->handle}, &port) == KERN_SUCCESS ? port.name : MACH_PORT_NULL;
}

uint64_t value(const Event *event) { return kernel::slot(event->slot); }
void signal(Device *, Event *event, uint64_t value) { kernel::call(GpuMethodEventSignal, GpuPoint{event->handle, value}); }

void freeEvent(Device *, Event *event) {
    kernel::call(GpuMethodClose, GpuHandle{event->handle});
    delete event;
}

// The heap may have moved since the commands, or some of the commands they execute, were recorded.
static void moveToHeap(tu_cmd_buffer *cmd, uint64_t address) {
    util_dynarray_foreach (&cmd->set0_base_points, uint32_t *, base) {
        (*base)[0] = uint32_t(address) | BINDLESS_DESCRIPTOR_64B;
        (*base)[1] = address >> 32;
    }
}

template <typename T, size_t Inline> struct SmallArray {
    T stack[Inline];
    std::vector<T> heap;
    size_t count = 0;

    explicit SmallArray(size_t n) : count(n) {
        if (n > Inline)
            heap.resize(n);
    }
    T *data() { return count > Inline ? heap.data() : stack; }
    const T *data() const { return count > Inline ? heap.data() : stack; }
    size_t size() const { return count; }
    std::span<const T> span() const { return {data(), count}; }
};

static void fillPoints(std::span<const EventPoint> events, GpuPoint *out) {
    for (size_t i = 0; i < events.size(); i++)
        out[i] = {events[i].event->handle, events[i].value};
}

uint64_t submit(Device *d, Queue *queue, std::span<const VkCommandBuffer> commands, std::span<const SurfaceUse> surfaces,
                std::span<const EventPoint> waits, std::span<const EventPoint> signals) {
    SmallArray<GpuSurfaceUse, 16> uses(surfaces.size());
    for (size_t i = 0; i < surfaces.size(); i++)
        uses.data()[i] = {.bo = tu_darwin_handle(tu_device_memory_from_handle(surfaces[i].surface)->bo),
                          .access = uint32_t(surfaces[i].written ? GpuSurfaceRead | GpuSurfaceWrite : GpuSurfaceRead)};
    SmallArray<GpuPoint, 16> waited(waits.size()), signalled(signals.size());
    fillPoints(waits, waited.data());
    fillPoints(signals, signalled.data());
    SmallArray<vk_command_buffer *, 16> buffers(commands.size());
    for (size_t i = 0; i < commands.size(); i++)
        buffers.data()[i] = vk_command_buffer_from_handle(commands[i]);
    vk_queue_submit job = {.command_buffer_count = uint32_t(buffers.size()), .command_buffers = buffers.data()};

    std::lock_guard lock(state(d).submitting);
    for (VkCommandBuffer handle : commands)
        moveToHeap(tu_cmd_buffer_from_handle(handle), heapAddress(d));
    queue->surfaces = uses.span();
    queue->waits = waited.span();
    queue->signals = signalled.span();
    queue->value = 0;
    const bool accepted = queue->tu.vk.driver_submit(&queue->tu.vk, &job) == VK_SUCCESS;
    if (queue->value)                                  // the first jobs of a refused submission may be running
        state(d).jobs.add(queue, queue->value);
    return accepted ? queue->value : 0;
}

uint64_t completed(const Queue *queue) { return kernel::slot(queue->kernel.value_slot); }
uint64_t newestFault(const Queue *queue) { return kernel::slot(queue->kernel.fault_slot); }

static bool wait(GpuPoint point, uint32_t slot, uint64_t deadline) {
    // An interrupt and a thread's wake-up take about 20 us, 480 ticks, so spinning for as long never more than doubles the wait.
    const uint64_t spin = std::min(deadline, mach_absolute_time() + 480);
    do {
        if (kernel::slot(slot) >= point.value)
            return true;
#if defined(__aarch64__)
        __asm__ volatile("yield" ::: "memory");
#endif
    } while (mach_absolute_time() < spin && !kernel::lost());

    struct { GpuWait wait; GpuPoint point; } request = {{.deadline = deadline, .count = 1}, point};
    // A signal to the thread ends the call early.
    while (kernel::call(GpuMethodWait, request) == kIOReturnTimeout && mach_absolute_time() < deadline) {}
    return kernel::slot(slot) >= point.value;
}

bool wait(Device *, const Queue *queue, uint64_t value, uint64_t deadline) {
    return wait({queue->kernel.handle, value}, queue->kernel.value_slot, deadline);
}

bool wait(Device *, const Event *event, uint64_t value, uint64_t deadline) { return wait({event->handle, value}, event->slot, deadline); }

struct AnyOf { GpuWait wait; GpuPoint points[mostWaitPoints]; };
static_assert(sizeof(AnyOf) <= GpuMaxInput && sizeof(AnyOf) + sizeof(GpuPoint) > GpuMaxInput);

static bool sleepUntil(AnyOf &any, size_t count) {
    any.wait = {.deadline = UINT64_MAX, .count = uint32_t(count), .flags = GpuWaitAny};
    kern_return_t result;
    do {                                               // a signal to the thread ends the call early
        result = kernel::call(GpuMethodWait, &any, sizeof any.wait + count * sizeof(GpuPoint), nullptr, 0);
    } while (result == kIOReturnTimeout);
    return result == KERN_SUCCESS;
}

bool waitAny(Device *, std::span<const EventPoint> events) {
    AnyOf any;
    assert(events.size() <= mostWaitPoints);
    std::ranges::transform(events, any.points, [](const EventPoint &one) { return GpuPoint{one.event->handle, one.value}; });
    return sleepUntil(any, events.size());
}

bool waitAny(Device *, const Queue *queue, uint64_t value, const EventPoint &event) {
    AnyOf any;
    any.points[0] = {queue->kernel.handle, value};
    any.points[1] = {event.event->handle, event.value};
    return sleepUntil(any, 2);
}

}  // namespace adreno
