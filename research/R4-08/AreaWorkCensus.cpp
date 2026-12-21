// Isolated diagnostic DLL only. No replacement, skipping or reordering.
#ifndef CHLORIUM_AREA_WORK_CENSUS
#error Explicit Area work census build required
#endif
#include <Geode/Geode.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/binding/PlayLayer.hpp>
#include <array>
#include <chrono>
#include <cstdlib>
#include <fstream>

using namespace geode::prelude;
namespace {
using Clock = std::chrono::steady_clock;
struct Cost {
    std::uint64_t calls = 0, members = 0, valueCalls = 0;
    double inclusiveMs = 0, exclusiveMs = 0;
};
struct Sample {
    double percent = 0, milliseconds = 0, exclusiveMs = 0, dtSum = 0;
    std::uint64_t values = 0, phases = 0, visiblePhases = 0;
    std::uint64_t auditFrame = 0, resetCalls = 0, resetMembers = 0;
    unsigned frame = 0;
    std::array<Cost, 5> stages{};
};
thread_local Sample* active = nullptr;
struct TimingScope {
    inline static thread_local TimingScope* current = nullptr;
    TimingScope* parent = current;
    Cost* cost;
    double& inclusiveMs;
    double& exclusiveMs;
    Clock::duration children{};
    Clock::time_point begin = Clock::now();

    TimingScope(double& inclusiveMs, double& exclusiveMs, Cost* cost = nullptr)
        : cost(cost), inclusiveMs(inclusiveMs), exclusiveMs(exclusiveMs) { current = this; }
    ~TimingScope() {
        const auto elapsed = Clock::now() - begin;
        inclusiveMs += std::chrono::duration<double, std::milli>(elapsed).count();
        exclusiveMs += std::chrono::duration<double, std::milli>(elapsed - children).count();
        current = parent;
        if (parent) parent->children += elapsed;
    }
};
#ifdef CHLORIUM_AREA_CENSUS_FRAMES
std::array<Sample, 1024> samples;
#else
std::array<Sample, 4> samples;
#endif
unsigned used = 0;
bool written = false;
bool windowEnded = false;
bool capacityExceeded = false;
std::uint64_t auditFrame = 0;
const char* names[]{"move_group", "rotate_group", "transform_group", "tint_group", "transform_objects"};
#if defined(CHLORIUM_AREA_SCOPE_TIMING_ONLY) && CHLORIUM_AREA_SCOPE_TIMING_ONLY
constexpr bool valueCallsRecorded = false;
#else
constexpr bool valueCallsRecorded = true;
#endif
matjson::Value valueCallsJson(std::uint64_t calls) {
    if constexpr (!valueCallsRecorded) return matjson::Value(nullptr);
    else return matjson::Value(calls);
}
template <class F> void measured(unsigned stage, CCArray* objects, F&& native) {
    auto sample = active;
    if (!sample) { native(); return; }
    auto& cost = sample->stages[stage];
    ++cost.calls; cost.members += objects ? objects->count() : 0;
    const TimingScope timing(cost.inclusiveMs, cost.exclusiveMs, &cost);
    native();
}
bool write(bool flush = false) {
    if (written || !used || (!flush && used != samples.size())) return false;
    written = true;
    const auto path = std::getenv("CHLORIUM_AUDIT_OUTPUT");
    if (!path) return false;
    std::ofstream out(std::string(path) + ".area-work.jsonl", std::ios::trunc);
    for (unsigned n = 0; n < used; ++n) {
        const auto& sample = samples[n];
        matjson::Value stages = matjson::Value::array();
        for (unsigned stage = 0; stage < sample.stages.size(); ++stage) {
            const auto& cost = sample.stages[stage];
            stages.push(matjson::makeObject({{"name",names[stage]}, {"calls",cost.calls},
                {"members",cost.members}, {"value_calls",valueCallsJson(cost.valueCalls)},
                {"inclusive_ms",cost.inclusiveMs}, {"exclusive_ms",cost.exclusiveMs}}));
        }
        out << matjson::makeObject({{"schema",2}, {"phase",n}, {"percent",sample.percent},
            {"area_inclusive_ms",sample.milliseconds}, {"area_exclusive_ms",sample.exclusiveMs},
            {"value_calls_recorded",valueCallsRecorded}, {"value_calls",valueCallsJson(sample.values)},
            {"visible",sample.visiblePhases != 0},
            {"audit_frame",sample.auditFrame}, {"transform_reset_calls",sample.resetCalls},
            {"transform_reset_members",sample.resetMembers},
            {"director_frame",sample.frame}, {"physics_phases",sample.phases}, {"visible_phases",sample.visiblePhases}, {"dt_sum",sample.dtSum},
            {"window_ended",windowEnded}, {"capacity_exceeded",capacityExceeded},
            {"stages",std::move(stages)}, {"diagnostic_only",true}, {"native_calls_preserved",true}}).dump(matjson::NO_INDENTATION) << '\n';
    }
    out.close();
    if (!out) log::error("Area work census output incomplete; no valid census proof");
    return out.good();
}
}
extern "C" __declspec(dllexport) void ChloriumFlushAreaWorkCensus() { write(true); }
void beginAreaCensusFrame(std::uint64_t frame) { auditFrame = frame; }
bool flushAreaCensus(bool completed) {
    windowEnded = completed;
    return write(true) && !capacityExceeded && completed;
}
class $modify(ChloriumAreaWorkCensus, GJBaseGameLayer) {
    void processAreaActions(float dt, bool visible) {
#ifdef CHLORIUM_AREA_CENSUS_VISIBLE_ONLY
        if (!visible) { GJBaseGameLayer::processAreaActions(dt,visible); return; }
#endif
        const auto play = PlayLayer::get();
        if (active || written || windowEnded || capacityExceeded || !play || static_cast<GJBaseGameLayer*>(play) != this ||
            play->getCurrentPercent() < 96.f) {
            GJBaseGameLayer::processAreaActions(dt, visible); return;
        }
#ifdef CHLORIUM_AREA_CENSUS_FRAMES
        const auto frame = CCDirector::get()->getTotalFrames();
        if (!used || samples[used-1].auditFrame != auditFrame || samples[used-1].frame != frame) {
            if (used == samples.size()) {
                capacityExceeded = true;
                GJBaseGameLayer::processAreaActions(dt,visible);
                return;
            }
            samples[used].frame = frame;
            samples[used].auditFrame = auditFrame;
            samples[used].percent = play->getCurrentPercent();
            ++used;
        }
        auto& sample = samples[used-1];
#else
        if (used == samples.size()) { GJBaseGameLayer::processAreaActions(dt,visible); return; }
        auto& sample = samples[used++]; sample.percent = play->getCurrentPercent();
#endif
        ++sample.phases; sample.visiblePhases += visible; sample.dtSum += dt;
        struct Scope { ~Scope() { active = nullptr; } } scope;
        active = &sample;
        {
            const TimingScope timing(sample.milliseconds, sample.exclusiveMs);
            GJBaseGameLayer::processAreaActions(dt, visible);
        }
        active = nullptr;
#ifndef CHLORIUM_AREA_CENSUS_FRAMES
        write(); // At most one bounded write after all four native phases.
#endif
    }
#if !defined(CHLORIUM_AREA_SCOPE_TIMING_ONLY) || !CHLORIUM_AREA_SCOPE_TIMING_ONLY
    float getAreaObjectValue(EnterEffectInstance* instance, GameObject* object, CCPoint& position, bool& show) {
        if (active) {
            ++active->values;
            if (auto* scope = TimingScope::current; scope && scope->cost) ++scope->cost->valueCalls;
        }
        return GJBaseGameLayer::getAreaObjectValue(instance, object, position, show);
    }
#endif
    void processAreaMoveGroupAction(CCArray* a, EnterEffectInstance* e, CCPoint p, int a0, int a1, int b0, int b1, int i, bool t, bool r) {
        measured(0,a,[&]{ GJBaseGameLayer::processAreaMoveGroupAction(a,e,p,a0,a1,b0,b1,i,t,r); });
    }
    void processAreaRotateGroupAction(CCArray* a, EnterEffectInstance* e, CCPoint p, int a0, int a1, int b0, int b1, int i, bool t, bool r) {
        measured(1,a,[&]{ GJBaseGameLayer::processAreaRotateGroupAction(a,e,p,a0,a1,b0,b1,i,t,r); });
    }
    void processAreaTransformGroupAction(CCArray* a, EnterEffectInstance* e, CCPoint p, int a0, int a1, int b0, int b1, int i, bool t, bool r) {
        measured(2,a,[&]{ GJBaseGameLayer::processAreaTransformGroupAction(a,e,p,a0,a1,b0,b1,i,t,r); });
    }
    void processAreaTintGroupAction(CCArray* a, EnterEffectInstance* e, CCPoint p, bool t) {
        measured(3,a,[&]{ GJBaseGameLayer::processAreaTintGroupAction(a,e,p,t); });
    }
    void transformAreaObjects(GameObject* object, CCArray* a, float x, float y, bool reset) {
        if (active && reset) {
            ++active->resetCalls;
            active->resetMembers += a ? a->count() : 0;
        }
        measured(4,a,[&]{ GJBaseGameLayer::transformAreaObjects(object,a,x,y,reset); });
    }
};
