// SPDX-License-Identifier: BSD-2-Clause-Patent
// Decides whether a shared texture keeps VK_IMAGE_USAGE_HOST_TRANSFER_BIT or drops it so Turnip can enable UBWC compression,
// and bounds reuse of shared staging buffers for GPU-transferred CPU texture copies.
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>

// Small shared textures stay on HOST_TRANSFER_BIT so CPU replaceRegion: avoids a synchronous GPU staging submit while fitting in cache.
// Larger shared textures with allowGPUOptimizedContents = YES drop HOST_TRANSFER_BIT so Turnip enables UBWC compression.
constexpr uint32_t minUbwcSide = 64;
constexpr uint64_t minUbwcSliceBytes = 64 * 1024;
constexpr size_t stagingBufferMaxKept = 2;
constexpr uint64_t stagingBufferMaxBytes = 16 * 1024 * 1024;
constexpr uint64_t stagingBufferMinReuseCeiling = 64 * 1024;

struct HostTransferQuery {
    bool hasExplicitLayout;
    bool isCopied;
    bool cpuAccessible;
    bool isSparse;
    bool isRenderTarget;
    bool optimizedContents;
    unsigned samples;
    bool formatSupportsHostTransfer;
    bool formatSupportsUbwc = true;
    uint32_t width;
    uint32_t height;
    uint32_t depth;
    uint32_t levels;
    uint32_t blockWidth;
    uint32_t blockHeight;
    uint32_t blockBytes;
};

inline bool useHostImageTransfer(const HostTransferQuery &query) {
    if (query.hasExplicitLayout || query.isCopied || !query.cpuAccessible || query.isSparse || query.isRenderTarget || query.samples != 1 ||
        !query.formatSupportsHostTransfer)
        return false;
    if (!query.optimizedContents || !query.formatSupportsUbwc) return true;
    // Turnip disables UBWC on mipmapped 3D textures (fdl6_layout_image), so keeping host transfer loses no compression.
    if (query.depth > 1 && query.levels > 1) return true;
    if (query.width < minUbwcSide || query.height < minUbwcSide) return true;
    if (!query.blockWidth || !query.blockHeight || !query.blockBytes) return true;
    const uint64_t blocksX = (uint64_t(query.width) + query.blockWidth - 1) / query.blockWidth;
    const uint64_t blocksY = (uint64_t(query.height) + query.blockHeight - 1) / query.blockHeight;
    const uint64_t sliceBytes = blocksX * blocksY * query.blockBytes;
    return sliceBytes < minUbwcSliceBytes;
}

inline bool stagingBufferFits(uint64_t candidateBytes, uint64_t neededBytes) {
    if (!neededBytes || candidateBytes < neededBytes) return false;
    const uint64_t ceiling = neededBytes > stagingBufferMaxBytes ? neededBytes : std::max(2 * neededBytes, stagingBufferMinReuseCeiling);
    return candidateBytes <= ceiling;
}

inline bool shouldKeepStagingBuffer(uint64_t bufferBytes) { return bufferBytes > 0 && bufferBytes <= stagingBufferMaxBytes; }
