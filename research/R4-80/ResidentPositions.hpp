#pragma once
#include "SharedPrograms.hpp"
#include "../R4-78/CanonicalWrite.hpp"
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <memory>

namespace chlorium::research::sharedmoves {
// A rendering projection only. Gameplay stamps, section callbacks and last
// positions remain owned by the original moveObjects call.
class ResidentPositions {
    using State = mixedprogram::State;
    using Key = liveprogram::Key;
    using Delta = std::array<double,2>;
    using Dispatch = void(APIENTRY*)(GLuint,GLuint,GLuint);
    static_assert(sizeof(Delta)==16);
    std::shared_ptr<gl::ContextEpoch<>> context_;
    GLuint shader_=0, buffers_[4]{};
    GLint count_=-1, step_=-1;
    Dispatch dispatch_=nullptr;
    std::vector<Key> keys_;
    std::vector<State> actual_;
    std::vector<Delta> deltas_;
    bool ready_=false;

    void release() noexcept {
        if(!context_ || !context_->isCurrent()) return;
        glDeleteBuffers(4,buffers_);
        if(shader_) glDeleteProgram(shader_);
    }
    void upload(unsigned lane,std::span<const std::byte> bytes){
        using namespace canonicaldraw;
        glBindBuffer(storage,buffers_[lane]);
        glBufferData(storage,bytes.size(),bytes.data(),GL_DYNAMIC_DRAW);
        GLint64 allocated=-1;
        glGetBufferParameteri64v(storage,GL_BUFFER_SIZE,&allocated);
        check(allocated==GLint64(bytes.size()),"R80 storage allocation");
        uploadBytes+=bytes.size();
    }

    void reconcile(std::span<const Key> keys,std::span<const State> seeds,bool retained) {
        using namespace canonicaldraw;
        if(!retained || actual_.size()!=seeds.size() || keys_.size()!=keys.size()){
            upload(0,std::as_bytes(seeds));
            seedWrites+=seeds.size();
            return;
        }
        // A checkpoint, an unobserved writer, a different class or address
        // reuse can invalidate one pose without invalidating the whole stream.
        auto changed=[&](std::size_t n) {
            return keys_[n]!=keys[n] || std::memcmp(&actual_[n],&seeds[n],sizeof(State));
        };
        glBindBuffer(storage,buffers_[0]);
        unsigned writes=0;
        for(std::size_t i=0;i<seeds.size();){
            if(!changed(i)){++retainedSeeds;++i;continue;}
            const auto first=i++;
            while(i<seeds.size() && changed(i))++i;
            // Avoid an unbounded sequence of tiny driver calls on roster churn.
            if(++writes==16) i=seeds.size();
            const auto bytes=(i-first)*sizeof(State);
            glBufferSubData(storage,first*sizeof(State),bytes,seeds.data()+first);
            seedWrites+=i-first;
            uploadBytes+=bytes;
        }
    }
public:
    std::uint64_t uploadBytes=0, seedWrites=0, retainedSeeds=0, dispatches=0, retainedPlans=0;
    explicit ResidentPositions(const std::filesystem::path& shader) {
        using namespace canonicaldraw;
        HostState preserve;
        context_=gl::acquireContextEpoch();
        ComputeLease lease(context_);
        try {
            shader_=canonicaldraw::compile(shader);
            count_=glGetUniformLocation(shader_,"objectCount");
            step_=glGetUniformLocation(shader_,"firstStep");
            dispatch_=gl::currentProc<Dispatch>("glDispatchCompute");
            check(count_>=0 && step_>=0 && dispatch_,"R80 move shader interface");
            glGenBuffers(4,buffers_);
            for(auto id:buffers_) check(id!=0,"R80 buffer names");
        } catch(...) {release();throw;}
    }
    ~ResidentPositions(){canonicaldraw::HostState preserve;release();}
    ResidentPositions(const ResidentPositions&)=delete;
    ResidentPositions& operator=(const ResidentPositions&)=delete;
    GLuint buffer() const noexcept { return buffers_[0]; }
    void invalidate() noexcept { ready_=false; }
    std::span<const State> poses() const noexcept {return ready_?std::span<const State>(actual_):std::span<const State>{};}

    void advance(std::span<const Key> keys,std::span<const State> seeds,const liveprogram::Frame& frame,bool samePlan){
        using namespace canonicaldraw;
        HostState preserve;
        const bool retained=ready_;
        ready_=false;
        check(!seeds.empty() && seeds.size()<=actorLimit && keys.size()==seeds.size() &&
              !frame.indices.empty() && frame.indices.size()<=indexLimit && frame.ranges.size()<=seeds.size(),
              "R80 bounded pose association");
        check(mixedprogram::fixtureData(seeds,frame.commands,frame.ranges.size(),frame.indices,_mm_getcsr()) &&
              mixedprogram::fixtureRanges(frame.ranges,frame.indices,actorStepLimit),"R80 input validation");
        unsigned steps=0;
        for(auto range:frame.ranges) steps=std::max(steps,range[1]);
        check(steps!=0,"R80 nonempty schedule");
        deltas_.clear();
        deltas_.reserve(frame.commands.size());
        for(const auto& command:frame.commands){
            check(command.control[1]==0 && command.control[2]==0,"R80 move commands only");
            deltas_.push_back({command.delta[0],command.delta[1]});
        }

        ComputeLease lease(context_);
        reconcile(keys,seeds,retained);
        keys_.assign(keys.begin(),keys.end());
        actual_.resize(seeds.size());
        upload(1,std::as_bytes(std::span(deltas_)));
        if(!retained || !samePlan){
            upload(2,std::as_bytes(std::span(frame.ranges)));
            upload(3,std::as_bytes(std::span(frame.indices)));
        } else ++retainedPlans;
        glUseProgram(shader_);
        glUniform1ui(count_,unsigned(seeds.size()));
        glBindBufferBase(storage,0,buffers_[0]);
        glBindBufferBase(storage,1,buffers_[1]);
        glBindBufferBase(storage,2,buffers_[2]);
        glBindBufferBase(storage,4,buffers_[3]);
        for(unsigned start=0;start<steps;start+=64){
            glUniform1ui(step_,start);
            check(mixedprogram::fixtureFp(_mm_getcsr()),"R80 dispatch FP controls");
            dispatch_((unsigned(seeds.size())+63)/64,1,1);
            glMemoryBarrier(0x2000 | (start+64>=steps?GL_BUFFER_UPDATE_BARRIER_BIT:0));
            ++dispatches;
        }
        // Missing reads leave NaNs. The caller additionally requires exact XY
        // equality against each current native root at atlas admission.
        std::memset(actual_.data(),0xff,seeds.size_bytes());
        glBindBuffer(storage,buffers_[0]);
        glGetBufferSubData(storage,0,seeds.size_bytes(),actual_.data());
        for(std::size_t i=0;i<actual_.size();++i)
            check(std::isfinite(actual_[i].position[0]) && std::isfinite(actual_[i].position[1]) &&
                  actual_[i].flags==seeds[i].flags,"R80 resident pose readback");
        ready_=true;
    }
};
}
