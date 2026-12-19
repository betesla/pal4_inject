#include "game_profile.h"
#include "laa_shader_name_fix.h"
#include <windows.h>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
using Word = std::uint32_t;
using Lookup = void* (__thiscall*)(void*, Word, unsigned);
using FindParameter = void* (__thiscall*)(void*, Word, unsigned, unsigned);
Word Address(const void* p) { return reinterpret_cast<Word>(p); }

void Check(bool ok, const char* message) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", message);
        std::exit(1);
    }
}

struct Effect {
    Word ctx[0x120 / 4]{}, strings[32]{}, table[2]{}, blocks[1]{};
    Word* parameter;
    Word* technique;
    Word* block;

    explicit Effect(Word address) {
        std::memset(reinterpret_cast<void*>(address + 0x1000), 0, 0x3000);
        parameter = reinterpret_cast<Word*>(address + 0x1000);
        technique = reinterpret_cast<Word*>(address + 0x2000);
        block = reinterpret_cast<Word*>(address + 0x3000);
        ctx[0x20 / 4] = Address(strings);
        strings[2] = 16;
        strings[4] = 1;
        std::memcpy(strings + 5, "ShaderParameter", 16);
        ctx[0x98 / 4] = ctx[0xa0 / 4] = ctx[0xa8 / 4] = ctx[0xd0 / 4] = 1;
        ctx[0x9c / 4] = table[0] = Address(parameter);
        ctx[0xa4 / 4] = Address(technique);
        ctx[0xb0 / 4] = Address(table);
        ctx[0xd8 / 4] = Address(blocks);
        ctx[0xdc / 4] = Address(block);
        blocks[0] = Address(strings);
        parameter[1] = Address(strings);
        parameter[2] = ~0u;
        parameter[4] = 3;
        technique[0x28 / 4] = 16;
        technique[4] = 0;
        block[4] = 4;
    }
};

struct Functions {
    Lookup resource, technique, block;
    FindParameter parameter;
    explicit Functions(Word base) :
        resource(reinterpret_cast<Lookup>(base + 0x294275)),
        technique(reinterpret_cast<Lookup>(base + 0x294a87)),
        block(reinterpret_cast<Lookup>(base + 0x296deb)),
        parameter(reinterpret_cast<FindParameter>(base + 0x2a40d5)) {}
};

void Baseline(const Functions& f, Word low, Word high) {
    // Both halves are committed so a bad inverse reads a harmless sentinel
    // instead of terminating the test. A real game's inverse is often unmapped.
    for (auto addr : {low, high}) {
        auto* text = reinterpret_cast<char*>(addr + 0x4000);
        std::memcpy(text, "ShaderParameter", 16);
        auto* inverse = reinterpret_cast<char*>(~Address(text));
        inverse[0x10] = 0x7f;
    }
    for (auto addr : {low, high}) {
        Effect e(addr);
        const auto name = addr + 0x4000;
        const bool normal = addr == low;
        Check((f.resource(e.ctx, name, 10) == e.parameter) == normal, "resource baseline");
        Check((f.technique(e.ctx, name, 1) == e.technique) == normal, "technique baseline");
        Check((f.parameter(e.ctx, name, 1, 0) == e.parameter) == normal, "parameter baseline");
        Check((f.block(e.ctx, ~Address(e.block), 0) == e.strings) == normal, "block baseline");
        Check((f.parameter(e.ctx, ~Address(e.parameter), 1, 0) == e.parameter) == normal, "parameter handle baseline");
        Check((f.technique(e.ctx, ~Address(e.technique), 1) == e.technique) == normal, "technique handle baseline");
    }
    std::puts("Native RW 1.1 reproduced three high-name failures and three high-record handle failures.");
}
// Exercise the actual shortcuts, not just the shared lookup. A missing
// parameter must return the same native result on both sides of 2 GiB.
void CheckShortcuts(Word base, Effect& e, Word text) {
    using Three = Word (__stdcall*)(Word*, Word, Word);
    using Four = Word (__stdcall*)(Word*, Word, Word, Word);
    Word scratch[7]{}, output[32]{};
    e.ctx[0xc4 / 4] = Address(scratch);
    Check(!reinterpret_cast<FindParameter>(base + 0x29458b)(e.ctx, text, 0, 0), "missing array");
    for (auto off : {0x2a46f2, 0x2a5611, 0x2a56f1, 0x2a57da, 0x2a5cc0, 0x2a6256, 0x2a65d5, 0x2a79d8}) {
        Check(reinterpret_cast<Three>(base + off)(e.ctx, text, Address(output)) == 0x8876086cu, "missing parameter (3)");
    }
    for (auto off : {0x2a4ddc, 0x2a4ea4, 0x2a4f0f, 0x2a5215, 0x2a5314, 0x2a5413, 0x2a5512,
                     0x2a6761, 0x2a6d80, 0x2a739f}) {
        Check(reinterpret_cast<Four>(base + off)(e.ctx, text, Address(output), 1) == 0x8876086cu, "missing parameter (4)");
    }
    e.ctx[0xc4 / 4] = 0;
}

void Stress(const Functions& f, Word base, Word low) {
    // Spread allocations over the upper half. Skip occupied slots (ASLR).
    unsigned pages = 0;
    for (unsigned i = 0; i < 256; ++i) {
        const Word addr = 0x80000000u + i * 0x800000u;
        auto* page = VirtualAlloc(reinterpret_cast<void*>(addr), 65536, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        if (!page) continue;
        ++pages;
        Effect e(i % 2 ? addr : low);
        for (Word j = 0; j < 256; ++j) {
            const Word name = addr + 0x6000 + j;
            auto* text = reinterpret_cast<char*>(name);
            std::memcpy(text, "ShaderParameter", 16);
            Check(f.resource(e.ctx, name, 10) == e.parameter, "high name");
            Check(f.technique(e.ctx, name, 1) == e.technique, "high technique");
            Check(f.parameter(e.ctx, name, 1, 0) == e.parameter, "high parameter");
            Check(f.block(e.ctx, ~Address(e.block), 0) == e.strings, "block");
            Check(f.technique(e.ctx, ~Address(e.technique), 1) == e.technique, "technique");
            Check(f.parameter(e.ctx, ~Address(e.parameter), 1, 0) == e.parameter, "parameter");
            text[0] = 'X';
            Check(!f.resource(e.ctx, name, 10) && !f.technique(e.ctx, name, 1) &&
                  !f.parameter(e.ctx, name, 1, 0), "missing name");
            if (j < 4) CheckShortcuts(base, e, name);
        }
        VirtualFree(page, 0, MEM_RELEASE);
    }
    Check(pages >= 128, "too few high pages available");
    std::printf("%u high pages, %u lookups, %u shortcut calls passed.\n", pages, pages * 256 * 9, pages * 4 * 19);
}
} // namespace

int wmain() {
    wchar_t path[32768]{};
    const auto length = GetEnvironmentVariableW(L"PAL4_TEST_EXE", path, 32768);
    Check(length < 32768, "test path too long");
    BOOL wow64 = FALSE;
    if (!length || !IsWow64Process(GetCurrentProcess(), &wow64) || !wow64) {
        std::puts("Requires PAL4_TEST_EXE and 64-bit Windows.");
        return 77;
    }
    Check(pal4::mods::IdentifyGame(path) != nullptr, "RW 1.1 fingerprint");
    const auto image = LoadLibraryExW(path, nullptr, LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    Check(image != nullptr, "map game as a resource");
    const auto source = Address(image) & ~3u;
    const auto base = Address(VirtualAlloc(nullptr, 0x300000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Check(base != 0, "allocate fixture");
    const auto copy = [&](Word offset, std::size_t length) {
        std::memcpy(reinterpret_cast<void*>(base + offset), reinterpret_cast<const void*>(source + offset), length);
    };
    copy(0, 4096);
    copy(0x294000, 0x14000);
    DWORD old;
    Check(VirtualProtect(reinterpret_cast<void*>(base), 0x300000, PAGE_EXECUTE_READ, &old), "protect fixture");
    FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(base), 0x300000);
    const Functions f(base);
    constexpr Word high = 0x90000000, low = 0x6fff0000;
    for (auto addr : {low, high})
        Check(VirtualAlloc(reinterpret_cast<void*>(addr), 65536, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) != nullptr, "paired pages");
    Baseline(f, low, high);
    using pal4::inject::InstallLaaShaderNameFix;
    Check(!InstallLaaShaderNameFix(base), "skip non-LAA");
    Check(VirtualProtect(reinterpret_cast<void*>(base), 0x300000, PAGE_READWRITE, &old), "unprotect");
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS32*>(base + dos->e_lfanew);
    nt->FileHeader.Characteristics |= IMAGE_FILE_LARGE_ADDRESS_AWARE;
    auto* last = reinterpret_cast<unsigned char*>(base + 0x2a79ec);
    *last ^= 1;
    Check(!InstallLaaShaderNameFix(base), "reject conflicting shortcut");
    *last ^= 1;
    constexpr Word parameter_call = 0x2a2eb9;
    auto* parameter_site = reinterpret_cast<unsigned char*>(base + parameter_call);
    parameter_site[1] ^= 1;
    Check(!InstallLaaShaderNameFix(base), "reject redirected name lookup");
    parameter_site[1] ^= 1;
    Check(std::memcmp(reinterpret_cast<void*>(base + 0x294000), reinterpret_cast<void*>(source + 0x294000),
                      0x14000) == 0, "no partial writes");
    // Wrap the original name-only CALLs in the private fixture so the
    // dispatch sees the actual return addresses even for ambiguous inputs.
    constexpr Word calls[] = {0x29930c, 0x29955d, 0x29fd41, 0x2a0c9b};
    for (auto offset : calls) {
        auto* site = reinterpret_cast<unsigned char*>(base + offset);
        Check(*site == 0xe8 && offset + 5 + *reinterpret_cast<Word*>(site + 1) == 0x294275, "name call");
        std::memcpy(site - 8, "\xff\x74\x24\x08\xff\x74\x24\x08", 8);
        std::memcpy(site + 5, "\xc2\x08\x00", 3);
    }
    // Forward three stack arguments while keeping the original return RVA.
    for (int i = 1; i <= 3; ++i)
        std::memcpy(parameter_site - 4 * i, "\xff\x74\x24\x0c", 4);
    std::memcpy(parameter_site + 5, "\xc2\x0c\x00", 3);
    Check(VirtualProtect(reinterpret_cast<void*>(base), 0x300000, PAGE_EXECUTE_READ, &old), "protect");
    FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(base), 0x300000);
    Check(InstallLaaShaderNameFix(base), "install");
    for (Word offset = 0x294000; offset < 0x2a8000; offset += 4096) {
        MEMORY_BASIC_INFORMATION info{};
        Check(VirtualQuery(reinterpret_cast<void*>(base + offset), &info, sizeof(info)) &&
              info.Protect == PAGE_EXECUTE_READ, "restore protection");
    }
    FreeLibrary(image);
    for (auto addr : {low, high}) {
        Effect e(addr);
        Check(f.resource(e.ctx, ~Address(e.parameter), 10) == e.parameter, "resource handle");
        Check(f.technique(e.ctx, ~Address(e.technique), 1) == e.technique, "technique handle");
        Check(f.parameter(e.ctx, ~Address(e.parameter), 1, 0) == e.parameter, "parameter handle");
        Check(f.block(e.ctx, ~Address(e.block), 0) == e.strings, "block handle");
        Check(!f.block(e.ctx, ~Address(e.parameter), 0), "foreign block");
        Check(!f.parameter(e.ctx, 0, 1, 0) && !f.resource(e.ctx, 0, 1) && !f.technique(e.ctx, 0, 1), "null");
        auto* child = reinterpret_cast<Word*>(addr + 0x5100);
        child[-1] = 1;
        child[2] = ~0u;
        child[4] = 3;
        e.parameter[8] = Address(child);
        Check(f.parameter(e.ctx, ~Address(child), 1, 0) == child, "struct member");
        auto* element = reinterpret_cast<Word*>(addr + 0x5200);
        child[9] = Address(element);
        element[4] = 3;
        Check(f.parameter(e.ctx, ~Address(element), 1, 0) == element, "nested array element");
        auto* pass = reinterpret_cast<Word*>(addr + 0x5300);
        e.technique[0x34 / 4] = 1;
        e.technique[0x38 / 4] = Address(pass);
        pass[4] = 1;
        auto get_pass = reinterpret_cast<Lookup>(base + 0x294a46);
        Check(get_pass(e.ctx, ~Address(pass), 1) == pass, "pass handle");
        Check(!f.resource(e.ctx, ~Address(pass), 10) && !f.technique(e.ctx, ~Address(pass), 1), "pass fallback");
        Check(!get_pass(e.ctx, high + 0x4000, 1), "missing annotation fallback");
        // A valid name and an encoded technique handle have identical bits.
        const auto alias = ~Address(e.technique);
        std::memcpy(reinterpret_cast<void*>(alias), "ShaderParameter", 16);
        for (auto offset : calls)
            Check(reinterpret_cast<Lookup>(base + offset - 8)(e.ctx, alias, 10) == e.parameter, "name priority");
        Check(f.technique(e.ctx, alias, 1) == e.technique, "handle priority");
        Check(reinterpret_cast<FindParameter>(parameter_site - 12)(e.ctx, alias, 1, 0) == e.parameter,
              "GetParameterByName name priority");
        auto* tail = element;
        for (Word i = 1; i < 256; ++i) {
            auto* next = reinterpret_cast<Word*>(addr + 0x7000 + i * 0x28);
            next[2] = i;
            next[4] = 3;
            tail[9] = Address(next);
            tail = next;
        }
        Check(f.parameter(e.ctx, ~Address(tail), 1, 0) == tail, "long array");
        for (auto text : {low + 0x4000, high + 0x4000}) {
            Check(f.resource(e.ctx, text, 10) == e.parameter, "resource name");
            Check(f.technique(e.ctx, text, 1) == e.technique, "technique name");
            Check(f.parameter(e.ctx, text, 1, 0) == e.parameter, "parameter name");
        }
    }
    Stress(f, base, low);
    for (auto address : {0xeded8760u, 0xf42f04f8u, 0xfed16288u}) {
        auto* page = VirtualAlloc(reinterpret_cast<void*>(address & 0xffff0000u), 65536,
                                  MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Check(page != nullptr, "crash address");
        Effect e(low);
        std::memcpy(reinterpret_cast<void*>(address), "ShaderParameter", 16);
        Check(f.resource(e.ctx, address, 10) == e.parameter, "crash replay");
        VirtualFree(page, 0, MEM_RELEASE);
    }
    for (auto addr : {low, high}) VirtualFree(reinterpret_cast<void*>(addr), 0, MEM_RELEASE);
    std::puts("Mixed lookups passed.");
}
