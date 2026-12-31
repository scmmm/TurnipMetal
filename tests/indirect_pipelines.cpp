// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "../driver/IndirectPipelines.h"

#include <cassert>
#include <cstddef>
#include <limits>
#include <vector>

using State = IndirectPipelineTracker::State;

static void checkCounts(const IndirectPipelineTracker &t) {
    size_t unplaced = 0, refused = 0;
    for (size_t i = 0; i < t.size(); i++) {
        if (t.state(i) == State::Unplaced) unplaced++;
        else if (t.state(i) == State::Refused) refused++;
    }
    assert(t.unplacedCount() == unplaced);
    assert(t.refusedCount() == refused);
}

int main() {
    // Empty tracker (compute or inherited-pipeline ICB) stays a safe no-op.
    {
        IndirectPipelineTracker empty;
        empty.forget(0, 16);
        size_t calls = 0;
        empty.placeUnplaced(0, 16, [&](size_t) { calls++; });
        assert(calls == 0 && empty.unplacedCount() == 0 && empty.refusedCount() == 0);
    }

    // Placement visits each unplaced choosable slot once and skips repeated executes.
    {
        IndirectPipelineTracker t;
        t.resize(8);
        t.set(1, State::Unplaced);
        t.set(3, State::Unplaced);
        t.set(5, State::Refused);
        checkCounts(t);
        assert(t.unplacedCount() == 2 && t.refusedCount() == 1);

        std::vector<size_t> placed;
        t.placeUnplaced(0, 3, [&](size_t i) { placed.push_back(i); });
        assert(placed == std::vector<size_t>({1}));
        assert(t.state(1) == State::Placed && t.unplacedCount() == 1 && t.refusedCount() == 1);

        // Repeating the same range must not re-read command packets.
        placed.clear();
        t.placeUnplaced(0, 3, [&](size_t i) { placed.push_back(i); });
        assert(placed.empty());

        // Remaining unplaced slot is placed on full range; refused slot is untouched.
        t.placeUnplaced(0, 8, [&](size_t i) { placed.push_back(i); });
        assert(placed == std::vector<size_t>({3}));
        assert(t.unplacedCount() == 0 && t.refusedCount() == 1);

        // Re-setting a placed slot marks it unplaced again; forgetting clears both counters.
        t.set(1, State::Unplaced);
        assert(t.unplacedCount() == 1);
        t.set(5, State::Empty);
        assert(t.refusedCount() == 0);
        t.forget(0, 8);
        assert(t.unplacedCount() == 0 && t.refusedCount() == 0);
        checkCounts(t);
    }

    // Cross-buffer recall and overlapping self-recall (both directions) preserve states and counts.
    {
        IndirectPipelineTracker src, dst;
        src.resize(6);
        dst.resize(6);
        src.set(0, State::Unplaced);
        src.set(1, State::Refused);
        src.set(2, State::Unplaced);
        src.placeUnplaced(0, 3, [](size_t) {});
        assert(src.state(0) == State::Placed && src.state(1) == State::Refused && src.state(2) == State::Placed);

        dst.set(2, State::Refused);
        dst.recall(1, src, 0, 3);
        assert(dst.state(1) == State::Placed && dst.state(2) == State::Refused && dst.state(3) == State::Placed);
        checkCounts(dst);

        // Overlapping self-copy upward (dst > srcStart) and downward (dst < srcStart).
        dst.set(0, State::Unplaced);
        dst.recall(1, dst, 0, 3);
        assert(dst.state(1) == State::Unplaced && dst.state(2) == State::Placed && dst.state(3) == State::Refused);
        checkCounts(dst);

        dst.recall(0, dst, 1, 3);
        assert(dst.state(0) == State::Unplaced && dst.state(1) == State::Placed && dst.state(2) == State::Refused);
        checkCounts(dst);

        // Overflow-safe bounds clamping.
        constexpr size_t huge = std::numeric_limits<size_t>::max();
        dst.placeUnplaced(huge, 4, [](size_t) { assert(false); });
        dst.forget(4, huge);
        dst.recall(huge, src, 0, 1);
        checkCounts(dst);
    }
    return 0;
}
