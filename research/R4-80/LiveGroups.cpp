#ifndef CHLORIUM_RESIDENT_GROUPS_GD2091
#error R80 is a separate, opt-in GD 2.2091 renderer
#endif
#include <Geode/Geode.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/MenuLayer.hpp>
#include <fstream>
#include <Geode/cocos/platform/win32/CCGL.h>
#include "MovementFrame.hpp"
#include "DrawCost.hpp"
#include "ResidentPositions.hpp"
#include "../R4-75/GameGeometry.hpp"
#include <atomic>
#include <exception>
#include <memory>

using namespace geode::prelude;
static_assert(GEODE_COMP_GD_VERSION==22091 && sizeof(void*)==8);
static_assert(sizeof(GameObject::m_positionX)==8 && sizeof(GameObject::m_positionY)==8);
extern "C" __declspec(dllexport) const char chloriumResidentGroupsIdentity[]="CHLORIUM_RESIDENT_GROUPS_GD2091";

namespace chlorium::research::sharedmoves {
namespace {
using canonicaldraw::HostState;
std::atomic<DWORD> ownerThread{0};
std::atomic<std::uint64_t> sceneRevision{1};
thread_local unsigned atlasDepth=0;
Stats stats;

struct Session {
    bool inside=false, active=false, moving=false, preparing=false, advanced=false, failed=false;
    bool deferredInvalidation=false;
    std::uintptr_t owner=0;
    unsigned uid=0;
    std::uint64_t revision=0;
    MovementFrame movement;
    std::unique_ptr<ResidentPositions> positions;
    std::unique_ptr<canonicaldraw::CanonicalWrite> writer;
    std::vector<rootgeometry::Row> rows;
    std::vector<const rootgeometry::Row*> pointers;
    std::vector<unsigned> slots;
    std::vector<snapshot::NativeQuadState> native;
    struct AtlasIdentity {
        std::uintptr_t source,texture;
        unsigned id,batchId,buffer,total,capacity;
        bool operator==(const AtlasIdentity&) const = default;
    } drawing{};

    static AtlasIdentity identity(CCTextureAtlas* atlas,CCSpriteBatchNode* batch) noexcept {
        return {reinterpret_cast<std::uintptr_t>(atlas->m_pQuads),reinterpret_cast<std::uintptr_t>(atlas->m_pTexture),
                atlas->m_uID,batch->m_uID,atlas->m_pBuffersVBO[0],atlas->m_uTotalQuads,atlas->m_uCapacity};
    }
    bool unchanged(CCTextureAtlas* atlas,CCSpriteBatchNode* batch) const noexcept {
        return active && atlas && batch && current() && batch->m_pobTextureAtlas==atlas && identity(atlas,batch)==drawing &&
            !std::memcmp(atlas->m_pQuads,native.data(),native.size()*sizeof(native[0]));
    }

    void invalidate() noexcept {
        if(preparing){deferredInvalidation=true;return;}
        deferredInvalidation=false;
        if(positions) positions->invalidate();
        if(writer) writer->invalidateInputs();
    }
    void refuse() noexcept {
        if(active) ++stats.refusedFrames;
        active=false;
        invalidate();
    }
    bool current() const noexcept {
        const auto play=PlayLayer::get();
        return play && reinterpret_cast<std::uintptr_t>(play)==owner && play->m_uID==uid &&
            revision==sceneRevision.load(std::memory_order_acquire);
    }
    void begin(bool permitted) {
        active=advanced=false;
        auto* play=PlayLayer::get();
        if(!permitted || !play || !Mod::get()->getSettingValue<bool>("enabled")){
            invalidate();owner=0;return;
        }
        if(!current()) {
            invalidate();
            if(failed){positions.reset();writer.reset();}
            ++stats.invalidations;
            owner=reinterpret_cast<std::uintptr_t>(play);
            uid=play->m_uID;
            revision=sceneRevision.load(std::memory_order_acquire);
            failed=false;
        }
        if(writer && wglGetCurrentContext() && !writer->currentContext()) {
            positions.reset();writer.reset();failed=false;
            ++stats.invalidations;
        }
        if(failed)return;
        movement.begin();
        ++stats.frames;
        active=true;
    }
    void advance() {
        cost::Timer advanceCost(cost::counters.advance);
        const auto& program=movement.compile();
        if(!positions || !writer) {
            const auto path=std::filesystem::path(Mod::get()->getResourcesDir().native());
            canonicaldraw::check(!path.empty(),"R80 shader directory");
            // Construct both successfully before publishing either owner.
            auto output=std::make_unique<canonicaldraw::CanonicalWrite>(path/"r80-canonical.comp");
            auto next=std::make_unique<ResidentPositions>(path/"r80-advance.comp");
            positions=std::move(next);writer=std::move(output);
        }
        if(!positions->submit(movement.keys(),movement.seeds(),program,movement.reused())){
            ++stats.poseBusy;refuse();return;
        }
        if(!active || !current() || !writer->currentContext()){refuse();return;}
        advanced=true;
        ++stats.advances;
        stats.actors+=movement.keys().size();
        stats.classes+=program.ranges.size();
        stats.indices+=program.indices.size();
        stats.operations+=movement.operations();
        stats.seedWrites=positions->seedWrites;
        stats.retainedSeeds=positions->retainedSeeds;
        stats.retainedPlans=positions->retainedPlans;
        stats.dispatches=positions->dispatches;
        stats.rootUploadBytes=positions->uploadBytes;
    }
    Draw draw(CCTextureAtlas* atlas,CCSpriteBatchNode* batch) {
        if(!movement.affects(atlas))return Draw::inactive;
        // No late compute on the critical draw path. A visit outside the
        // captured play layer or a missing context simply keeps Cocos in charge.
        if(!advanced){++stats.unsubmittedDraws;return Draw::inactive;}
        drawing=identity(atlas,batch);
        if(!drawing.source || !drawing.buffer || !drawing.total || drawing.total>actorLimit ||
           drawing.total>drawing.capacity || batch->m_pobTextureAtlas!=atlas)return Draw::native;
        // Check the ticket before walking descendants or copying an atlas.
        // A late ticket still invalidates the entire frame, never waits.
        if(positions->poses().empty()){
            if(!positions->collect(movement.seeds())){
                ++stats.poseLate;refuse();return Draw::native;
            }
            ++stats.poseReady;
            if(!active || !current() || !writer->currentContext() ||
               batch->m_pobTextureAtlas!=atlas || identity(atlas,batch)!=drawing){
                refuse();return Draw::native;
            }
        }
        const auto poses=positions->poses();
        auto* descendants=batch->getDescendants();
        if(!descendants || !descendants->data || !descendants->data->arr ||
           descendants->data->num>descendants->data->max || descendants->data->num>membershipLimit)
            return Draw::inactive;
        rows.clear();pointers.clear();slots.clear();
        for(unsigned i=0;i<descendants->data->num;++i) {
            auto* sprite=static_cast<CCSprite*>(descendants->data->arr[i]);
            if(!sprite) continue;
            const auto slot=movement.find(sprite);
            if(slot==actorLimit || sprite->m_pobBatchNode!=batch || sprite->m_pobTextureAtlas!=atlas) continue;
            auto* object=static_cast<GameObject*>(sprite);
            if(object->m_objectType!=GameObjectType::Decoration) continue;
            if(rows.size()>=actorLimit){refuse();return Draw::native;}
            mixedprogram::State observed{};
            observed.position[0]=object->m_positionX;
            observed.position[1]=object->m_positionY;
            // Other writers (Area, Follow) keep the native quad. Avoid
            // building geometry for positions we already know cannot match.
            if(slot>=poses.size() || std::memcmp(observed.position,poses[slot].position,16)){
                ++stats.positionDeclines;continue;
            }
            auto captured=rootgeometry::capture(object,observed,unsigned(stats.frames),0);
            if(!captured.supported || !captured.row.source.quadMatches) continue;
            rows.push_back(captured.row);
            slots.push_back(slot);
        }
        if(rows.empty() || !active)return Draw::inactive;
        // No live descendant or mutable Cocos array crosses a GL operation.
        native.resize(drawing.total);
        std::memcpy(native.data(),atlas->m_pQuads,native.size()*sizeof(native[0]));
        if(!unchanged(atlas,batch)){refuse();return Draw::native;}
        pointers.reserve(rows.size());
        for(const auto& row:rows)pointers.push_back(&row);
        const auto errors=writer->failures;
        const auto ok=[&]{
            cost::Timer timer(cost::counters.prepare);
            return writer->prepare(drawing.buffer,positions->buffer(),native,poses,pointers,slots);
        }();
        stats.inputUploadBytes=writer->inputStats().uploadedBytes;
        stats.inputReuseBytes=writer->inputStats().reusedBytes;
        stats.verifiedQuads=writer->quads;
        stats.verifiedBytes=writer->verifiedBytes;
        if(!ok || !unchanged(atlas,batch)) {
            if(errors!=writer->failures) {++stats.failures;failed=true;refuse();}
            else if(ok || !current())refuse();
            writer->invalidateInputs();
            return Draw::native;
        }
        cost::Timer publishCost(cost::counters.publish);
        if(!writer->publish(drawing.buffer,native) || !unchanged(atlas,batch)) {
            ++stats.failures;refuse();return Draw::native;
        }
        return Draw::verified;
    }
} session;

struct MovementScope {
    bool entered=false;
    MovementScope(GJBaseGameLayer* layer,CCArray* objects,double dx,double dy) noexcept {
        HostState preserve;
        if(ownerThread.load(std::memory_order_acquire)!=GetCurrentThreadId()){
            sceneRevision.fetch_add(1,std::memory_order_release);return;
        }
        if(!session.active || layer!=static_cast<GJBaseGameLayer*>(PlayLayer::get()))return;
        if(!session.current() || session.moving || session.preparing || session.advanced) {
            session.refuse();return;
        }
        entered=session.moving=true;
        cost::Timer observeCost(cost::counters.observe);
        try { session.movement.observe(objects,dx,dy,stats); }
        catch(...) {session.refuse();}
    }
    ~MovementScope(){
        if(!entered)return;
        session.moving=false;
        if(std::uncaught_exceptions())session.refuse();
    }
};
}

FrameScope::FrameScope(bool onOwner,bool permitted) noexcept {
    if(!onOwner)return;
    HostState preserve;
    ownerThread.store(GetCurrentThreadId(),std::memory_order_release);
    if(session.inside){session.refuse();return;}
    outer_=session.inside=true;
    try {session.begin(permitted);}
    catch(...) {session.refuse();}
}
FrameScope::~FrameScope(){
    if(!outer_)return;
    if(std::uncaught_exceptions())session.refuse();
    session.active=session.inside=false;
}
AtlasScope::AtlasScope() noexcept : nested(atlasDepth++!=0) {
    if(nested)sceneRevision.fetch_add(1,std::memory_order_release);
}
AtlasScope::~AtlasScope(){--atlasDepth;}

template<class Work>
static Draw guarded(Work&& work) noexcept {
    HostState preserve;
    if(ownerThread.load(std::memory_order_acquire)!=GetCurrentThreadId() || !session.active)
        return Draw::inactive;
    if(session.moving || session.preparing || !session.current()){
        session.refuse();return Draw::native;
    }
    session.preparing=true;
    struct Clear { ~Clear(){
        session.preparing=false;
        if(session.deferredInvalidation)session.invalidate();
    } } clear;
    try {return work();}
    catch(const std::length_error&) {session.refuse();}
    catch(const std::invalid_argument&) {session.refuse();}
    catch(const std::exception& e) {
        session.failed=true;session.refuse();++stats.failures;
        try {log::warn("Chlorium R80 native fallback ({})",e.what());} catch(...) {}
    } catch(...) {
        session.failed=true;session.refuse();++stats.failures;
    }
    return Draw::native;
}
void submitVisit(GJBaseGameLayer* layer) noexcept {
    guarded([layer]{
        if(layer==static_cast<GJBaseGameLayer*>(PlayLayer::get()) && !session.advanced &&
           !session.movement.keys().empty() && wglGetCurrentContext())session.advance();
        return Draw::inactive;
    });
}
Draw prepare(CCTextureAtlas* atlas,CCSpriteBatchNode* batch) noexcept {
    const auto result=guarded([&]{return session.draw(atlas,batch);});
    if(result==Draw::native)++stats.nativeFallbacks;
    return result;
}
bool submitted(CCTextureAtlas* atlas,CCSpriteBatchNode* batch) noexcept {
    HostState preserve;
    if(!session.unchanged(atlas,batch) || atlas->m_bDirty || !session.writer->currentContext()){
        ++stats.rejectedDraws;session.refuse();return false;
    }
    ++stats.submitted;
    return true;
}
}

class $modify(ChloriumStartupPacing,MenuLayer) {
    bool init(){
        if(!MenuLayer::init())return false;
        static bool applied=false;
        if(applied || !Mod::get()->getSettingValue<bool>("enabled") ||
           !Mod::get()->getSettingValue<bool>("pacing-240") || !wglGetCurrentContext())return true;
        auto resolve=[](const char* name){
            const auto proc=wglGetProcAddress(name);
            const auto address=reinterpret_cast<std::uintptr_t>(proc);
            return address>3 && address!=UINTPTR_MAX?proc:nullptr;
        };
        auto put=reinterpret_cast<BOOL(WINAPI*)(int)>(resolve("wglSwapIntervalEXT"));
        auto get=reinterpret_cast<int(WINAPI*)()>(resolve("wglGetSwapIntervalEXT"));
        if(!put || !get)return true;
        applied=true;
        auto* app=CCApplication::sharedApplication();
        auto* gm=GameManager::get();
        LARGE_INTEGER freq{};
        QueryPerformanceFrequency(&freq);
        const auto state=[&]{
            return fmt::format("gd_vsync={} app_vsync={} swap={} cap={} timer_ticks={} frequency={}",
                gm->m_vsyncEnabled,app->getVerticalSyncEnabled(),get(),gm->m_customFPSTarget,
                app->m_nAnimationInterval.QuadPart,freq.QuadPart);
        };
        const auto before=state();
        gm->m_vsyncEnabled=false;
        app->toggleVerticalSync(false);
        gm->m_customFPSTarget=240.f;
        gm->setGameVariable("0116",true);
        gm->updateCustomFPS();
        app->setAnimationInterval(1.0/240.0);
        const bool ok=put(0) && get()==0;
        const auto after=state();
        if(!ok)log::warn("R80: driver did not confirm swap interval zero");
        try {
            std::ofstream out(std::filesystem::path(Mod::get()->getSaveDir().native())/"r80-pacing.txt");
            out<<"before "<<before<<"\nafter "<<after<<"\n";
        }catch(...){log::warn("R80: unable to write pacing report");}
        return true;
    }
};

class $modify(ChloriumSharedMoveCapture,GJBaseGameLayer) {
    void visit() {
        chlorium::research::sharedmoves::submitVisit(this);
        GJBaseGameLayer::visit();
    }
    void moveObjects(CCArray* objects,double dx,double dy,bool lockPlayerY) {
        chlorium::research::sharedmoves::MovementScope scope(this,objects,dx,dy);
        GJBaseGameLayer::moveObjects(objects,dx,dy,lockPlayerY);
    }
};
class $modify(ChloriumSharedMoveLifetime,PlayLayer) {
    void resetLevel(){
        chlorium::research::sharedmoves::sceneRevision.fetch_add(1,std::memory_order_release);
        PlayLayer::resetLevel();
    }
    void loadFromCheckpoint(CheckpointObject* checkpoint){
        chlorium::research::sharedmoves::sceneRevision.fetch_add(1,std::memory_order_release);
        PlayLayer::loadFromCheckpoint(checkpoint);
    }
};
extern "C" __declspec(dllexport) bool ChloriumReadDrawCostR80(
    chlorium::research::sharedmoves::cost::Counters* out,std::size_t size){
    using namespace chlorium::research::sharedmoves;
    if(!out || size!=sizeof(*out) || ownerThread.load()!=GetCurrentThreadId())return false;
    *out=cost::counters;return true;
}
extern "C" __declspec(dllexport) bool ChloriumReadResidentGroupsR80(
    chlorium::research::sharedmoves::Stats* out,std::size_t size) {
    using namespace chlorium::research::sharedmoves;
    if(!out || size!=sizeof(*out) || ownerThread.load()!=GetCurrentThreadId())return false;
    *out=stats;return true;
}
