// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "../driver/TextureLayout.h"

#include <cstdio>

namespace {

int failures = 0;

void expect(bool condition, const char *what, int line) {
    if (condition) return;
    std::fprintf(stderr, "FAIL line %d: %s\n", line, what);
    failures++;
}

#define CHECK(cond) expect((cond), #cond, __LINE__)

HostTransferQuery baseSharedTexture() {
    return {
        .hasExplicitLayout = false,
        .isCopied = false,
        .cpuAccessible = true,
        .isSparse = false,
        .isRenderTarget = false,
        .optimizedContents = false,
        .samples = 1,
        .formatSupportsHostTransfer = true,
    };
}

}  // namespace

int main() {
    // Shared texture that opts out of GPU-optimized contents uses host image transfer.
    CHECK(useHostImageTransfer(baseSharedTexture()));

    // Default Metal descriptor (allowGPUOptimizedContents = YES) disables host transfer so Turnip can enable UBWC.
    {
        HostTransferQuery q = baseSharedTexture();
        q.optimizedContents = true;
        CHECK(!useHostImageTransfer(q));
    }

    // Existing exclusions still disable host transfer even when optimizedContents is false.
    {
        HostTransferQuery q = baseSharedTexture();
        q.hasExplicitLayout = true;
        CHECK(!useHostImageTransfer(q));
    }
    {
        HostTransferQuery q = baseSharedTexture();
        q.isCopied = true;
        CHECK(!useHostImageTransfer(q));
    }
    {
        HostTransferQuery q = baseSharedTexture();
        q.cpuAccessible = false;
        CHECK(!useHostImageTransfer(q));
    }
    {
        HostTransferQuery q = baseSharedTexture();
        q.isSparse = true;
        CHECK(!useHostImageTransfer(q));
    }
    {
        HostTransferQuery q = baseSharedTexture();
        q.isRenderTarget = true;
        CHECK(!useHostImageTransfer(q));
    }
    {
        HostTransferQuery q = baseSharedTexture();
        q.samples = 4;
        CHECK(!useHostImageTransfer(q));
    }
    {
        HostTransferQuery q = baseSharedTexture();
        q.formatSupportsHostTransfer = false;
        CHECK(!useHostImageTransfer(q));
    }

    if (failures) return 1;
    std::puts("texture-layout: ok");
    return 0;
}
