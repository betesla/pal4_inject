#include "laa_shader_name_fix.h"

#include <array>
#include <cstring>
#include <windows.h>

namespace pal4::inject {
namespace {
using Address = std::uintptr_t;
static_assert(sizeof(Address) == 4);

// RW 1.1 encodes effect handles as ~record. Neither the name nor the record
// is restricted to the lower half on LAA. Never dereference a guessed inverse.
// Only follow the effect's own tables and links, comparing addresses first.
Address Field(Address object, Address offset) noexcept {
    return *reinterpret_cast<const Address*>(object + offset);
}

bool InArray(Address candidate, Address start, Address count, Address stride) noexcept {
    return start && candidate >= start && (candidate - start) % stride == 0 &&
           (candidate - start) / stride < count;
}

bool IsPass(Address effect, Address candidate) noexcept {
    const auto first = Field(effect, 0xa4);
    const auto count = Field(effect, 0xa0);
    for (Address i = 0; first && i < count; ++i) {
        const auto technique = first + i * 0xb4;
        if (InArray(candidate, Field(technique, 0x38), Field(technique, 0x34), 0x38)) return true;
    }
    return false;
}

// Struct members are counted arrays allocated by 0x69a10c. Array elements
// are materialized lazily by 0x69458b and linked through +0x24.
bool HasChild(Address record, Address candidate, unsigned depth) noexcept {
    if (!depth) return false;
    if (const auto members = Field(record, 0x20)) {
        const auto count = Field(members - 4, 0);
        if (InArray(candidate, members, count, 0x28)) return true;
        for (Address i = 0; i < count; ++i) {
            if (HasChild(members + i * 0x28, candidate, depth - 1)) return true;
        }
    }
    // On an indexed element this link is the next sibling, already visited
    // by the parent loop. Re-entering it would cause exponential traversal.
    if (Field(record, 8) != ~0u) return false;
    for (auto p = Field(record, 0x24); p; p = Field(p, 0x24)) {
        if (candidate == p || HasChild(p, candidate, depth - 1)) return true;
    }
    return false;
}

Address g_base;
struct NameCall { Address return_rva, lookup_rva; };
constexpr NameCall name_calls[] = {
    {0x299311, 0x294275}, {0x299562, 0x294275},
    {0x29fd46, 0x294275}, {0x2a0ca0, 0x294275},
    {0x2a2ebe, 0x2a40d5}, // GetParameterByName with no parent
};

int __stdcall IsEffectHandle(Address effect, Address argument, Address caller) noexcept {
    // File-relative names, even if a string happens to alias an encoded handle.
    for (const auto& call : name_calls) {
        if (caller - g_base == call.return_rva) return 0;
    }
    const Address candidate = ~argument;
    if (candidate & 3) return 0;
    if (InArray(candidate, Field(effect, 0x9c), Field(effect, 0x98), 0x50) ||
        InArray(candidate, Field(effect, 0xa4), Field(effect, 0xa0), 0xb4)) return 1;
    // The index table also contains annotations, which are not contiguous
    // with the top-level parameters. Only visit materialized descendants.
    const auto table = Field(effect, 0xb0);
    const auto count = Field(effect, 0xa8);
    for (Address i = 0; table && i < count; ++i) {
        const auto record = Field(table, i * 4);
        if (record && (record == candidate || HasChild(record, candidate, 32))) return 1;
    }
    return IsPass(effect, candidate);
}

// A parameter block has no name path. 0x696dc9 links its handle into this
// effect before returning its complement. Reject foreign and stale handles.
Address __fastcall LookupBlock(Address effect, Address, Address argument, Address) noexcept {
    for (auto p = Field(effect, 0xdc); p; p = Field(p, 0x24)) {
        if (p != ~argument) continue;
        const auto index = Field(p, 0x14);
        if (Field(p, 0x10) != 4 || index >= Field(effect, 0xd0)) return 0;
        return Field(Field(effect, 0xd8), index * 4);
    }
    return 0;
}

// The last fallback of GetAnnotation* expects a pass, never a name.
Address __fastcall LookupPass(Address effect, Address, Address argument, Address) noexcept {
    const auto pass = ~argument;
    return IsPass(effect, pass) && Field(pass, 0x10) == 1 ? pass : 0;
}

// Preserve the game's register and frame layout. Only replace the signed
// dispatch, keeping its string search, type checks and native return paths.
Address resource_name, resource_handle, technique_name, technique_handle, parameter_name, parameter_handle;
__declspec(naked) void ResourceDispatch() {
    __asm {
        pushad
        push dword ptr [ebp + 4]
        push esi
        push edi
        call IsEffectHandle
        test eax, eax
        popad
        jnz handle
        jmp dword ptr [resource_name]
    handle:
        jmp dword ptr [resource_handle]
    }
}
__declspec(naked) void TechniqueDispatch() {
    __asm {
        pushad
        push dword ptr [ebp + 4]
        push eax
        push ecx
        call IsEffectHandle
        test eax, eax
        popad
        jnz handle
        jmp dword ptr [technique_name]
    handle:
        jmp dword ptr [technique_handle]
    }
}
__declspec(naked) void ParameterDispatch() {
    __asm {
        pushad
        push dword ptr [ebp + 4]
        push eax
        push ebx
        call IsEffectHandle
        test eax, eax
        popad
        jnz handle
        jmp dword ptr [parameter_name]
    handle:
        not eax
        jmp dword ptr [parameter_handle]
    }
}

struct Patch {
    Address rva;
    std::array<unsigned char, 5> expected;
    Address destination;
    DWORD protection = 0;
};

// These shortcuts invert a negative argument without calling the lookup.
// Take the existing lookup branch instead, leaving the displacement intact.
constexpr Patch Resolve(Address rva, unsigned char skip, unsigned char reg, unsigned char next = 0xeb) {
    return {rva, {0x7d, skip, 0xf7, reg, next}, 0};
}
}  // namespace

bool InstallLaaShaderNameFix(Address base) noexcept {
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(base + dos->e_lfanew);
    if (!(nt->FileHeader.Characteristics & IMAGE_FILE_LARGE_ADDRESS_AWARE)) return false;

    // Caller-based disambiguation requires the original direct CALLs.
    for (const auto& call : name_calls) {
        const auto* end = reinterpret_cast<const BYTE*>(base + call.return_rva);
        Address displacement;
        std::memcpy(&displacement, end - 4, sizeof(displacement));
        if (end[-5] != 0xe8 || call.return_rva + displacement != call.lookup_rva) return false;
    }

    for (auto entry : {0x294275, 0x294a87, 0x2a40d5}) {
        if (std::memcmp(reinterpret_cast<const void*>(base + entry), "\x8b\xff\x55\x8b\xec", 5)) return false;
    }
    // The three dispatch jumps replace six-byte instruction sequences.
    if (*reinterpret_cast<const BYTE*>(base + 0x29429e) != 0 ||
        *reinterpret_cast<const BYTE*>(base + 0x294aa7) != 0 ||
        *reinterpret_cast<const BYTE*>(base + 0x2a40f4) != 0xd0) return false;

    std::array patches{
        Patch{0x294299, {0x0f,0x8e,0x9b,0,0}, reinterpret_cast<Address>(ResourceDispatch)},
        Patch{0x294aa2, {0x0f,0x8e,0x94,0,0}, reinterpret_cast<Address>(TechniqueDispatch)},
        Patch{0x2a40ef, {0x85,0xc0,0x7f,0x1e,0xf7}, reinterpret_cast<Address>(ParameterDispatch)},
        Patch{0x296deb, {0x8b,0xff,0x55,0x8b,0xec}, reinterpret_cast<Address>(LookupBlock)},
        Patch{0x294a46, {0x8b,0xff,0x55,0x8b,0xec}, reinterpret_cast<Address>(LookupPass)},
        Resolve(0x2945a3,4,0xd7), Resolve(0x2a4715,4,0xd2), Resolve(0x2a4deb,4,0xd6),
        Resolve(0x2a4eb2,0x17,0xd0,0x8b), Resolve(0x2a4f28,9,0xd1,0x8b),
        Resolve(0x2a5228,4,0xd6), Resolve(0x2a5327,4,0xd6), Resolve(0x2a5426,4,0xd6),
        Resolve(0x2a5525,4,0xd6), Resolve(0x2a5620,4,0xd6), Resolve(0x2a5700,4,0xd6),
        Resolve(0x2a57f0,4,0xd3), Resolve(0x2a5cd3,4,0xd6), Resolve(0x2a6271,4,0xd1),
        Resolve(0x2a65ee,4,0xd1), Resolve(0x2a6774,7,0xd1,0x89), Resolve(0x2a6d96,7,0xd1,0x89),
        Resolve(0x2a73b8,7,0xd1,0x89), Resolve(0x2a79ec,4,0xd6)
    };
    for (const auto& patch : patches) {
        if (std::memcmp(reinterpret_cast<const void*>(base + patch.rva),
                        patch.expected.data(), patch.expected.size()) != 0) return false;
    }
    std::size_t count = 0;
    for (auto& patch : patches) {
        if (!VirtualProtect(reinterpret_cast<void*>(base + patch.rva), 5,
                            PAGE_EXECUTE_READWRITE, &patch.protection)) break;
        ++count;
    }
    const bool ready = count == patches.size();
    if (ready) {
        g_base = base;
        resource_name = base + 0x29429f;
        resource_handle = base + 0x29433a;
        technique_name = base + 0x294aa8;
        technique_handle = base + 0x294b3c;
        parameter_name = base + 0x2a4111;
        parameter_handle = base + 0x2a40f5;
        for (const auto& patch : patches) {
            auto* site = reinterpret_cast<unsigned char*>(base + patch.rva);
            if (patch.destination) {
                const auto rel = patch.destination - (base + patch.rva + 5);
                site[0] = 0xe9;
                std::memcpy(site + 1, &rel, sizeof(rel));
            } else {
                site[0] = 0xeb;
            }
            FlushInstructionCache(GetCurrentProcess(), site, 5);
        }
    }
    // Multiple changes can share a page. Always undo protections in reverse.
    while (count) {
        const auto& patch = patches[--count];
        DWORD ignored;
        VirtualProtect(reinterpret_cast<void*>(base + patch.rva), 5, patch.protection, &ignored);
    }
    return ready;
}

}  // namespace pal4::inject
