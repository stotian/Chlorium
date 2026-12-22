#pragma once
#include <chrono>
#include <cstdint>
#include <cstdlib>

namespace chlorium::research::sharedmoves::cost {
struct Counters {
    std::uint64_t qualify{},observe{},advance{},prepare{},publish{},batch{},atlas{},native{};
    std::uint64_t calls{},quads{},dirty{},bytes{};
};
inline thread_local Counters counters;
inline thread_local bool tracing=false;
inline void enable(bool playing) noexcept {
    static const bool requested=std::getenv("CHLORIUM_INSTALLED_TOKEN")!=nullptr;
    tracing=requested && playing;
}
class Timer {
    using Clock=std::chrono::steady_clock;
    std::uint64_t* value_;
    Clock::time_point start_;
public:
    explicit Timer(std::uint64_t& value,bool active=true) noexcept
        : value_(tracing && active?&value:nullptr),start_(value_?Clock::now():Clock::time_point{}) {}
    ~Timer(){
        if(value_)*value_+=std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-start_).count();
    }
};
}
