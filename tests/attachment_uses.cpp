// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "../driver/AttachmentUses.h"

#include <cstdio>

namespace {

int failures = 0;

void expect(bool condition, const char *what, int line) {
    if (condition) return;
    std::fprintf(stderr, "FAIL line %d: %s\n", line, what);
    failures++;
}

#define CHECK(cond) expect((cond), #cond, __LINE__)

void testKeepRenderAttachment() {
    // Unused attachment that is cleared+discarded, dontcare+discarded, or load+store without writes is dropped.
    CHECK(!keepRenderAttachment({.used = false, .cleared = true, .stores = false, .resolves = false, .requiredByOther = false}));
    CHECK(!keepRenderAttachment({.used = false, .cleared = false, .stores = false, .resolves = false, .requiredByOther = false}));
    CHECK(!keepRenderAttachment({.used = false, .cleared = false, .stores = true, .resolves = false, .requiredByOther = false}));

    // Used attachments, clear+store passes, resolves, and depth required by depth-picked stencil resolve stay attached.
    CHECK(keepRenderAttachment({.used = true, .cleared = false, .stores = false, .resolves = false, .requiredByOther = false}));
    CHECK(keepRenderAttachment({.used = false, .cleared = true, .stores = true, .resolves = false, .requiredByOther = false}));
    CHECK(keepRenderAttachment({.used = false, .cleared = false, .stores = false, .resolves = true, .requiredByOther = false}));
    CHECK(keepRenderAttachment({.used = false, .cleared = true, .stores = false, .resolves = false, .requiredByOther = true}));
}

void testDrawDepthStencilUses() {
    // Default nil depth-stencil state with full [0, 1] depth bounds uses neither depth nor stencil.
    CHECK(!drawUsesDepth(false, false, 0.f, 1.f));
    CHECK(!drawUsesStencil(false));

    // Depth test, depth write, or narrowed depth bounds each require the depth attachment.
    CHECK(drawUsesDepth(true, false, 0.f, 1.f));
    CHECK(drawUsesDepth(false, true, 0.f, 1.f));
    CHECK(drawUsesDepth(false, false, 0.1f, 1.f));
    CHECK(drawUsesDepth(false, false, 0.f, 0.9f));

    // Active stencil operations require the stencil attachment independently of depth.
    CHECK(drawUsesStencil(true));
}

}  // namespace

int main() {
    testKeepRenderAttachment();
    testDrawDepthStencilUses();
    if (failures) return 1;
    std::puts("attachment-uses: ok");
    return 0;
}
