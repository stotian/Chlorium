#pragma once
#include "SharedPrograms.hpp"
#include "LiveGroups.hpp"
#include <Geode/Geode.hpp>
#include <algorithm>
#include <bit>
#include <cstring>
#include <unordered_map>
#include <unordered_set>

namespace chlorium::research::sharedmoves {
// Numeric identities only. No CCObject pointer from an earlier call is ever
// dereferenced. Read the UID from a live list or the current batch instead.
class MovementFrame {
    using State = mixedprogram::State;
    using Key = liveprogram::Key;
    struct List {
        unsigned uid=0, first=0, count=0, group=0;
        bool eligible=false;
    };
    struct Slot {
        std::uintptr_t address=0;
        unsigned generation=0, index=0;
    };
    static constexpr unsigned tableSize=actorLimit*2;
    static_assert(std::has_single_bit(tableSize) && sizeof(void*)==8);
    std::array<Slot,tableSize> slots_{};
    unsigned generation_=1;
    std::unordered_map<std::uintptr_t,List> lists_;
    std::unordered_set<std::uintptr_t> atlases_;
    std::vector<std::uintptr_t> members_;
    std::vector<unsigned> selected_;
    std::vector<Key> keys_;
    std::vector<State> seeds_;
    Programs programs_;
    unsigned compared_=0;

    unsigned locate(std::uintptr_t address) const noexcept {
        auto i=unsigned((address*0x9e3779b97f4a7c15ULL) >> (64-std::bit_width(tableSize-1)));
        while(slots_[i].generation==generation_ && slots_[i].address!=address)
            i=(i+1)&(tableSize-1);
        return i;
    }

    void addActor(GameObject* object) {
        const auto address=reinterpret_cast<std::uintptr_t>(object);
        auto& slot=slots_[locate(address)];
        if(slot.generation!=generation_) {
            if(object->m_objectType!=GameObjectType::Decoration ||
               !object->m_pobBatchNode || !object->m_pobTextureAtlas) return;
            if(keys_.size()>=actorLimit) throw std::length_error("R80 active decorations");
            slot={address,generation_,unsigned(keys_.size())};
            keys_.emplace_back(address,object->m_uID);
            State seed{};
            seed.position[0]=object->m_positionX;
            seed.position[1]=object->m_positionY;
            seed.flags=1u | (unsigned(object->m_tempOffsetXRelated!=0)<<1);
            seeds_.push_back(seed);
            atlases_.insert(reinterpret_cast<std::uintptr_t>(object->m_pobTextureAtlas));
        } else if(keys_[slot.index].second!=object->m_uID) {
            throw std::invalid_argument("R80 recycled actor");
        }
        selected_.push_back(slot.index);
    }
public:
    void begin() {
        if(++generation_==0) { slots_.fill({});generation_=1; }
        programs_.reset();
        lists_.clear();atlases_.clear();members_.clear();
        keys_.clear();seeds_.clear();compared_=0;
    }

    void observe(cocos2d::CCArray* objects,double dx,double dy,Stats& stats) {
        if(!objects || !objects->data) throw std::invalid_argument("R80 missing move list");
        const unsigned n=objects->data->num;
        if(!n) return;
        auto* const current=objects->data->arr;
        if(!current || n>objects->data->max || n>membershipLimit || n>workLimit-compared_ ||
           !mixedprogram::fixtureFp(_mm_getcsr()))
            throw std::invalid_argument("R80 invalid movement input");
        compared_+=n;
        const auto key=reinterpret_cast<std::uintptr_t>(objects);
        if(lists_.size()>=groupLimit && !lists_.contains(key)) throw std::length_error("R80 live move lists");
        auto& list=lists_[key];
        if(list.uid==objects->m_uID && list.count==n &&
           !std::memcmp(members_.data()+list.first,current,std::size_t(n)*sizeof(*current))) {
            ++stats.reusedLists;
        } else {
            if(n>membershipLimit-members_.size()) throw std::length_error("R80 move list changes");
            list={objects->m_uID,unsigned(members_.size()),n,0,false};
            members_.resize(members_.size()+n);
            std::memcpy(members_.data()+list.first,current,std::size_t(n)*sizeof(*current));
            selected_.clear();
            // Match GD's stop at the first null. Duplicate references survive.
            for(unsigned i=0;i<n && current[i];++i) addActor(static_cast<GameObject*>(current[i]));
            if(!selected_.empty()) {
                list.group=programs_.addGroup(selected_);
                list.eligible=true;
            }
        }
        if(!list.eligible) return;
        mixedprogram::Command command{};
        command.delta[0]=dx;command.delta[1]=dy;
        programs_.append(list.group,command);
        ++stats.capturedMoves;
    }

    bool affects(const cocos2d::CCTextureAtlas* atlas) const {
        return atlases_.contains(reinterpret_cast<std::uintptr_t>(atlas));
    }
    unsigned find(const cocos2d::CCSprite* sprite) const noexcept {
        const auto& slot=slots_[locate(reinterpret_cast<std::uintptr_t>(sprite))];
        if(slot.generation!=generation_ || keys_[slot.index].second!=sprite->m_uID) return actorLimit;
        return slot.index;
    }
    const liveprogram::Frame& compile() {
        const auto& frame=programs_.compile(unsigned(keys_.size()));
        for(unsigned i=0;i<seeds_.size();++i)
            seeds_[i].flags=(seeds_[i].flags&0xffffu) | (programs_.classFor(i)<<16);
        return frame;
    }
    std::span<const Key> keys() const noexcept { return keys_; }
    std::span<const State> seeds() const noexcept { return seeds_; }
    bool reused() const noexcept { return programs_.reused(); }
    unsigned operations() const noexcept { return programs_.operations(); }
};
}
