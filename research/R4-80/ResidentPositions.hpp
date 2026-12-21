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
    using Storage = void(APIENTRY*)(GLenum,GLsizeiptr,const void*,GLbitfield);
    static_assert(sizeof(Delta)==16);
    std::shared_ptr<gl::ContextEpoch<>> context_;
    GLuint shader_=0, buffers_[4]{}, staging_=0;
    GLsync pending_=nullptr;
    std::byte* mapped_=nullptr;
    GLint count_=-1, step_=-1;
    Dispatch dispatch_=nullptr;
    std::vector<Key> keys_;
    std::vector<State> actual_;
    std::vector<Delta> deltas_;
    bool ready_=false;

    void release() noexcept {
        if(!context_ || !context_->isCurrent()) return;
        if(pending_) glDeleteSync(pending_);
        if(staging_) glDeleteBuffers(1,&staging_);
        glDeleteBuffers(4,buffers_);
        if(shader_) glDeleteProgram(shader_);
    }
    // The staging allocation stays private and mapped. Never inspect it or
    // recycle its storage until the fence for the previous copy has signalled.
    void createStaging() {
        using namespace canonicaldraw;
        const auto allocate=gl::currentProc<Storage>("glBufferStorage");
        check(allocate && glMapBufferRange && glCopyBufferSubData &&
              glFenceSync && glClientWaitSync && glDeleteSync,"R80 asynchronous pose support");
        glGenBuffers(1,&staging_);
        check(staging_!=0,"R80 staging name");
        glBindBuffer(GL_ARRAY_BUFFER,staging_);
        constexpr GLbitfield persistent=0x40,coherent=0x80;
        constexpr auto flags=GL_MAP_READ_BIT | GL_MAP_WRITE_BIT | persistent | coherent;
        constexpr GLsizeiptr size=actorLimit*sizeof(State);
        allocate(GL_ARRAY_BUFFER,size,nullptr,flags);
        GLint64 allocated=-1;
        glGetBufferParameteri64v(GL_ARRAY_BUFFER,GL_BUFFER_SIZE,&allocated);
        check(allocated==size,"R80 staging size");
        mapped_=static_cast<std::byte*>(glMapBufferRange(GL_ARRAY_BUFFER,0,size,flags));
        check(mapped_!=nullptr,"R80 staging map");
    }
    bool retire() {
        using namespace canonicaldraw;
        check(context_ && context_->isCurrent(),"R80 pose context");
        if(!pending_)return true;
        const auto status=glClientWaitSync(pending_,0,0);
        if(status==GL_TIMEOUT_EXPIRED)return false;
        check(status==GL_ALREADY_SIGNALED || status==GL_CONDITION_SATISFIED,"R80 pose fence");
        glDeleteSync(pending_);
        pending_=nullptr;
        return true;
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
            createStaging();
        } catch(...) {release();throw;}
    }
    ~ResidentPositions(){canonicaldraw::HostState preserve;release();}
    ResidentPositions(const ResidentPositions&)=delete;
    ResidentPositions& operator=(const ResidentPositions&)=delete;
    GLuint buffer() const noexcept { return buffers_[0]; }
    void invalidate() noexcept { ready_=false; }
    std::span<const State> poses() const noexcept {return ready_?std::span<const State>(actual_):std::span<const State>{};}

    bool submit(std::span<const Key> keys,std::span<const State> seeds,const liveprogram::Frame& frame,bool samePlan){
        using namespace canonicaldraw;
        HostState preserve;
        // A previous frame can be in flight if no qualifying atlas was drawn.
        // Its output must never be treated as this frame's validated poses.
        if(!retire())return false;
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
        // Missing copies leave NaNs. Use a separate coherent mapping so the
        // resident GPU state remains device-owned through all dispatches.
        check(context_->isCurrent(),"R80 pose copy context");
        std::memset(mapped_,0xff,seeds.size_bytes());
        glBindBuffer(storage,buffers_[0]);
        glBindBuffer(GL_ARRAY_BUFFER,staging_);
        glCopyBufferSubData(storage,GL_ARRAY_BUFFER,0,0,seeds.size_bytes());
        pending_=glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE,0);
        check(pending_!=nullptr,"R80 submit pose fence");
        // Give the driver the compute work before Cocos traverses the layer.
        // No glFinish or blocking wait on the drawing thread.
        glFlush();
        return true;
    }
    bool collect(std::span<const State> seeds) {
        using namespace canonicaldraw;
        HostState preserve;
        if(ready_)return true;
        check(pending_ && actual_.size()==seeds.size() && !seeds.empty(),"R80 pose ticket");
        if(!retire())return false;
        std::memcpy(actual_.data(),mapped_,seeds.size_bytes());
        for(std::size_t i=0;i<actual_.size();++i)
            check(std::isfinite(actual_[i].position[0]) && std::isfinite(actual_[i].position[1]) &&
                  actual_[i].flags==seeds[i].flags,"R80 resident pose readback");
        ready_=true;
        return true;
    }
};
}
