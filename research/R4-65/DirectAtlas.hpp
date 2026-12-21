#pragma once
#include "DirectVertexPages.hpp"
#include "../../src/renderer/NativeVertexLease.hpp"
#include "../R4-59/NativeUploadDeferral.hpp"

namespace chlorium::research::directvertices {
class PartialDirtyRecovery {
    bool* dirty_=nullptr;
public:
    PartialDirtyRecovery(bool mirrorMayBeStale,bool& dirty,unsigned first,unsigned count,unsigned total){
        if(mirrorMayBeStale && continuous::retainPartialDirty(dirty,first,count,total))dirty_=&dirty;
    }
    ~PartialDirtyRecovery(){if(dirty_)*dirty_=true;}
    PartialDirtyRecovery(const PartialDirtyRecovery&)=delete;PartialDirtyRecovery& operator=(const PartialDirtyRecovery&)=delete;
};
// The caller pins native atlas/getter/bind callbacks and excludes foreign writers.
class DirectAtlas {
    struct HostState {unsigned fp=_mm_getcsr();DWORD error=GetLastError();~HostState(){_mm_setcsr(fp);SetLastError(error);}};
    DirectVertexPages pages_;
    bool finishPage(GLuint restore=0){
        const auto finished=pages_.finish([&]{if(restore)restoreNativeAttributes(restore);});
        if(!finished)++fenceFailures;
        return finished;
    }
    struct CanonicalBinding {
        GLint previous=0;
        bool changed=false;
        bool bindWritable(GLuint buffer,std::size_t required) {
            if(!glIsBuffer(buffer))return false;
            glGetIntegerv(GL_ARRAY_BUFFER_BINDING,&previous);
            changed=GLuint(previous)!=buffer;
            if(changed)glBindBuffer(GL_ARRAY_BUFFER,buffer);
            GLint mapped=-1,immutable=-1;
            GLint64 bytes=-1;
            glGetBufferParameteri64v(GL_ARRAY_BUFFER,GL_BUFFER_SIZE,&bytes);
            glGetBufferParameteriv(GL_ARRAY_BUFFER,GL_BUFFER_MAPPED,&mapped);
            glGetBufferParameteriv(GL_ARRAY_BUFFER,0x821f,&immutable);
            return !mapped && !immutable && bytes>=0 && std::uint64_t(bytes)>=required;
        }
        ~CanonicalBinding(){if(changed)glBindBuffer(GL_ARRAY_BUFFER,previous);}
    };
    static void restoreNativeAttributes(GLuint canonical){
        glBindBuffer(GL_ARRAY_BUFFER,canonical);
        glVertexAttribPointer(0,3,GL_FLOAT,GL_FALSE,24,nullptr);
        glVertexAttribPointer(1,4,GL_UNSIGNED_BYTE,GL_TRUE,24,reinterpret_cast<void*>(12));
        glVertexAttribPointer(2,2,GL_FLOAT,GL_FALSE,24,reinterpret_cast<void*>(16));
        glBindBuffer(GL_ARRAY_BUFFER,0);
    }
public:
    std::uint64_t fenceFailures=0,canonicalUploads=0,canonicalBytes=0;
    const auto& metrics()const{return pages_.metrics;}
    template<class Forward> bool draw(GLuint& canonical,bool& dirty,const void* quads,unsigned count,unsigned first,unsigned total,unsigned capacity,Forward&& native){
        GLuint owned=0;
        {
            HostState preserve;
            // A full dirty upload makes every logical quad CPU-authoritative; native handles partial stores.
            if(!dirty || !quads || !count || first || count!=total || total>capacity || count>16384 ||
               !canonical)return false;
            const auto bytes=std::size_t(count)*96;
            CanonicalBinding binding;
            owned=pages_.acquire({static_cast<const std::byte*>(quads),bytes},
                [&]{return binding.bindWritable(canonical,bytes);});
            if(!owned)return false;
            // Native consumers may read canonical storage without calling the atlas again.
#ifdef CHLORIUM_CANONICAL_GPU_COPY_R73
            if(!glCopyBufferSubData || owned==canonical){finishPage();return false;}
            GLint read=0,write=0;glGetIntegerv(GL_COPY_READ_BUFFER,&read);glGetIntegerv(GL_COPY_WRITE_BUFFER,&write);
            glBindBuffer(GL_COPY_READ_BUFFER,owned);glBindBuffer(GL_COPY_WRITE_BUFFER,canonical);
            glCopyBufferSubData(GL_COPY_READ_BUFFER,GL_COPY_WRITE_BUFFER,0,0,std::size_t(count)*96);
            glBindBuffer(GL_COPY_READ_BUFFER,read);glBindBuffer(GL_COPY_WRITE_BUFFER,write);
#else
            glBufferSubData(GL_ARRAY_BUFFER,0,bytes,quads);
#endif
            ++canonicalUploads;canonicalBytes+=bytes;
        }
        bool finished=false;
        const auto original=canonical;
        {
        snapshot::NativeVertexLease lease(canonical,dirty,
#ifdef CHLORIUM_CANONICAL_GPU_COPY_R73
            canonical
#else
            owned
#endif
        );
        struct Finish {
            DirectAtlas* adapter;GLuint canonical;bool& finished;
            ~Finish(){
#ifdef CHLORIUM_CANONICAL_GPU_COPY_R73
                finished=adapter->finishPage();
#else
                finished=adapter->finishPage(canonical);
#endif
            }
        }finish{this,original,finished};
        native();
        }
        // Native already ran. Never replay it on a post-draw failure, but force
        // the next native upload if context validation or fencing failed.
        dirty=!finished;return true;
    }
};
}
