// SPDX-License-Identifier: BSD-2-Clause-Patent
// Tracks CPU-chosen render pipeline placement in an indirect command buffer so executeCommandsInBuffer skips re-reading write-combined
// command packets that are already placed and takes an O(1) fast path when no command holds a pipeline shaders cannot choose.
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

class IndirectPipelineTracker {
public:
    enum class State : uint8_t { Empty = 0, Unplaced, Placed, Refused };

    void resize(size_t count) {
        _states.assign(count, State::Empty);
        _unplaced = 0;
        _refused = 0;
    }
    size_t size() const { return _states.size(); }
    size_t unplacedCount() const { return _unplaced; }
    size_t refusedCount() const { return _refused; }
    State state(size_t index) const { return _states[index]; }

    void set(size_t index, State next) {
        const State previous = _states[index];
        if (previous == next) return;
        if (previous == State::Unplaced) _unplaced--;
        else if (previous == State::Refused) _refused--;
        _states[index] = next;
        if (next == State::Unplaced) _unplaced++;
        else if (next == State::Refused) _refused++;
    }
    void forget(size_t start, size_t length) {
        if (start >= _states.size()) return;
        const size_t end = start + std::min(length, _states.size() - start);
        for (size_t i = start; i < end; i++) set(i, State::Empty);
    }
    void recall(size_t dst, const IndirectPipelineTracker &src, size_t srcStart, size_t length) {
        if (srcStart > src._states.size() || length > src._states.size() - srcStart) return;
        if (dst > _states.size() || length > _states.size() - dst) return;
        if (&src == this && dst > srcStart) {
            for (size_t i = length; i--;) set(dst + i, src._states[srcStart + i]);
        } else {
            for (size_t i = 0; i < length; i++) set(dst + i, src._states[srcStart + i]);
        }
    }
    template <typename Place> void placeUnplaced(size_t start, size_t length, Place &&place) {
        if (!_unplaced || start >= _states.size()) return;
        const size_t end = start + std::min(length, _states.size() - start);
        for (size_t i = start; i < end; i++) {
            if (_states[i] != State::Unplaced) continue;
            place(i);
            _states[i] = State::Placed;
            if (!--_unplaced) break;
        }
    }

private:
    std::vector<State> _states;
    size_t _unplaced = 0;
    size_t _refused = 0;
};
