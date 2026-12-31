// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "device.h"

namespace adreno {

std::vector<uint64_t> Jobs::pendingSerials() {
    return tracker.sweep(kernel::lost(), [](const Queue *queue) { return completed(queue); }, drop);
}

void Jobs::add(Queue *queue, uint64_t value, bool signalsEvent) { tracker.add(queue, value, signalsEvent); }
void Jobs::touch() { tracker.touch(); }

Queue *Jobs::open(tu_device *device) {
    auto *queue = new Queue{};
    if (kernel::call(GpuMethodQueueCreate, nullptr, 0, &queue->kernel, sizeof(queue->kernel)) != KERN_SUCCESS) {
        delete queue;
        return nullptr;
    }
    const VkDeviceQueueCreateInfo info = {.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueCount = 1};
    const VkResult result = tracker.withLock([&] {
        return tu_queue_init(device, &queue->tu, TU_QUEUE_GFX, VK_QUEUE_GLOBAL_PRIORITY_MEDIUM, 0, &info, nullptr);
    });
    if (result != VK_SUCCESS) {
        kernel::call(GpuMethodClose, GpuHandle{queue->kernel.handle});
        delete queue;
        return nullptr;
    }
    return queue;
}

void Jobs::close(Queue *queue) {
    tracker.withLock([&] {
        queue->closed = true;
        if (!queue->unfinished)
            drop(queue);
    });
}

void Jobs::drop(Queue *queue) {
    tu_queue_finish(&queue->tu);
    kernel::call(GpuMethodClose, GpuHandle{queue->kernel.handle});
    delete queue;
}

}  // namespace adreno
