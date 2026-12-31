// SPDX-License-Identifier: BSD-2-Clause-Patent
// Decides whether a texture image uses VK_IMAGE_USAGE_HOST_TRANSFER_BIT. Turnip disables UBWC compression on images with that flag, so
// textures whose descriptor allows GPU-optimized contents keep UBWC and transfer through a staging buffer instead.
#pragma once

struct HostTransferQuery {
    bool hasExplicitLayout;
    bool isCopied;
    bool cpuAccessible;
    bool isSparse;
    bool isRenderTarget;
    bool optimizedContents;
    unsigned samples;
    bool formatSupportsHostTransfer;
};

inline bool useHostImageTransfer(const HostTransferQuery &query) {
    return !query.hasExplicitLayout && !query.isCopied && query.cpuAccessible && !query.isSparse && !query.isRenderTarget &&
           !query.optimizedContents && query.samples == 1 && query.formatSupportsHostTransfer;
}
