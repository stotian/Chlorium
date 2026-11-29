#pragma once
#include <cstdint>
#include <array>
namespace chlorium::native {
struct DecompositionCall {
    std::uintptr_t rva;
    std::array<unsigned char, 5> expected;
};
inline constexpr std::array<DecompositionCall, 4> decompositionCalls{{
    {0x335d1d, {0xe8, 0x8e, 0x2b, 0x34, 0x00}},
    {0x335d3d, {0xe8, 0x6e, 0x2b, 0x34, 0x00}},
    {0x332769, {0xe8, 0x42, 0x61, 0x34, 0x00}},
    {0x33278f, {0xe8, 0x1c, 0x61, 0x34, 0x00}},
}};
constexpr bool isDecompositionCaller(std::uintptr_t relative, bool area) noexcept {
    return area ? relative == decompositionCalls[2].rva + 5 || relative == decompositionCalls[3].rva + 5
                : relative == decompositionCalls[0].rva + 5 || relative == decompositionCalls[1].rva + 5;
}
}
