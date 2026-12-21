#pragma once
#include <cstdint>

namespace cocos2d { class CCTextureAtlas; class CCSpriteBatchNode; }

namespace chlorium::research::sharedmoves {
struct Stats {
    std::uint64_t version=80, frames=0, capturedMoves=0, reusedLists=0, refusedFrames=0;
    std::uint64_t advances=0, actors=0, classes=0, indices=0, operations=0;
    std::uint64_t retainedPlans=0, seedWrites=0, retainedSeeds=0, dispatches=0;
    std::uint64_t rootUploadBytes=0, inputUploadBytes=0, inputReuseBytes=0;
    std::uint64_t positionDeclines=0, verifiedQuads=0, verifiedBytes=0;
    std::uint64_t submitted=0, nativeFallbacks=0, failures=0, invalidations=0, rejectedDraws=0;
    std::uint64_t poseBusy=0, poseLate=0, poseReady=0, unsubmittedDraws=0;
};

class FrameScope {
    bool outer_=false;
public:
    FrameScope(bool onOwner,bool permitted) noexcept;
    ~FrameScope();
    FrameScope(const FrameScope&)=delete;
    FrameScope& operator=(const FrameScope&)=delete;
};

enum class Draw { inactive, native, verified };
struct AtlasScope {
    bool nested;
    AtlasScope() noexcept;
    ~AtlasScope();
    AtlasScope(const AtlasScope&)=delete;
    AtlasScope& operator=(const AtlasScope&)=delete;
};
Draw prepare(cocos2d::CCTextureAtlas* atlas,cocos2d::CCSpriteBatchNode* batch) noexcept;
bool submitted(cocos2d::CCTextureAtlas* atlas,cocos2d::CCSpriteBatchNode* batch) noexcept;
}
