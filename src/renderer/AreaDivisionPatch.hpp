#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <algorithm>

namespace chlorium::area {
constexpr std::size_t functionRva = 0x3307e0, functionBytes = 0xb6;
constexpr std::uint64_t functionHash = 0x175b7bbb0e7031f9ull;
struct PatchBytes {
    std::size_t offset, length;
    std::array<unsigned char, 8> expected, replacement;
};
// Keep the first adjusted quotient in xmm4. No branches, comparisons,
// input conversion or floating-point expression are approximated/reordered.
constexpr std::array<PatchBytes, 3> patches{{
    {0x5a, 7, {0x0f,0x28,0xe0,0xf3,0x0f,0x5e,0xe5}, {0x0f,0x1f,0x80,0x00,0x00,0x00,0x00}},
    {0x7e, 7, {0x0f,0x28,0xe0,0xf3,0x0f,0x5e,0xe5}, {0x0f,0x1f,0x80,0x00,0x00,0x00,0x00}},
    {0xad, 4, {0xf3,0x0f,0x5e,0xc5}, {0x0f,0x28,0xc4,0x90}}
}};
// Validate every source instruction before changing the owned plan. Runtime
// installs one contiguous patch, never a partially enabled set of three.
inline bool rewriteQuotients(std::span<unsigned char> body) {
    if(body.size()!=functionBytes)return false;
    for(const auto& patch:patches)
        if(!std::equal(patch.expected.begin(),patch.expected.begin()+patch.length,body.begin()+patch.offset))return false;
    for(const auto& patch:patches)
        std::copy_n(patch.replacement.begin(),patch.length,body.begin()+patch.offset);
    return true;
}
inline std::uint64_t hash(std::span<const unsigned char> bytes) {
    std::uint64_t result = 14695981039346656037ull;
    for (const auto byte : bytes) { result ^= byte; result *= 1099511628211ull; }
    return result;
}
}
