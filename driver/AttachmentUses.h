// SPDX-License-Identifier: BSD-2-Clause-Patent
// Decides whether a render-pass attachment must stay attached and whether a draw uses depth or stencil attachments.
#pragma once

struct AttachmentKeepQuery {
    bool used;
    bool cleared;
    bool stores;
    bool resolves;
    bool requiredByOther;
};

inline bool keepRenderAttachment(const AttachmentKeepQuery &query) {
    return query.used || query.resolves || (query.cleared && query.stores) || query.requiredByOther;
}

inline bool drawUsesDepth(bool depthTest, bool depthWrite, float minBound, float maxBound) {
    return depthTest || depthWrite || minBound > 0.f || maxBound < 1.f;
}

inline bool drawUsesStencil(bool stencilTest) { return stencilTest; }
