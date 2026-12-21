#pragma once
#include "../R4-72/TraceAdapter.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>
namespace chlorium::research::liveprogram {
using State=mixedprogram::State;using Command=mixedprogram::Command;using Row=rotationtrace::Row;using Key=std::pair<std::uint64_t,unsigned>;using Range=mixedprogram::Range;
// At most 128 roots. Hash the address first so unrelated descendants do not
// require a sprite field read. Address reuse still requires an exact UID match.
class ActorIndex {
    struct Entry { std::uint64_t address; unsigned uid, item; };
    std::array<Entry, 256> table_{};
    unsigned size_ = 0;
    static unsigned bucket(std::uint64_t address) noexcept {
        return unsigned((address * 0x9e3779b97f4a7c15ULL) >> 56);
    }
public:
    static constexpr unsigned limit = 128;
    static constexpr unsigned char missing = 255;
    unsigned size() const noexcept { return size_; }
    template<class ReadUid>
    unsigned char find(std::uint64_t address, ReadUid readUid) const {
        auto i = bucket(address);
        while (table_[i].item) {
            const auto& entry = table_[i];
            if (entry.address == address && entry.uid == readUid())
                return static_cast<unsigned char>(entry.item - 1);
            i = (i + 1) & 255u;
        }
        return missing;
    }
    unsigned char find(Key key) const {
        return find(key.first, [key] { return key.second; });
    }
    bool insert(Key key, unsigned slot) {
        auto i = bucket(key.first);
        while (table_[i].item) {
            if (table_[i].address == key.first && table_[i].uid == key.second) return false;
            i = (i + 1) & 255u;
        }
        if (slot != size_ || size_ >= limit) throw std::invalid_argument("bounded live actors");
        table_[i] = {key.first, key.second, slot + 1};
        ++size_;
        return true;
    }
};
struct Roster {std::vector<Key> keys;std::vector<State> initial;ActorIndex slots;};
struct Frame {std::vector<Command> commands;std::vector<Range> ranges;std::vector<unsigned> indices;std::vector<State> expected;};
inline std::span<const Row> rowsForFrame(const rotationtrace::History& history,unsigned frame){
    const auto rows=history.view();
    const auto first=std::lower_bound(rows.begin(),rows.end(),frame,[](const Row& row,unsigned value){return row.frame<value;});
    const auto last=std::upper_bound(first,rows.end(),frame,[](unsigned value,const Row& row){return value<row.frame;});
    return {first,static_cast<std::size_t>(last-first)};
}
inline Roster seed(const rotationtrace::History& rows,unsigned frame){
    if(rows.size()>65536)throw std::invalid_argument("bounded live seed rows");
    Roster roster;
    for (const auto& row : rowsForFrame(rows, frame)) {
        if (!row.closed) continue;
        const Key key{row.address, row.uid};
        const auto slot = unsigned(roster.keys.size());
        if (!roster.slots.insert(key, slot)) continue;
        roster.keys.push_back(key);
        auto state = row.before;
        state.flags |= slot << 16;
        roster.initial.push_back(state);
    }
    return roster;
}
inline Frame compile(const rotationtrace::History& rows,unsigned frame,const Roster& roster,std::span<const State> previous,std::vector<unsigned char>& disabled){
    const auto count=roster.keys.size();
    if(rows.size()>65536 || !count || count!=roster.slots.size() || roster.initial.size()!=count || previous.size()!=count || disabled.size()!=count)
        throw std::invalid_argument("bounded live frame association");
    Frame out;out.expected.assign(previous.begin(),previous.end());out.ranges.resize(count);
    for(unsigned i=0;i<count;++i)
        if(disabled[i]>1 || roster.slots.find(roster.keys[i])!=i)
            throw std::invalid_argument("unique live actor identities");
    const std::array<Range,1> range{{{0,1}}};const std::array<unsigned,1> index{0};
    const auto frameRows=rowsForFrame(rows,frame);
    // Cache each row's slot once. 255 denotes an identity outside the roster.
    std::vector<unsigned char> rowSlots(frameRows.size());
    std::array<unsigned,ActorIndex::limit> lengths{};
    for(std::size_t n=0;n<frameRows.size();++n){
        const auto& row=frameRows[n];
        const auto slot = rowSlots[n] = roster.slots.find({row.address,row.uid});
        if (slot == ActorIndex::missing) continue;
        ++lengths[slot];
        auto& prior=out.expected[slot];
        if(row.closed!=1 || std::memcmp(prior.position,row.before.position,16) || std::memcmp(prior.offset,row.before.offset,8) || ((prior.flags^row.before.flags)&3u) || std::memcmp(row.before.offset,row.after.offset,8) || ((row.before.flags^row.after.flags)&3u) || !mixedprogram::fixtureInput({&row.before,1},{&row.command,1},range,index,row.controls))disabled[slot]=1;
        prior=row.after;
    }
    // Prefix sums reserve one contiguous range per enabled actor. Late invalidation
    // above excludes all of that actor's rows, including earlier valid rows.
    std::array<unsigned,ActorIndex::limit> cursor{};unsigned total=0;
    for(unsigned i=0;i<count;++i){
        const unsigned length=disabled[i]?0:lengths[i];
        if(length>8192)throw std::invalid_argument("bounded live actor program");
        out.ranges[i]={total,length};cursor[i]=total;total+=length;
    }
    out.indices.resize(total);
    for(std::size_t n=0;n<frameRows.size();++n){
        const unsigned slot=rowSlots[n];if(slot==ActorIndex::missing || disabled[slot])continue;
        const auto& command=frameRows[n].command;
        if(out.commands.empty() || std::memcmp(&out.commands.back(),&command,sizeof(Command)))out.commands.push_back(command);
        if(out.commands.size()>8192)throw std::invalid_argument("bounded live command table");
        out.indices[cursor[slot]++]=unsigned(out.commands.size()-1);
    }
    return out;
}
}
