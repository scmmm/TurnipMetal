// SPDX-License-Identifier: BSD-2-Clause-Patent
// The copied textures an encoder uses, and whether each needs a decode/upload before the pass or an encode/copy back after it.
// tests/copy_uses.cpp checks the rules with its own fake textures.
#pragma once
#include <vector>

// A render pass attachment backed by a copied image only needs its source refreshed before the pass when it loads existing contents,
// or when a write-back copies the whole image while the pass covers only part of it.
inline bool attachmentNeedsCopyRefresh(bool loads, bool stores, bool wholeArea) { return loads || (stores && !wholeArea); }

// An MSAA resolve target is never read by the pass; it only needs a refresh when a whole-image write-back would touch pixels outside the pass.
inline bool resolveNeedsCopyRefresh(bool resolves, bool wholeArea) { return resolves && !wholeArea; }

template <typename Texture, typename Key = const void *> class CopyUses {
public:
    // Whether KEY is new here. Views of the same underlying image share a key and merge their read/write flags.
    // Passing read = false is for callers that defer refreshing until forEachRefresh() after all additions.
    bool add(Texture texture, Key key, bool written, bool read = true) {
        for (Use &one : _uses) {
            if (one.key != key) continue;
            one.written |= written;
            one.read |= read;
            return false;
        }
        _uses.push_back({texture, key, written, read});
        return true;
    }

    template <typename Fn> void forEachRefresh(Fn &&fn) const {
        for (const Use &one : _uses)
            if (one.read) fn(one.texture);
    }

    template <typename Fn> void forEachWriteBack(Fn &&fn) const {
        for (const Use &one : _uses)
            if (one.written) fn(one.texture);
    }

private:
    struct Use {
        Texture texture;
        Key key;
        bool written;
        bool read;
    };
    std::vector<Use> _uses;
};
