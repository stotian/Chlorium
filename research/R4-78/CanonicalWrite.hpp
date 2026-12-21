#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#ifndef __glew_h__
#include <GL/glew.h>
#endif
#include "ComputeLease.hpp"
#ifdef CHLORIUM_RESIDENT_GROUPS_GD2091
#include "../R4-80/RetainedInputs.hpp"
#endif
#include "../R4-75/Admission.hpp"
#include "../R4-77/ParameterClasses.hpp"
#include <algorithm>
#include <array>
#include <bitset>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <utility>
namespace chlorium::research::canonicaldraw {
using State=mixedprogram::State;using Row=rootgeometry::Row;using Quad=snapshot::NativeQuadState;
inline GLuint compile(const std::filesystem::path& file){
    std::ifstream input(file);check(bool(input),"read canonical compute shader");std::string text((std::istreambuf_iterator<char>(input)),{});check(!text.empty() && text.size()<65536,"bounded canonical compute shader");
    const GLuint shader=glCreateShader(0x91b9);check(shader!=0,"canonical shader allocation");const char* source=text.c_str();glShaderSource(shader,1,&source,nullptr);glCompileShader(shader);GLint ok=0;glGetShaderiv(shader,GL_COMPILE_STATUS,&ok);
    if(!ok){glDeleteShader(shader);throw std::runtime_error("canonical shader compile");}const auto program=glCreateProgram();if(!program){glDeleteShader(shader);throw std::runtime_error("canonical program allocation");}
    glAttachShader(program,shader);glLinkProgram(program);glDeleteShader(shader);glGetProgramiv(program,GL_LINK_STATUS,&ok);if(!ok){glDeleteProgram(program);throw std::runtime_error("canonical program link");}return program;
}
class CanonicalWrite {
    std::shared_ptr<gl::ContextEpoch<>> context_;GLuint program_=0,buffers_[3]{};GLint count_=-1;using Dispatch=void(APIENTRY*)(GLuint,GLuint,GLuint);Dispatch dispatch_=nullptr;
    parameterclasses::Cache classes_;
    static constexpr std::size_t maxQuads = 16384;
#ifdef CHLORIUM_RESIDENT_GROUPS_GD2091
    static constexpr std::size_t maxSources = maxQuads;
    sharedmoves::RetainedInputs inputs_;
    GLuint candidate_=0;
    std::size_t candidateBytes_=0,verifiedSize_=0;
#else
    static constexpr std::size_t maxSources = 128;
#endif
    std::array<resident::Geometry,maxSources> geometry_;
    std::array<resident::Parameters,maxSources> parameters_;
    std::array<unsigned char,maxSources> admitted_;
    std::unique_ptr<std::byte[]> image_;
    std::size_t imageBytes_ = 0;

    // The logical prefix is always fully overwritten. Do not copy a previous
    // atlas when growing, or expose the unused tail of a larger allocation.
    void reserveImage(std::size_t bytes) {
        if(bytes<=imageBytes_) return;
        const auto capacity=std::min(maxQuads*sizeof(Quad),std::max(bytes,2*imageBytes_));
        image_=std::make_unique_for_overwrite<std::byte[]>(capacity);
        imageBytes_=capacity;
    }

    // The first byte is the low byte of TL.x on the pinned little-endian ABI.
    // XOR is its own inverse, including for signed zero and NaN payloads.
    static_assert(sizeof(Quad)==96 && offsetof(Quad,corners)==0 && offsetof(snapshot::NativeQuadVertex,x)==0);
    void toggleMarkers(unsigned count) noexcept {
        for(unsigned i=0;i<count;++i)
            image_[geometry_[i].control[3]*sizeof(Quad)] ^= std::byte{1};
    }

    bool readMatches(std::span<const std::byte> native,unsigned count,bool marked) {
        std::memset(image_.get(),0xa5,native.size());
        // A missing GL read cannot match either the marked or final image.
        const auto probe=geometry_[0].control[3]*sizeof(Quad);
        image_[probe]=~native[probe];
        glGetBufferSubData(GL_ARRAY_BUFFER,0,native.size(),image_.get());
        if(marked) toggleMarkers(count);
        return std::memcmp(image_.get(),native.data(),native.size())==0;
    }
public:
    std::uint64_t committed=0,quads=0,verifiedBytes=0,failures=0,declines=0;
#ifdef CHLORIUM_RESIDENT_GROUPS_GD2091
    const auto& inputStats() const noexcept { return inputs_; }
    void invalidateInputs() noexcept { inputs_.invalidate();verifiedSize_=0; }
    bool currentContext() const noexcept { return context_ && context_->isCurrent(); }
    // R80 never writes markers into an atlas visible to a nested Cocos draw.
    // The caller rechecks its scene and atlas after private verification.
    bool publish(GLuint canonical,std::span<const Quad> native) noexcept {
        HostState preserve;
        const auto verified=std::exchange(verifiedSize_,0);
        const auto source=std::as_bytes(native);
        if(!verified || source.size()!=verified || !currentContext() || !canonical ||
           canonical==candidate_ || std::memcmp(image_.get(),source.data(),verified))return false;
        try {
            ComputeLease lease(context_);
            if(!glIsBuffer(canonical) || !glIsBuffer(candidate_) || !glCopyBufferSubData)return false;
            GLint mapped=-1,immutable=-1;GLint64 bytes=-1;
            glBindBuffer(GL_ARRAY_BUFFER,canonical);
            glGetBufferParameteriv(GL_ARRAY_BUFFER,GL_BUFFER_MAPPED,&mapped);
            glGetBufferParameteriv(GL_ARRAY_BUFFER,0x821f,&immutable);
            glGetBufferParameteri64v(GL_ARRAY_BUFFER,GL_BUFFER_SIZE,&bytes);
            if(mapped || immutable || bytes<0 || std::uint64_t(bytes)<verified)return false;
            // Both the generic SSBO and array bindings are restored by the lease.
            glBindBuffer(storage,candidate_);
            glCopyBufferSubData(storage,GL_ARRAY_BUFFER,0,0,verified);
            return readMatches(source,0,false);
        } catch(...) {return false;}
    }
#endif
#ifdef CHLORIUM_PRIVATE_CANONICAL_DRAW_CHECKS
    bool denyDispatch=false;
#endif
    explicit CanonicalWrite(const std::filesystem::path& shader){
        admitted_.fill(1);
        HostState preserve;check(wglGetCurrentContext()!=nullptr,"canonical context available");GLint major=0,minor=0;glGetIntegerv(GL_MAJOR_VERSION,&major);glGetIntegerv(GL_MINOR_VERSION,&minor);check(major>4 || (major==4 && minor>=4),"canonical compute requires GL4.4");
        context_=gl::acquireContextEpoch();check(bool(context_),"canonical context epoch");ComputeLease lease(context_);dispatch_=gl::currentProc<Dispatch>("glDispatchCompute");check(dispatch_!=nullptr,"canonical dispatch available");
        try{program_=compile(shader);count_=glGetUniformLocation(program_,"objectCount");check(count_>=0,"canonical shader interface");glGenBuffers(3,buffers_);check(buffers_[0] && buffers_[1] && buffers_[2],"canonical input buffers");}
        catch(...){if(context_->isCurrent()){glDeleteBuffers(3,buffers_);if(program_)glDeleteProgram(program_);}throw;}
    }
    ~CanonicalWrite(){HostState preserve;if(context_ && context_->isCurrent()){
#ifdef CHLORIUM_RESIDENT_GROUPS_GD2091
        if(candidate_)glDeleteBuffers(1,&candidate_);
#endif
        glDeleteBuffers(3,buffers_);if(program_)glDeleteProgram(program_);}}
    // Diagnostic only: poison/verify before the caller forwards the native draw exactly once.
    // On false, the caller must leave dirty=true and execute the complete native upload/draw.
    bool prepare(GLuint canonical,GLuint residentState,std::span<const Quad> native,std::span<const State> states,std::span<const Row* const> rows,std::span<const unsigned> poseSlots)noexcept{
        HostState preserve;try{
#ifdef CHLORIUM_RESIDENT_GROUPS_GD2091
            verifiedSize_=0;
#endif
            if(!context_ || !context_->isCurrent() || !canonical || !residentState || native.empty() || native.size()>maxQuads || states.empty() || states.size()>maxSources || rows.empty() || rows.size()>maxSources || rows.size()!=poseSlots.size()){++declines;return false;}
            std::bitset<maxQuads> targets;
            unsigned count=0;
            for(unsigned i=0;i<rows.size();++i){
                check(rows[i]!=nullptr,"canonical source row");
                const auto& row=*rows[i];
                const auto target=row.source.atlasIndex;
                auto& g=geometry_[count];
                const auto admission=rootgeometry::encodeNativeRow(row,states,poseSlots[i],g,parameters_[count]);
                if(!admission.accepted) continue;
                if(target>=native.size() || targets.test(target) || std::memcmp(&row.quad,&native[target],sizeof(Quad))){
                    ++declines;return false;
                }
                targets.set(target);
                g.control[3]=target;
                ++count;
            }
            if(!count){++declines;return false;}
            ComputeLease lease(context_);if(!glIsBuffer(canonical) || !glIsBuffer(residentState)){++declines;return false;}
            glBindBuffer(GL_ARRAY_BUFFER,canonical);GLint mapped=0,immutable=0;GLint64 bytes=0;glGetBufferParameteriv(GL_ARRAY_BUFFER,GL_BUFFER_MAPPED,&mapped);glGetBufferParameteriv(GL_ARRAY_BUFFER,0x821f,&immutable);glGetBufferParameteri64v(GL_ARRAY_BUFFER,GL_BUFFER_SIZE,&bytes);
            if(mapped || immutable || bytes<0 || std::uint64_t(bytes)<native.size_bytes()){++declines;return false;}
            GLint64 rootBytes=0;GLint rootMapped=0;glBindBuffer(storage,residentState);glGetBufferParameteri64v(storage,GL_BUFFER_SIZE,&rootBytes);glGetBufferParameteriv(storage,GL_BUFFER_MAPPED,&rootMapped);
            if(rootMapped || rootBytes<0 || std::uint64_t(rootBytes)<states.size_bytes()){++declines;return false;}
            reserveImage(native.size_bytes());
            const auto& classes=classes_.update({parameters_.data(),count},{admitted_.data(),count});
#ifdef CHLORIUM_RESIDENT_GROUPS_GD2091
            auto upload=[&](unsigned buffer,unsigned binding,const auto values){
                inputs_.upload(buffers_[buffer],binding,values);
            };
#else
            auto upload=[&](unsigned buffer,unsigned binding,const auto values){glBindBuffer(storage,buffers_[buffer]);glBufferData(storage,values.size_bytes(),values.data(),GL_DYNAMIC_DRAW);GLint64 allocated=0;glGetBufferParameteri64v(storage,GL_BUFFER_SIZE,&allocated);check(allocated==GLint64(values.size_bytes()),"canonical input storage");glBindBufferBase(storage,binding,buffers_[buffer]);};
#endif
            upload(0,1,std::span<const resident::Geometry>(geometry_.data(),count));upload(1,2,std::span<const resident::Parameters>(classes.values));upload(2,5,std::span<const unsigned>(classes.slots));
            const auto source=std::as_bytes(native);
            std::memcpy(image_.get(),source.data(),source.size());
            toggleMarkers(count);
#ifdef CHLORIUM_RESIDENT_GROUPS_GD2091
            if(!candidate_)glGenBuffers(1,&candidate_);
            check(candidate_ && candidate_!=canonical,"R80 private output");
            const auto output=candidate_;
            glBindBuffer(GL_ARRAY_BUFFER,output);
            if(candidateBytes_<source.size()){
                glBufferData(GL_ARRAY_BUFFER,source.size(),nullptr,GL_DYNAMIC_DRAW);
                GLint64 allocated=-1;
                glGetBufferParameteri64v(GL_ARRAY_BUFFER,GL_BUFFER_SIZE,&allocated);
                check(allocated==GLint64(source.size()),"R80 private output storage");
                candidateBytes_=source.size();
            }
#else
            const auto output=canonical;
            glBindBuffer(GL_ARRAY_BUFFER,output);
#endif
            glBufferSubData(GL_ARRAY_BUFFER,0,source.size(),image_.get());
            if(!readMatches(source,count,true)){++failures;return false;}
            glUseProgram(program_);glBindBufferBase(storage,0,residentState);glBindBufferBase(storage,3,output);glUniform1ui(count_,count);glMemoryBarrier(0x2000);
#ifdef CHLORIUM_PRIVATE_CANONICAL_DRAW_CHECKS
            if(!denyDispatch)
#endif
            dispatch_((count+63)/64,1,1);
            glMemoryBarrier(0x2001|GL_BUFFER_UPDATE_BARRIER_BIT);
            if(!readMatches(source,count,false)){++failures;return false;}
#ifdef CHLORIUM_RESIDENT_GROUPS_GD2091
            verifiedSize_=source.size();
#endif
            ++committed;quads+=count;verifiedBytes+=native.size_bytes();return true;
        }catch(...){++failures;return false;}
    }
};
}
