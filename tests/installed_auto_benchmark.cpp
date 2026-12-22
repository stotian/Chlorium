// Private one-shot profile. No global save hooks, input generation, collision
// changes, forced process termination or submission of a level result.
#include <Geode/Geode.hpp>
#include <Geode/modify/CCDisplayLinkDirector.hpp>
#include <Geode/modify/CCDirector.hpp>
#include <Geode/modify/CCEGLView.hpp>
#include <Geode/modify/CCSpriteBatchNode.hpp>
#include <Geode/modify/MenuLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/binding/LevelDownloadDelegate.hpp>
#include "../research/R4-80/LiveGroups.hpp"
#include "../research/R4-80/DrawCost.hpp"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <cstring>
#include <vector>

using namespace geode::prelude;
static_assert(GEODE_COMP_GD_VERSION==22091 && sizeof(void*)==8);
extern "C" __declspec(dllexport) const char installedGoalIdentity[]="CHLORIUM_INSTALLED_GOALS_2091";

namespace {
using Clock=std::chrono::steady_clock;
using Stats=chlorium::research::sharedmoves::Stats;
using ReadStats=bool(*)(Stats*,std::size_t);
using Costs=chlorium::research::sharedmoves::cost::Counters;
using ReadCosts=bool(*)(Costs*,std::size_t);
struct Goal{int level,fps,from,to;};
constexpr Goal goals[]{
#include "ChloriumFrameGoals.inc"
};
struct Frame {
    double percent=0,gameTime=0,interval=0,main=0,swap=0,update=0,visibility=0,area=0,draw=0;
    unsigned foreground=0,paused=0,dead=0,swaps=0;
    std::uint64_t submitted=0,late=0,ready=0,declines=0,failures=0;
    double preVisibility=0,move=0,command=0,sort=0,visit=0;
    Costs costs{};
};
double ms(Clock::time_point end,Clock::time_point start){
    return std::chrono::duration<double,std::milli>(end-start).count();
}
enum class Phase { dormant, menu, download, loaded, loading, playing, done };
Phase phase=Phase::dormant;
Goal goal{};
std::filesystem::path dir;
std::ofstream events;
Ref<GJGameLevel> source,copyLevel;
Ref<CCLabelBMFont> meter;
std::vector<Frame> samples;
Clock::time_point started,lastSwap;
unsigned menuId=0,stable=0,presses=0,resets=0,attempt=0;
int progress=-1;
bool setup=false,completed=false,reference=false;
double lastTime=0;
Stats previousStats{};
ReadStats readStats=nullptr;
ReadCosts readCosts=nullptr;
Costs previousCosts{};
Frame frame;
HWND window=nullptr;

void line(const std::string& data){
    events<<data<<'\n';
    events.flush();
}
bool focused(){
    return window && window==GetForegroundWindow() && IsWindowVisible(window) && !IsIconic(window);
}
bool own(PlayLayer* play){
    return play && copyLevel && play->m_level==copyLevel.data() &&
        play->m_level->m_levelID.value()==0 && play->m_level->m_dontSave;
}
void finish(const char* reason,PlayLayer* play=nullptr){
    if(phase==Phase::dormant || phase==Phase::done)return;
    phase=Phase::done;
    const bool ours=own(play);
    std::ofstream out(dir/"frames.csv");
    out<<"frame,percent,game_time,interval_ms,main_ms,swap_ms,update_ms,visibility_ms,area_ms,draw_ms,"
        "foreground,paused,dead,swaps,submitted,late,ready,declines,failures,"
        "pre_visibility_ms,move_ms,command_ms,sort_ms,visit_ms,qualify_ms,observe_ms,advance_ms,"
        "prepare_ms,publish_ms,batch_ms,atlas_ms,native_ms,atlas_calls,quads,dirty,dirty_bytes\n";
    unsigned n=0;
    for(const auto& f:samples){
        out<<fmt::format("{},{:.7f},{:.8f},{:.7f},{:.7f},{:.7f},{:.7f},{:.7f},{:.7f},{:.7f},{},{},{},{},{},{},{},{},{},",
            ++n,f.percent,f.gameTime,f.interval,f.main,f.swap,f.update,f.visibility,f.area,f.draw,
            f.foreground,f.paused,f.dead,f.swaps,f.submitted,f.late,f.ready,f.declines,f.failures);
        const auto& c=f.costs;
        out<<fmt::format("{:.6f},{:.6f},{:.6f},{:.6f},{:.6f},{:.6f},{:.6f},{:.6f},{:.6f},{:.6f},{:.6f},{:.6f},{:.6f},{},{},{},{}\n",
            f.preVisibility,f.move,f.command,f.sort,f.visit,c.qualify/1e6,c.observe/1e6,c.advance/1e6,
            c.prepare/1e6,c.publish/1e6,c.batch/1e6,c.atlas/1e6,c.native/1e6,c.calls,c.quads,c.dirty,c.bytes);
    }
    out.close();
    line(fmt::format("{{\"event\":\"end\",\"completed\":{},\"reason\":\"{}\",\"frames\":{},\"attempt\":{},\"deaths\":{},"
        "\"presses\":{},\"resets\":{},\"practice\":{}}}",completed && ours && out.good(),
        out.good()?reason:"write_failed",n,ours?int(play->m_attempts):0,frame.dead,presses,resets,ours && play->m_isPracticeMode));
    events.close();
    meter=nullptr;
    source=nullptr;
    std::vector<Frame>().swap(samples);
    // Only the unsaved copy created here may leave the level. Never quit GD.
    if(ours && play==PlayLayer::get())play->onQuit();
    copyLevel=nullptr;
}
class Download final: public LevelDownloadDelegate {
public:
    void releaseDelegate(){
        auto* manager=GameLevelManager::get();
        if(manager->m_levelDownloadDelegate==this)manager->m_levelDownloadDelegate=nullptr;
    }
    void levelDownloadFinished(GJGameLevel* level) override {
        releaseDelegate();
        if(phase!=Phase::download)return;
        if(!level || level->m_levelID.value()!=goal.level || level->m_levelString.empty()){
            finish("wrong_level");return;
        }
        source=level;
        std::uint64_t content=14695981039346656037ull;
        const auto text=std::string_view(level->m_levelString.data(),level->m_levelString.size());
        for(unsigned char c:text)content=(content^c)*1099511628211ull;
        line(fmt::format("{{\"event\":\"source\",\"level\":{},\"version\":{},\"bytes\":{},\"game_version\":{},\"fnv64\":\"{:016x}\",\"name\":{}}}",
            goal.level,level->m_levelVersion,level->m_levelString.size(),level->m_gameVersion,
            content,matjson::Value(std::string(level->m_levelName.c_str())).dump()));
        phase=Phase::loaded;
    }
    void levelDownloadFailed(int) override {
        releaseDelegate();
        if(phase==Phase::download)finish("download_failed");
    }
} download;

void arm(MenuLayer* menu){
    static bool checked=false;
    if(checked)return;
    checked=true;
    const auto id=std::getenv("CHLORIUM_INSTALLED_LEVEL");
    const auto token=std::getenv("CHLORIUM_INSTALLED_TOKEN");
    const auto mode=std::getenv("CHLORIUM_INSTALLED_MODE");
    if(!id || !token || !mode || std::strlen(token)!=32 ||
       std::strspn(token,"0123456789abcdef")!=32)return;
    for(auto g:goals)if(std::to_string(g.level)==id)goal=g;
    reference=std::string_view(mode)=="reference";
    if(!goal.level || (!reference && std::string_view(mode)!="r80"))return;
    dir=std::filesystem::path(Mod::get()->getSaveDir().native())/"measurements"/token;
    std::error_code ec;
    if(!std::filesystem::create_directories(dir,ec))return;
    events.open(dir/"events.jsonl");
    if(!events)return;
    line(fmt::format("{{\"event\":\"start\",\"level\":{},\"mode\":\"{}\"}}",goal.level,mode));
    menuId=menu->m_uID;
    started=Clock::now();
    phase=Phase::menu;
}
void beginLevel(){
    auto* level=GJGameLevel::create();
    if(!level){finish("no_level");return;}
    level->copyLevelInfo(source);
    level->m_levelID=0;
    level->m_dontSave=true;
    level->m_levelName=source->m_levelName;
    level->m_levelString=source->m_levelString;
    level->m_songID=source->m_songID;
    level->m_audioTrack=source->m_audioTrack;
    level->m_gameVersion=source->m_gameVersion;
    level->m_levelVersion=source->m_levelVersion;
    level->m_levelLength=source->m_levelLength;
    level->m_levelType=source->m_levelType;
    level->m_twoPlayerMode=source->m_twoPlayerMode;
    level->m_autoLevel=source->m_autoLevel;
    level->m_platformerSeed=source->m_platformerSeed;
    level->m_songIDs=source->m_songIDs;
    level->m_sfxIDs=source->m_sfxIDs;
    level->m_lowDetailModeToggled=false;
    level->m_disableShakeToggled=false;
    copyLevel=level;
    phase=Phase::loading;
    line("{\"event\":\"loading\"}");
    samples.reserve(240*120);
    auto* scene=PlayLayer::scene(level,false);
    if(!scene){finish("scene_failed");return;}
    CCDirector::get()->replaceScene(scene);
    CCDirector::get()->setNextDeltaTimeZero(true);
    started=Clock::now();
}

void menuTick(){
    if(Clock::now()-started>std::chrono::minutes(4)){
        download.releaseDelegate();finish("menu_timeout");return;
    }
    auto* scene=CCDirector::get()->getRunningScene();
    auto* menu=scene?scene->getChildByType<MenuLayer>(0):nullptr;
    if(!menu || menu->m_uID!=menuId || PlayLayer::get()){
        if(window){download.releaseDelegate();finish("menu_changed");}
        return;
    }
    if(!window)window=GetAncestor(WindowFromDC(wglGetCurrentDC()),GA_ROOT);
    if(!focused()){stable=0;return;}
    if(++stable<30)return;
    if(phase==Phase::menu){
        const auto mod=GetModuleHandleW(L"local.chlorium.dll");
        if(mod)readStats=reinterpret_cast<ReadStats>(GetProcAddress(mod,"ChloriumReadResidentGroupsR80"));
        if(mod)readCosts=reinterpret_cast<ReadCosts>(GetProcAddress(mod,"ChloriumReadDrawCostR80"));
        if(!readStats || !readStats(&previousStats,sizeof(previousStats)) || previousStats.version!=80){
            finish("r80_missing");return;
        }
        auto inventory=matjson::Value::array();
        for(auto* m:Loader::get()->getAllMods())if(m->isLoaded())inventory.push(m->getID());
        line(fmt::format("{{\"event\":\"mods\",\"loaded\":{}}}",inventory.dump(matjson::NO_INDENTATION)));
        auto* manager=GameLevelManager::get();
        phase=Phase::download;
        auto* saved=manager->getSavedLevel(goal.level);
        if(saved && !saved->m_levelString.empty())download.levelDownloadFinished(saved);
        else if(manager->m_levelDownloadDelegate)finish("download_delegate_busy");
        else {
            line("{\"event\":\"downloading\"}");
            manager->m_levelDownloadDelegate=&download;
            manager->downloadLevel(goal.level,false,0);
        }
        return;
    }
    if(phase==Phase::loaded)beginLevel();
}
void gameTick(Clock::time_point before,Clock::time_point after){
    auto* play=PlayLayer::get();
    if(!own(play)){finish("scene_changed");return;}
    if(phase==Phase::loading){
        if(after-started>std::chrono::seconds(90)){finish("setup_timeout",play);return;}
        auto* scene=CCDirector::get()->getRunningScene();
        auto* parent=play->getParent();
        while(parent && parent!=scene)parent=parent->getParent();
        if(!setup || !scene || !parent || !play->m_player1)return;
        if(!focused() || !wglGetCurrentContext()){finish("unfocused_at_start",play);return;}
        if(!readStats(&previousStats,sizeof(previousStats))){finish("missing_stats",play);return;}
        if(!readCosts || !readCosts(&previousCosts,sizeof(previousCosts))){finish("missing_costs",play);return;}
        attempt=play->m_attempts;
        line(fmt::format("{{\"event\":\"ready\",\"percent\":{},\"attempt\":{},\"id\":{},\"dont_save\":{},"
            "\"ldm\":{},\"shake_off\":{},\"objects\":{}}}",play->getCurrentPercent(),attempt,
            play->m_level->m_levelID.value(),play->m_level->m_dontSave,play->m_lowDetailMode,play->m_skipCameraShake,
            play->m_objects?play->m_objects->count():0));
        if(play->m_lowDetailMode || play->m_skipCameraShake){finish("detail_changed",play);return;}
        meter=CCLabelBMFont::create(reference?"CHLORIUM COCOS":"CHLORIUM R80","bigFont.fnt");
        if(meter){
            meter->setScale(.30f);meter->setAnchorPoint({1,0});
            meter->setPosition({CCDirector::get()->getWinSize().width-8,8});
            scene->addChild(meter,INT_MAX);
        }
        lastTime=play->m_gameState.m_totalTime;
        phase=Phase::playing;
        started=after;
        return;
    }
    frame.percent=play->getCurrentPercent();
    frame.gameTime=play->m_gameState.m_totalTime;
    frame.main=ms(after,before);
    frame.foreground=frame.foreground && focused();
    frame.paused=play->m_isPaused;
    frame.dead=play->m_player1->m_isDead ||
        (play->m_level->m_twoPlayerMode && play->m_player2 && play->m_player2->m_isDead);
    Stats now{};
    if(!readStats(&now,sizeof(now))){finish("missing_stats",play);return;}
    frame.submitted=now.submitted-previousStats.submitted;
    frame.late=now.poseLate-previousStats.poseLate;
    frame.ready=now.poseReady-previousStats.poseReady;
    frame.declines=now.positionDeclines-previousStats.positionDeclines;
    frame.failures=(now.failures-previousStats.failures)+(now.rejectedDraws-previousStats.rejectedDraws);
    previousStats=now;
    Costs c{};
    if(!readCosts(&c,sizeof(c))){finish("lost_costs",play);return;}
    const auto& p=previousCosts;
    frame.costs={c.qualify-p.qualify,c.observe-p.observe,c.advance-p.advance,c.prepare-p.prepare,
        c.publish-p.publish,c.batch-p.batch,c.atlas-p.atlas,c.native-p.native,c.calls-p.calls,
        c.quads-p.quads,c.dirty-p.dirty,c.bytes-p.bytes};
    previousCosts=c;
    samples.push_back(frame);
    if(frame.gameTime<lastTime || play->m_attempts!=attempt || resets || presses || play->m_isPracticeMode ||
       frame.paused || frame.dead || !frame.foreground || frame.swaps!=1 || !wglGetCurrentContext()){
        finish(frame.dead?"death":frame.paused?"paused":!frame.foreground?"focus_lost":presses?"input":
            resets?"reset":frame.swaps!=1?"swap_count":"interrupted",play);return;
    }
    lastTime=frame.gameTime;
    if(completed){finish("finish",play);return;}
    if(samples.size()>=160000 || after-started>std::chrono::minutes(10)){finish("timeout",play);return;}
    const int second=int(ms(after,started)/1000);
    if(second!=progress){
        progress=second;
        auto* app=CCApplication::sharedApplication();
        const auto proc=wglGetProcAddress("wglGetSwapIntervalEXT");
        const auto address=reinterpret_cast<std::uintptr_t>(proc);
        const auto interval=address>3 && address!=UINTPTR_MAX?reinterpret_cast<int(WINAPI*)()>(proc)():-1;
        line(fmt::format("{{\"event\":\"progress\",\"second\":{},\"percent\":{},\"frames\":{},\"submitted\":{},"
            "\"late\":{},\"ready\":{},\"timer\":{},\"app_vsync\":{},\"swap_interval\":{}}}",
            second,frame.percent,samples.size(),now.submitted,now.poseLate,now.poseReady,
            app->m_nAnimationInterval.QuadPart,app->getVerticalSyncEnabled(),interval));
        if(meter && samples.size()>1){
            const auto n=std::min<std::size_t>(samples.size(),60);
            double elapsed=0;
            for(std::size_t i=samples.size()-n;i<samples.size();++i)elapsed+=samples[i].interval;
            auto label=fmt::format("CHLORIUM {}  {:.0f} FPS",reference?"COCOS":"R80",1000*n/elapsed);
            meter->setString(label.c_str());
        }
    }
}
} // namespace

class $modify(InstalledGoalMenu,MenuLayer){
    bool init(){
        if(!MenuLayer::init())return false;
        arm(this);return true;
    }
};
class $modify(InstalledGoalDirector,CCDisplayLinkDirector){
    void mainLoop(){
        if(phase==Phase::dormant || phase==Phase::done){CCDisplayLinkDirector::mainLoop();return;}
        const auto before=Clock::now();
        frame={};
        frame.foreground=focused();
        CCDisplayLinkDirector::mainLoop();
        const auto after=Clock::now();
        if(phase==Phase::menu || phase==Phase::download || phase==Phase::loaded)menuTick();
        else if(phase==Phase::loading || phase==Phase::playing)gameTick(before,after);
    }
};
class $modify(InstalledGoalSwap,CCEGLView){
    void swapBuffers(){
        if(phase!=Phase::loading && phase!=Phase::playing){CCEGLView::swapBuffers();return;}
        const auto before=Clock::now();
        CCEGLView::swapBuffers();
        const auto after=Clock::now();
        frame.swap+=ms(after,before);++frame.swaps;
        if(lastSwap!=Clock::time_point{})frame.interval=ms(after,lastSwap);
        lastSwap=after;
    }
};
class $modify(InstalledGoalScene,CCDirector){
    void drawScene(){
        if(phase!=Phase::playing){CCDirector::drawScene();return;}
        const auto before=Clock::now();CCDirector::drawScene();frame.draw+=ms(Clock::now(),before);
    }
};
class $modify(InstalledGoalUpdate,GJBaseGameLayer){
    void preUpdateVisibility(float dt){
        if(phase!=Phase::playing){GJBaseGameLayer::preUpdateVisibility(dt);return;}
        const auto start=Clock::now();GJBaseGameLayer::preUpdateVisibility(dt);frame.preVisibility+=ms(Clock::now(),start);
    }
    void processMoveActions(){
        if(phase!=Phase::playing){GJBaseGameLayer::processMoveActions();return;}
        const auto start=Clock::now();GJBaseGameLayer::processMoveActions();frame.move+=ms(Clock::now(),start);
    }
    void processCommands(float dt,bool half,bool last){
        if(phase!=Phase::playing){GJBaseGameLayer::processCommands(dt,half,last);return;}
        const auto start=Clock::now();GJBaseGameLayer::processCommands(dt,half,last);frame.command+=ms(Clock::now(),start);
    }
    void visit(){
        if(phase!=Phase::playing){GJBaseGameLayer::visit();return;}
        const auto start=Clock::now();GJBaseGameLayer::visit();frame.visit+=ms(Clock::now(),start);
    }
    void handleButton(bool down,int button,bool playerOne){
        if(phase==Phase::playing && down && this==static_cast<GJBaseGameLayer*>(PlayLayer::get()))++presses;
        GJBaseGameLayer::handleButton(down,button,playerOne);
    }
    void update(float dt){
        if(phase!=Phase::playing){GJBaseGameLayer::update(dt);return;}
        const auto before=Clock::now();GJBaseGameLayer::update(dt);frame.update+=ms(Clock::now(),before);
    }
    void processAreaActions(float dt,bool visible){
        if(phase!=Phase::playing){GJBaseGameLayer::processAreaActions(dt,visible);return;}
        const auto before=Clock::now();GJBaseGameLayer::processAreaActions(dt,visible);frame.area+=ms(Clock::now(),before);
    }
};
class $modify(InstalledGoalSort,CCSpriteBatchNode){
    void sortAllChildren(){
        if(phase!=Phase::playing){CCSpriteBatchNode::sortAllChildren();return;}
        const auto start=Clock::now();CCSpriteBatchNode::sortAllChildren();frame.sort+=ms(Clock::now(),start);
    }
    void manualSortAllChildren(){
        if(phase!=Phase::playing){CCSpriteBatchNode::manualSortAllChildren();return;}
        const auto start=Clock::now();CCSpriteBatchNode::manualSortAllChildren();frame.sort+=ms(Clock::now(),start);
    }
};
class $modify(InstalledGoalPlay,PlayLayer){
    void setupHasCompleted(){
        PlayLayer::setupHasCompleted();
        if(phase==Phase::loading && own(this))setup=true;
    }
    void resetLevel(){
        if(phase==Phase::playing && own(this))++resets;
        PlayLayer::resetLevel();
    }
    void updateVisibility(float dt){
        if(phase!=Phase::playing){PlayLayer::updateVisibility(dt);return;}
        const auto before=Clock::now();PlayLayer::updateVisibility(dt);frame.visibility+=ms(Clock::now(),before);
    }
    void levelComplete(){
        if((phase==Phase::playing || phase==Phase::loading) && own(this)){
            completed=true;
            return;
        }
        PlayLayer::levelComplete();
    }
};
