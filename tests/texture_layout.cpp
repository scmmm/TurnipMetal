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

HostTransferQuery rgba8Texture(uint32_t width, uint32_t height, bool optimized = true) {
    return {
        .hasExplicitLayout = false,
        .isCopied = false,
        .cpuAccessible = true,
        .isSparse = false,
        .isRenderTarget = false,
        .optimizedContents = optimized,
        .samples = 1,
        .formatSupportsHostTransfer = true,
        .width = width,
        .height = height,
        .depth = 1,
        .levels = 1,
        .blockWidth = 1,
        .blockHeight = 1,
        .blockBytes = 4,
    };
}

void testSizeGatedUbwc() {
    // Explicit opt-out always keeps host image transfer regardless of size.
    CHECK(useHostImageTransfer(rgba8Texture(2560, 1440, false)));

    // Small icons, glyphs, 1D/thin strips keep host transfer to preserve fast CPU replaceRegion:.
    CHECK(useHostImageTransfer(rgba8Texture(32, 32, true)));
    CHECK(useHostImageTransfer(rgba8Texture(64, 64, true)));
    CHECK(useHostImageTransfer(rgba8Texture(1024, 1, true)));
    CHECK(useHostImageTransfer(rgba8Texture(4096, 32, true)));

    // Textures >= 64x64 and >= 64 KiB slice bytes drop host transfer so Turnip enables UBWC.
    CHECK(!useHostImageTransfer(rgba8Texture(128, 128, true)));
    CHECK(!useHostImageTransfer(rgba8Texture(256, 64, true)));
    CHECK(!useHostImageTransfer(rgba8Texture(2560, 1440, true)));

    // 1-byte/texel (R8) and 4x4 block-compressed (BC7, 16 B/block) respect byte size threshold (64 KiB).
    {
        HostTransferQuery r8Small = rgba8Texture(128, 128, true);
        r8Small.blockBytes = 1;
        CHECK(useHostImageTransfer(r8Small));
        HostTransferQuery r8Large = rgba8Texture(256, 256, true);
        r8Large.blockBytes = 1;
        CHECK(!useHostImageTransfer(r8Large));
    }
    {
        HostTransferQuery bc7Small = rgba8Texture(128, 128, true);
        bc7Small.blockWidth = 4;
        bc7Small.blockHeight = 4;
        bc7Small.blockBytes = 16;
        CHECK(useHostImageTransfer(bc7Small));
        HostTransferQuery bc7Large = rgba8Texture(256, 256, true);
        bc7Large.blockWidth = 4;
        bc7Large.blockHeight = 4;
        bc7Large.blockBytes = 16;
        CHECK(!useHostImageTransfer(bc7Large));
    }

    // Mipmapped 3D textures cannot use UBWC in Turnip, so keep host transfer; single-level large 3D uses UBWC.
    {
        HostTransferQuery volMip = rgba8Texture(128, 128, true);
        volMip.depth = 16;
        volMip.levels = 4;
        CHECK(useHostImageTransfer(volMip));
        HostTransferQuery volSingle = rgba8Texture(128, 128, true);
        volSingle.depth = 16;
        volSingle.levels = 1;
        CHECK(!useHostImageTransfer(volSingle));
    }

    // Formats Turnip never UBWC-compresses (RGB9E5, 64-bit atomic RG32Uint, block-compressed) keep host transfer.
    {
        HostTransferQuery noUbwc = rgba8Texture(512, 512, true);
        noUbwc.formatSupportsUbwc = false;
        CHECK(useHostImageTransfer(noUbwc));
    }
}

void testExclusions() {
    HostTransferQuery base = rgba8Texture(32, 32, false);
    CHECK(useHostImageTransfer(base));
    {
        HostTransferQuery q = base;
        q.hasExplicitLayout = true;
        CHECK(!useHostImageTransfer(q));
    }
    {
        HostTransferQuery q = base;
        q.isCopied = true;
        CHECK(!useHostImageTransfer(q));
    }
    {
        HostTransferQuery q = base;
        q.cpuAccessible = false;
        CHECK(!useHostImageTransfer(q));
    }
    {
        HostTransferQuery q = base;
        q.isSparse = true;
        CHECK(!useHostImageTransfer(q));
    }
    {
        HostTransferQuery q = base;
        q.isRenderTarget = true;
        CHECK(!useHostImageTransfer(q));
    }
    {
        HostTransferQuery q = base;
        q.samples = 4;
        CHECK(!useHostImageTransfer(q));
    }
    {
        HostTransferQuery q = base;
        q.formatSupportsHostTransfer = false;
        CHECK(!useHostImageTransfer(q));
    }
}

void testStagingReusePolicy() {
    CHECK(!stagingBufferFits(4096, 0));
    CHECK(!stagingBufferFits(4096, 8192));
    CHECK(stagingBufferFits(65536, 4096));
    CHECK(stagingBufferFits(65536, 65536));
    CHECK(stagingBufferFits(256 * 1024, 128 * 1024));
    CHECK(!stagingBufferFits(512 * 1024, 128 * 1024));

    CHECK(!shouldKeepStagingBuffer(0));
    CHECK(shouldKeepStagingBuffer(65536));
    CHECK(shouldKeepStagingBuffer(stagingBufferMaxBytes));
    CHECK(!shouldKeepStagingBuffer(stagingBufferMaxBytes + 1));
}

}  // namespace

int main() {
    testSizeGatedUbwc();
    testExclusions();
    testStagingReusePolicy();
    if (failures) return 1;
    std::puts("texture-layout: ok");
    return 0;
}
