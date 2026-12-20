#pragma once
#include <common.hpp>
#include <glm/glm.hpp>
#include <algorithm>
#include <array>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#define GEODE_INLINE inline
using i16 = std::int16_t;
struct GameObject {
    std::array<i16, 10>* m_groups{};
    i32 m_groupCount{}, m_objectID{};
};
namespace cocos2d { using CCArray = std::vector<GameObject*>; }
namespace geode::prelude {
using cocos2d::CCArray;
template<class T, bool = true> const CCArray& CCArrayExt(CCArray* objects) { return *objects; }
namespace log { inline void info(const char*, u32) {} }
}
