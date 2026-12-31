// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "../driver/StageVersions.h"

#include <cassert>

int main() {
    // Record, memory, coded, and per-slot vertex-buffer observers evolve independently across shared tables.
    {
        static_assert(sizeof(BoundVersions) == 3 * sizeof(uint64_t));
        StageVersions stage;
        BoundVersions a, b;
        VertexBufferVersions vb;
        assert(a.recordChanged(stage) && a.memoryChanged(stage) && a.codedChanged(stage));
        assert(vb.changed(stage, 0b101u));
        assert(!vb.changed(stage, 0));
        a.recordWritten(stage);
        a.memorySynced(stage);
        a.codedSynced(stage);
        vb.bound(stage, 0b101u);

        // rewriteRecord dirties only record, leaving memory/coded/buffer versions synced.
        a.rewriteRecord();
        assert(a.recordChanged(stage) && !a.memoryChanged(stage) && !a.codedChanged(stage));
        a.recordWritten(stage);

        // Switching to a disjoint sourceMask or narrow-then-widen still reports dirty.
        assert(vb.changed(stage, 0b10u));
        assert(!vb.changed(stage, 0b101u));
        stage.touchBuffer(2, false);
        vb.bound(stage, 0b001u);
        assert(vb.changed(stage, 0b101u));
        vb.bound(stage, 0b101u);
        assert(!vb.changed(stage, 0b101u));

        // Buffer offset change touches record and slot 0 only, not memory, coded, or slot 2.
        stage.touchBuffer(0, false);
        assert(a.recordChanged(stage) && !a.memoryChanged(stage) && !a.codedChanged(stage));
        assert(vb.changed(stage, 0b1u) && !vb.changed(stage, 0b100u));
        assert(b.recordChanged(stage) && b.memoryChanged(stage) && b.codedChanged(stage));

        a.recordWritten(stage);
        vb.bound(stage, 0b101u);
        assert(!vb.changed(stage, 0b101u));

        // Memory-changing buffer bind dirties memory and its buffer slot.
        stage.touchBuffer(2, true);
        assert(a.recordChanged(stage) && a.memoryChanged(stage) && vb.changed(stage, 0b100u));
        assert(!vb.changed(stage, 0b1u));
        a.memorySynced(stage);

        // Non-coded vs coded texture changes and sampler changes.
        stage.touchTexture(true, false);
        assert(a.recordChanged(stage) && a.memoryChanged(stage) && !a.codedChanged(stage));
        a.memorySynced(stage);
        stage.touchTexture(false, true);
        assert(a.codedChanged(stage) && !a.memoryChanged(stage));
        a.codedSynced(stage);
        a.recordWritten(stage);
        stage.touchSampler();
        assert(a.recordChanged(stage) && !a.memoryChanged(stage) && !a.codedChanged(stage));

        a.reset();
        vb.reset();
        assert(a.recordChanged(stage) && a.memoryChanged(stage) && a.codedChanged(stage) && vb.changed(stage, 0b1u));
    }

    // VertexBuffers source mask and layout equivalence across every field.
    {
        VertexBuffers a = {}, b = {};
        a.used = b.used = 0b11u;
        a.dynamicStrides = b.dynamicStrides = 0b10u;
        a.strides[0] = b.strides[0] = 16;
        a.strides[1] = 8;
        b.strides[1] = 32;  // ignored because dynamic
        a.offsets[0] = 4;
        b.offsets[0] = 8;   // ignored when !shifted
        a.sources[0] = 1;
        b.sources[0] = 5;   // ignored when !shifted
        assert(vertexBufferSourceMask(a) == 0b11u);
        assert(sameVertexBuffers(a, b));

        b.used = 0b1u;
        assert(!sameVertexBuffers(a, b));
        b.used = a.used;
        b.dynamicStrides = 0;
        assert(!sameVertexBuffers(a, b));
        b.dynamicStrides = a.dynamicStrides;
        b.strides[0] = 24;
        assert(!sameVertexBuffers(a, b));
        b.strides[0] = 16;
        b.shifted = true;
        assert(!sameVertexBuffers(a, b));
        a.shifted = true;
        assert(!sameVertexBuffers(a, b));  // offsets[0] and sources[0] differ
        b.offsets[0] = a.offsets[0];
        assert(!sameVertexBuffers(a, b));  // sources[0] differs
        b.sources[0] = a.sources[0];
        a.sources[1] = b.sources[1] = 7;
        assert(sameVertexBuffers(a, b));
        assert(vertexBufferSourceMask(a) == ((1u << 1) | (1u << 7)));
    }

    // StageInterface equivalence covers arguments fields and active constant samplers.
    {
        struct FakeArgs {
            uint32_t buffers = 0, writtenBuffers = 0;
            uint64_t textures[2] = {}, writtenTextures[2] = {};
            uint32_t samplers = 0, threadgroupBuffers = 0;
            uint8_t readsGrid = 0, readsPositions = 0, readsTiles = 0, tessellated = 0;
            uint64_t codedTextures = 0;
            uint32_t strides = 0;
            uint8_t buffersApart = 0;
        };
        struct FakeInterface {
            FakeArgs arguments;
            uint32_t constantSamplers[16] = {};
        };
        FakeInterface a = {}, b = {};
        a.arguments.buffers = b.arguments.buffers = 0b11u;
        a.arguments.textures[0] = b.arguments.textures[0] = 0b1u;
        a.arguments.samplers = b.arguments.samplers = (1u << 16) | (1u << 18);
        a.constantSamplers[0] = b.constantSamplers[0] = 3;
        a.constantSamplers[2] = b.constantSamplers[2] = 7;
        a.constantSamplers[1] = 1;
        b.constantSamplers[1] = 9;  // inactive constant sampler slot ignored
        assert(sameStageInterface(a, b));

        b.constantSamplers[2] = 8;
        assert(!sameStageInterface(a, b));
        b.constantSamplers[2] = 7;
        b.arguments.writtenBuffers = 1;
        assert(!sameStageInterface(a, b));
        b.arguments.writtenBuffers = 0;
        b.arguments.buffersApart = 1;
        assert(!sameStageInterface(a, b));
        b.arguments.buffersApart = 0;
        b.arguments.readsPositions = 1;
        assert(!sameStageInterface(a, b));
    }

    // CopiedTextureMask tracks both 64-bit halves.
    {
        CopiedTextureMask m;
        m.set(3, true);
        m.set(70, true);
        assert(m.matching(0, ~0ull) == (1ull << 3));
        assert(m.matching(1, ~0ull) == (1ull << 6));
        m.set(3, false);
        assert(m.matching(0, ~0ull) == 0);
    }
    // DispatchCache caches threadgroup selection and skips redundant concurrent same-scope ordering.
    {
        DispatchCache c;
        const uint32_t tg0[3] = {0, 0, 0}, tg64[3] = {64, 1, 1}, tg128[3] = {128, 1, 1}, tgY[3] = {64, 2, 1}, tgZ[3] = {64, 1, 2};
        assert(!c.threadgroupMatches(tg0) && !c.threadgroupMatches(tg64));
        c.setFitting(tg64);
        assert(c.threadgroupMatches(tg64) && !c.threadgroupMatches(tg128) && !c.threadgroupMatches(tgY) && !c.threadgroupMatches(tgZ));
        c.invalidateFitting();
        assert(!c.threadgroupMatches(tg0) && !c.threadgroupMatches(tg64));

        assert(c.needsMemoryOrder(false, false, false, 1));
        assert(c.needsIndirectOrder(false, false, 1, 1));
        c.markOrdered(1, 1);
        assert(!c.needsMemoryOrder(false, false, false, 1));
        assert(!c.needsIndirectOrder(false, false, 1, 1));

        // Serial, force, memory/indirect change, scope advance, and resetOrder all trigger ordering.
        assert(c.needsMemoryOrder(true, false, false, 1));
        assert(c.needsMemoryOrder(false, true, false, 1));
        assert(c.needsMemoryOrder(false, false, true, 1));
        assert(c.needsMemoryOrder(false, false, false, 2));
        assert(c.needsIndirectOrder(true, false, 1, 1));
        assert(c.needsIndirectOrder(false, true, 1, 1));
        assert(c.needsIndirectOrder(false, false, 2, 1));
        assert(c.needsIndirectOrder(false, false, 1, 2));
        c.resetOrder();
        assert(c.needsMemoryOrder(false, false, false, 1));
        assert(c.needsIndirectOrder(false, false, 1, 1));
    }
    return 0;
}
