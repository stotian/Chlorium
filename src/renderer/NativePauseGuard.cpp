#include <Geode/Geode.hpp>
#include <Geode/modify/PlayLayer.hpp>
using namespace geode::prelude;
extern "C" __declspec(dllexport) const char chloriumPauseGuardIdentity[] = "CHLORIUM_DETACHED_PAUSE_GUARD_V1";

// GD pauseGame dereferences getParent() when adding its pause layer. During
// scene transitions PlayLayer::get() may already return a layer that has no
// parent. A menu opened by another mod must not pause that layer. The crash
// that motivated this guard was observed on GD 2.2081 at GD+0x3ba38a, reached
// from ClickAssistPopup; no Chlorium math phase or cached call had run yet.
class $modify(ChloriumTransitionPauseGuard, PlayLayer) {
    void pauseGame(bool p0) {
        if (!getParent()) {
            log::warn("Chlorium: ignored a pause request on a detached PlayLayer");
            return;
        }
        PlayLayer::pauseGame(p0);
    }
};
