#pragma once
#include "CanonicalWrite.hpp"
#include "FrameProgram.hpp"
namespace chlorium::research::canonicaldraw {
class RootRuntime {
    std::shared_ptr<gl::ContextEpoch<>> context_;GLuint program_=0,buffers_[5]{};GLint count_=-1,prefix_=-1;using Dispatch=void(APIENTRY*)(GLuint,GLuint,GLuint);Dispatch dispatch_=nullptr;std::vector<State> initial_;
    void upload(unsigned lane,std::size_t bytes,const void* data) {
        glBindBuffer(storage,buffers_[lane]);
        glBufferData(storage,bytes,data,GL_DYNAMIC_DRAW);
        GLint64 allocated=-1;
        glGetBufferParameteri64v(storage,GL_BUFFER_SIZE,&allocated);
        check(allocated==GLint64(bytes),"live root storage size");
    }
public:
    RootRuntime(const std::filesystem::path& shader,std::span<const State> initial):initial_(initial.begin(),initial.end()){
        HostState preserve;check(!initial.empty() && initial.size()<=liveprogram::ActorIndex::limit,"bounded live root seed");context_=gl::acquireContextEpoch();check(bool(context_),"live root context");ComputeLease lease(context_);
        try{program_=compile(shader);count_=glGetUniformLocation(program_,"objectCount");prefix_=glGetUniformLocation(program_,"prefixCount");dispatch_=gl::currentProc<Dispatch>("glDispatchCompute");check(count_>=0 && prefix_>=0 && dispatch_,"live root shader interface");glGenBuffers(5,buffers_);for(auto id:buffers_)check(id!=0,"live root buffer names");
            upload(0,initial.size_bytes(),initial.data());
            upload(2,initial.size_bytes(),nullptr);}
        catch(...){if(context_->isCurrent()){glDeleteBuffers(5,buffers_);if(program_)glDeleteProgram(program_);}throw;}
    }
    ~RootRuntime(){HostState preserve;if(context_ && context_->isCurrent()){glDeleteBuffers(5,buffers_);if(program_)glDeleteProgram(program_);}}
    GLuint buffer()const{return buffers_[0];}
    std::vector<State> advance(const liveprogram::Frame& frame){
        HostState preserve;
        check(frame.ranges.size()==initial_.size(),"live root class count");
        check(mixedprogram::fixtureData(initial_,frame.commands,frame.ranges.size(),frame.indices,_mm_getcsr()),"live root bounded shader admission");
        check(mixedprogram::fixtureRanges(frame.ranges,frame.indices,8192),"live root whole range");
        unsigned steps=0;for(auto r:frame.ranges)steps=std::max(steps,r[1]);
        // The entire ordered range is admitted once, including chunk boundaries.
        // Only the offset, count and floating-point controls vary per dispatch.
        std::array<mixedprogram::Range,liveprogram::ActorIndex::limit> storageRanges;
        std::span ranges(storageRanges.data(),frame.ranges.size());
        std::vector<State> actual(initial_.size());
        ComputeLease lease(context_);
        const auto readCurrent = [&] {
            std::memset(actual.data(),0xa5,actual.size()*sizeof(State));
            glBindBuffer(storage,buffers_[0]);
            glGetBufferSubData(storage,0,actual.size()*sizeof(State),actual.data());
        };
        // A frame with no updates still verifies the resident state. No empty
        // command/index buffers or copy-only dispatch are needed.
        if(!steps) { readCurrent(); return actual; }
        upload(1,std::span(frame.commands).size_bytes(),frame.commands.data());
        upload(4,std::span(frame.indices).size_bytes(),frame.indices.data());
        glUseProgram(program_);
        glUniform1ui(count_,unsigned(initial_.size()));
        glUniform1ui(prefix_,unsigned(frame.commands.size()));
        glBindBufferBase(storage,1,buffers_[1]);
        glBindBufferBase(storage,4,buffers_[4]);
        for(unsigned start=0;start<steps;start+=64){
            for(unsigned i=0;i<ranges.size();++i){
                const auto r=frame.ranges[i];
                const auto first=std::min(start,r[1]);
                const mixedprogram::Range chunk{r[0]+first,std::min(64u,r[1]-first)};
                check(chunk[0]<=frame.indices.size() && chunk[1]<=frame.indices.size()-chunk[0] && chunk[1]<=64,"live root dispatch range");
                ranges[i]=chunk;
            }
            upload(3,ranges.size_bytes(),ranges.data());
            glBindBufferBase(storage,3,buffers_[3]);
            glBindBufferBase(storage,0,buffers_[0]);
            glBindBufferBase(storage,2,buffers_[2]);
            check(mixedprogram::fixtureFp(_mm_getcsr()),"live root bounded shader admission");
            dispatch_((unsigned(initial_.size())+63)/64,1,1);
            glMemoryBarrier(0x2000|GL_BUFFER_UPDATE_BARRIER_BIT);
            std::swap(buffers_[0],buffers_[2]);
        }
        readCurrent();
        return actual;
    }
};
}
