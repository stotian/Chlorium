#pragma once
#include <Geode/binding/GameObject.hpp>

struct PlayLayer {
    std::vector<cocos2d::CCArray*> m_staticGroups, m_optimizedGroups;
    GameObject* tryGetMainObject(std::size_t) const { return nullptr; }
    struct Effects { float opacityModForGroup(i16) const { return 1.f; } } effects;
    Effects* m_effectManager = &effects;
};
struct Renderer {
    PlayLayer layer;
    PlayLayer* getPlayLayer() { return &layer; }
    bool canSkipNativeObjectUpdates(GameObject*) const { return false; }
};
