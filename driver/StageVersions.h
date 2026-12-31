// SPDX-License-Identifier: BSD-2-Clause-Patent
// Split monotonic version counters for one stage's bound arguments; each encoder keeps its own BoundVersions for shared Metal 4 tables.
#pragma once
#include <bit>
#include <cstdint>

template <typename Interface> inline bool sameStageInterface(const Interface &a, const Interface &b) {
    const auto &x = a.arguments, &y = b.arguments;
    if (x.buffers != y.buffers || x.writtenBuffers != y.writtenBuffers || x.textures[0] != y.textures[0] || x.textures[1] != y.textures[1] ||
        x.writtenTextures[0] != y.writtenTextures[0] || x.writtenTextures[1] != y.writtenTextures[1] || x.samplers != y.samplers ||
        x.threadgroupBuffers != y.threadgroupBuffers || x.readsGrid != y.readsGrid || x.readsPositions != y.readsPositions ||
        x.readsTiles != y.readsTiles || x.tessellated != y.tessellated || x.codedTextures != y.codedTextures || x.strides != y.strides ||
        x.buffersApart != y.buffersApart)
        return false;
    for (uint32_t mask = x.samplers >> 16; mask; mask &= mask - 1)
        if (a.constantSamplers[std::countr_zero(mask)] != b.constantSamplers[std::countr_zero(mask)]) return false;
    return true;
}

struct VertexBuffers {
    uint32_t used;                                     // Vulkan bindings (Turnip MAX_VBS = 32, Pipeline.mm)
    uint32_t dynamicStrides;                           // those whose stride comes with the buffer
    uint32_t strides[32];
    uint64_t offsets[32];                              // shifted out of attributes wider than the hardware's 12-bit offset
    uint8_t sources[32];                               // Metal buffer index (0..30) for each Vulkan binding
    bool shifted;                                      // any binding shifts its buffer or uses a slot other than its Metal index
};

inline uint32_t vertexBufferSourceMask(const VertexBuffers &vb) {
    if (!vb.shifted) return vb.used;
    uint32_t mask = 0;
    for (uint32_t rem = vb.used; rem; rem &= rem - 1) mask |= uint32_t(1) << vb.sources[std::countr_zero(rem)];
    return mask;
}

inline bool sameVertexBuffers(const VertexBuffers &a, const VertexBuffers &b) {
    if (a.used != b.used || a.dynamicStrides != b.dynamicStrides || a.shifted != b.shifted) return false;
    for (uint32_t mask = a.used; mask; mask &= mask - 1) {
        const unsigned i = unsigned(std::countr_zero(mask));
        if ((!(a.dynamicStrides >> i & 1) && a.strides[i] != b.strides[i]) ||
            (a.shifted && (a.offsets[i] != b.offsets[i] || a.sources[i] != b.sources[i])))
            return false;
    }
    return true;
}

struct StageVersions {
    static constexpr unsigned maxBuffers = 31;         // Metal Feature Set Tables / shader::FunctionTable::buffers[31] (shader_abi.h)
    uint64_t record = 1, memory = 1, coded = 1, anyBuffer = 1, buffer[maxBuffers] = {};
    void touchBuffer(unsigned index, bool memoryChanged) { record++; anyBuffer++; buffer[index]++; if (memoryChanged) memory++; }
    void touchTexture(bool memoryChanged, bool codedChanged) { record++; if (memoryChanged) memory++; if (codedChanged) coded++; }
    void touchSampler() { record++; }
};

class BoundVersions {
public:
    bool recordChanged(const StageVersions &s) const { return _record != s.record; }
    void recordWritten(const StageVersions &s) { _record = s.record; }
    void rewriteRecord() { _record = 0; }
    bool memoryChanged(const StageVersions &s) const { return _memory != s.memory; }
    void memorySynced(const StageVersions &s) { _memory = s.memory; }
    bool codedChanged(const StageVersions &s) const { return _coded != s.coded; }
    void codedSynced(const StageVersions &s) { _coded = s.coded; }
    void reset() { *this = BoundVersions{}; }
private:
    uint64_t _record = 0, _memory = 0, _coded = 0;
};

// Per-slot buffer observer kept only on Draws (vertex buffers); _boundMask guards reads so buffer[] needs no reset clear.
class VertexBufferVersions {
public:
    bool changed(const StageVersions &s, uint32_t sourceMask) const {
        if (!sourceMask || (sourceMask == _boundMask && _boundAny == s.anyBuffer)) return false;
        if (sourceMask & ~_boundMask) return true;
        for (uint32_t mask = sourceMask; mask; mask &= mask - 1)
            if (_buffer[std::countr_zero(mask)] != s.buffer[std::countr_zero(mask)]) return true;
        return false;
    }
    void bound(const StageVersions &s, uint32_t sourceMask) {
        for (uint32_t mask = sourceMask; mask; mask &= mask - 1) _buffer[std::countr_zero(mask)] = s.buffer[std::countr_zero(mask)];
        _boundMask = sourceMask;
        _boundAny = s.anyBuffer;
    }
    void reset() { _boundMask = 0; _boundAny = 0; }
private:
    uint64_t _boundAny = 0, _buffer[StageVersions::maxBuffers] = {};
    uint32_t _boundMask = 0;
};

// Matches shader::Arguments::textures[2] (128 texture slots per stage, shader_abi.h).
struct CopiedTextureMask {
    uint64_t bits[2] = {};
    void set(unsigned index, bool copied) {
        const uint64_t bit = uint64_t(1) << (index & 63);
        bits[index >> 6] = copied ? bits[index >> 6] | bit : bits[index >> 6] & ~bit;
    }
    uint64_t matching(unsigned half, uint64_t used) const { return bits[half] & used; }
};

// Caches compute pipeline threadgroup selection (0 = invalidated; Pipeline.mm rejects 0-sized threadgroups) and concurrent-scope ordering
// (orderedScope = 0 is unreachable since HazardTracker::_scope starts at 1 in Hazards.h).
struct DispatchCache {
    uint32_t threads[3] = {};
    uint32_t orderedScope = 0;
    uint64_t orderedIndirect = 0;

    bool threadgroupMatches(const uint32_t (&asked)[3]) const {
        return threads[0] && threads[0] == asked[0] && threads[1] == asked[1] && threads[2] == asked[2];
    }
    void setFitting(const uint32_t (&asked)[3]) {
        threads[0] = asked[0];
        threads[1] = asked[1];
        threads[2] = asked[2];
    }
    void invalidateFitting() { threads[0] = 0; }
    bool needsMemoryOrder(bool serial, bool force, bool memoryChanged, uint32_t currentScope) const {
        return serial || force || memoryChanged || orderedScope != currentScope;
    }
    bool needsIndirectOrder(bool serial, bool force, uint64_t indirectVersion, uint32_t currentScope) const {
        return serial || force || orderedIndirect != indirectVersion || orderedScope != currentScope;
    }
    void markOrdered(uint32_t currentScope, uint64_t indirectVersion) {
        orderedScope = currentScope;
        orderedIndirect = indirectVersion;
    }
    void resetOrder() { orderedScope = 0; }
};
