#pragma once
#include "../R4-78/FrameProgram.hpp"
#include <algorithm>
#include <cstddef>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

namespace chlorium::research::sharedmoves {
inline constexpr unsigned actorLimit = 16384;
inline constexpr unsigned groupLimit = 2048;
inline constexpr unsigned commandLimit = 8192;
inline constexpr unsigned membershipLimit = 65536;
inline constexpr unsigned actorStepLimit = 8192;
inline constexpr unsigned indexLimit = 1048576;
inline constexpr unsigned workLimit = 4 * indexLimit;

class Programs {
    struct Membership {
        unsigned slot, group;
        bool operator==(const Membership&) const = default;
    };
    unsigned groups_ = 0, lastGroups_ = 0, work_ = 0;
    bool valid_ = false, reused_ = false;
    std::vector<Membership> memberships_, lastMemberships_;
    std::vector<unsigned> events_, lastEvents_, classes_, slotGroups_;
    std::vector<unsigned> slotOffsets_, slots_, groupOffsets_, cursor_, groupEvents_;
    liveprogram::Frame frame_;

    // Explicitly bound requested capacity even when growing incrementally.
    template<class T>
    static void room(std::vector<T>& v, std::size_t n, unsigned limit) {
        if (n > limit) throw std::length_error("shared moves capacity");
        if (n > v.capacity()) {
            const auto grown = std::min<std::size_t>(limit, std::max(n, v.capacity() * 2));
            v.reserve(grown);
        }
    }

    bool motifLess(unsigned a, unsigned b) const {
        auto i = slotOffsets_[a], j = slotOffsets_[b];
        const auto endA = slotOffsets_[a + 1], endB = slotOffsets_[b + 1];
        while (i != endA && j != endB) {
            const auto x = slotGroups_[i++], y = slotGroups_[j++];
            if (x != y) return x < y;
        }
        return i == endA && j != endB;
    }
public:
    void reset() {
        groups_ = 0;
        reused_ = false;
        memberships_.clear();
        events_.clear();
        frame_.commands.clear();
    }

    unsigned addGroup(std::span<const unsigned> slots) {
        if (groups_ >= groupLimit || slots.size() > membershipLimit - memberships_.size())
            throw std::length_error("shared moves groups or memberships");
        for (auto slot : slots)
            if (slot >= actorLimit) throw std::invalid_argument("shared moves slot");
        room(memberships_, memberships_.size() + slots.size(), membershipLimit);
        const auto group = groups_++;
        for (auto slot : slots) memberships_.push_back({slot, group});
        return group;
    }

    void append(unsigned group, const mixedprogram::Command& command) {
        if (group >= groups_) throw std::invalid_argument("shared moves group");
        if (events_.size() >= commandLimit) throw std::length_error("shared moves commands");
        room(events_, events_.size() + 1, commandLimit);
        room(frame_.commands, events_.size() + 1, commandLimit);
        events_.push_back(group);
        frame_.commands.push_back(command);
    }

    unsigned classFor(unsigned slot) const { return classes_.at(slot); }
    unsigned operations() const noexcept { return work_; }
    bool reused() const noexcept { return reused_; }

    // The program uses slot numbers only. The caller separately checks actor
    // identity and seed state before reusing any resident GPU position.
    const liveprogram::Frame& compile(unsigned actorCount) {
        if (actorCount > actorLimit) throw std::length_error("shared moves actors");
        reused_ = valid_ && classes_.size() == actorCount && lastGroups_ == groups_ &&
            lastEvents_ == events_ && lastMemberships_ == memberships_;
        if (reused_) return frame_;
        valid_ = false;
        for (const auto& m : memberships_)
            if (m.slot >= actorCount) throw std::invalid_argument("shared moves actor count");

        // Groups arrive in ascending ID order. A stable scatter by slot keeps
        // that order and duplicate memberships without sorting the full list.
        room(slotOffsets_, std::size_t(actorCount) + 1, actorLimit + 1);
        slotOffsets_.assign(actorCount + 1, 0);
        for (const auto& m : memberships_) ++slotOffsets_[m.slot + 1];
        for (unsigned s = 0; s < actorCount; ++s) slotOffsets_[s + 1] += slotOffsets_[s];
        room(cursor_, actorCount, actorLimit);
        cursor_.assign(slotOffsets_.begin(), slotOffsets_.end() - 1);
        room(slotGroups_, memberships_.size(), membershipLimit);
        slotGroups_.resize(memberships_.size());
        for (const auto& m : memberships_) slotGroups_[cursor_[m.slot]++] = m.group;
        room(slots_, actorCount, actorLimit);
        slots_.resize(actorCount);
        for (unsigned s = 0; s < actorCount; ++s) slots_[s] = s;
        std::sort(slots_.begin(), slots_.end(), [this](unsigned a, unsigned b) {
            return motifLess(a, b);
        });

        // Group event lists retain the global append order.
        room(groupOffsets_, std::size_t(groups_) + 1, groupLimit + 1);
        groupOffsets_.assign(groups_ + 1, 0);
        for (auto group : events_) ++groupOffsets_[group + 1];
        for (unsigned g = 0; g < groups_; ++g) groupOffsets_[g + 1] += groupOffsets_[g];
        room(cursor_, groups_, actorLimit);
        cursor_.assign(groupOffsets_.begin(), groupOffsets_.end() - 1);
        room(groupEvents_, events_.size(), commandLimit);
        groupEvents_.resize(events_.size());
        for (unsigned e = 0; e < events_.size(); ++e)
            groupEvents_[cursor_[events_[e]]++] = e;

        auto& out = frame_;
        room(classes_, actorCount, actorLimit);
        classes_.resize(actorCount);
        out.ranges.clear();
        out.indices.clear();
        work_ = 0;

        for (std::size_t first = 0; first < slots_.size();) {
            const auto representative = slots_[first];
            auto last = first + 1;
            while (last < slots_.size() && !motifLess(representative, slots_[last]))
                ++last;
            const auto begin = slotOffsets_[representative];
            const auto end = slotOffsets_[representative + 1];
            unsigned length = 0;
            for (auto i = begin; i < end; ++i) {
                const auto g = slotGroups_[i];
                const auto n = groupOffsets_[g + 1] - groupOffsets_[g];
                if (n > actorStepLimit - length)
                    throw std::length_error("shared moves actor steps");
                length += n;
            }
            if (length > indexLimit - out.indices.size())
                throw std::length_error("shared moves indices");
            if (length > (workLimit - work_) / (last - first))
                throw std::length_error("shared moves GPU operations");
            work_ += length * unsigned(last - first);
            const auto offset = unsigned(out.indices.size());
            room(out.indices, std::size_t(offset) + length, indexLimit);
            for (auto i = begin; i < end; ++i) {
                const auto g = slotGroups_[i];
                for (auto j = groupOffsets_[g]; j < groupOffsets_[g + 1]; ++j)
                    out.indices.push_back(groupEvents_[j]);
            }
            // Merge the emitted event IDs into global order, preserving repetitions.
            if (end - begin > 1)
                std::sort(out.indices.begin() + offset, out.indices.end());
            for (auto i = first; i < last; ++i)
                classes_[slots_[i]] = unsigned(out.ranges.size());
            room(out.ranges, out.ranges.size() + 1, actorLimit);
            out.ranges.push_back({offset, length});
            first = last;
        }
        lastMemberships_ = memberships_;
        lastEvents_ = events_;
        lastGroups_ = groups_;
        valid_ = true;
        return frame_;
    }
};
}
