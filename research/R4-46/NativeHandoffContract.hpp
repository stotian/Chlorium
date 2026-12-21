#pragma once
#include <windows.h>
#include <cstdint>
#include <cstring>
namespace chlorium::research::handoff {
// Each experimental profile accepts exactly its own Cocos ABI. The GD 2.2091
// constants are shared by the port's existing native upload and vertex paths.
#ifdef CHLORIUM_DIRECT_PAGES_GD2091
inline constexpr std::uint32_t imageStamp=0x6ad2d6fc, imageSize=0x1d0000;
inline constexpr unsigned drawRva=0xa9e70, drawEnd=0x182, getterRva=0x10920, bindRva=0x8b1b0;
inline constexpr std::uint64_t drawHash=0x48acec4a38ea144eull;
#else
inline constexpr std::uint32_t imageStamp=0x69702d99, imageSize=0x1c5000;
inline constexpr unsigned drawRva=0xa6350, drawEnd=0x15f, getterRva=0x10760, bindRva=0x87fe0;
inline constexpr std::uint64_t drawHash=0xc9d0f08451f64908ull;
#endif
// Native atlas body contains upload/layout/draw only; no program/uniform binding.
inline bool nativeAtlasBody(HMODULE module)noexcept{
    if(!module)return false;const auto base=reinterpret_cast<const unsigned char*>(module);const auto dos=reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if(dos->e_magic!=IMAGE_DOS_SIGNATURE||dos->e_lfanew<=0||dos->e_lfanew>4096)return false;
    const auto pe=reinterpret_cast<const IMAGE_NT_HEADERS64*>(base+dos->e_lfanew);
    if(pe->Signature!=IMAGE_NT_SIGNATURE||pe->FileHeader.Machine!=IMAGE_FILE_MACHINE_AMD64||pe->FileHeader.TimeDateStamp!=imageStamp||pe->OptionalHeader.SizeOfImage!=imageSize||
       reinterpret_cast<const unsigned char*>(GetProcAddress(module,"?drawNumberOfQuads@CCTextureAtlas@cocos2d@@QEAAXII@Z"))!=base+drawRva)return false;
    std::uint64_t hash=14695981039346656037ull;for(unsigned i=0x20;i<drawEnd;++i)hash=(hash^base[drawRva+i])*1099511628211ull;
    return hash==drawHash;
}
inline bool standardTexture(HMODULE module,const void* texture)noexcept{
    if(!module||!texture)return false;const auto base=reinterpret_cast<const unsigned char*>(module);
    const auto getter=GetProcAddress(module,"?getName@CCTexture2D@cocos2d@@UEAAIXZ");
    const unsigned char expected[]{0x8b,0x41,0x48,0xc3};
    return reinterpret_cast<const unsigned char*>(getter)==base+getterRva&&
        !std::memcmp(base+getterRva,expected,sizeof(expected))&&(*reinterpret_cast<void*const*const*>(texture))[0x60/8]==reinterpret_cast<void*>(getter);
}
}
