#include "hud.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <span>

#include <windows.h>

#include "../../runtime/cegui_bindings.h"
#include "pal4inject/ida_addresses.h"
#include "pal4inject/ui_coordinate_space.h"
#include "pal4mods/official_features.h"

namespace pal4::inject {
namespace {

// PAL4 v1.1; the supplied four-party source identifies the four roster/ATB limits.
constexpr std::array<std::uint32_t, 4> kRosterLimits{
    0x57B14B, 0x57B174, 0x5380CC, 0x57C74F,
};
constexpr std::uint32_t kFormation = 0x538110;
constexpr std::uint32_t kCombatEnterSlot = 0x849484;
constexpr std::uint32_t kCombatEnter = 0x58ADB0;
constexpr std::uint32_t kCombatUpdateSlot = 0x84948C;
constexpr std::uint32_t kCombatUpdate = 0x58AFD0;
constexpr std::uint32_t kMovePlayerIcon = 0x54C750;
constexpr std::uint32_t kRefreshRoleColours = 0x551CB0;
constexpr std::uint32_t kRenderGuiIat = 0x84129C;
constexpr std::uint32_t kGameManager = 0x8FDEDC;
constexpr std::size_t kGameManagerActiveState = 0x18C;
constexpr std::size_t kStateUpdateVtableIndex = 3;
constexpr std::uint32_t kNativeFormation = 0x8449D8;
constexpr std::uint32_t kFallbackPosition = 0x8F94A0;

struct Vec3 { float x, y, z; };
constexpr Vec3 kFourPartyPos[] = {
    {-92.0F, 0.0F, 176.0F}, {-30.0F, 0.0F, 158.0F},
    {30.0F, 0.0F, 158.0F}, {92.0F, 0.0F, 176.0F},
};

using CombatEnterFn = int (__thiscall*)(void*, int, void*);
using CombatUpdateFn = int (__thiscall*)(void*, float, int, int);
using MovePlayerIconFn = int (__thiscall*)(void*, int, float);
using RefreshRoleColoursFn = char (__thiscall*)(void*);
using RenderGuiFn = void (__thiscall*)(void*);

Pal4FourPartyHostV1 g_host{};
bool g_installed = false;
bool g_applied = false;
bool g_patch_failed = false;
bool g_in_combat_dispatch = false;
bool g_hud_needs_reset = false;
bool g_consume_mouse_up = false;
bool g_consume_y = false;
void* g_main_window = nullptr;
void* g_role_window = nullptr;
CombatEnterFn g_original_combat_enter = nullptr;
CombatUpdateFn g_original_combat_update = nullptr;
MovePlayerIconFn g_original_move_icon = nullptr;
RefreshRoleColoursFn g_original_refresh_colours = nullptr;
RenderGuiFn g_original_render_gui = nullptr;

template <typename T = std::uint8_t*>
T At(const std::uint32_t address) {
    return reinterpret_cast<T>(ida::ResolveRuntimeAddress(g_host.image_base, address));
}

bool PartyEnabled() {
    return g_host.enabled() != 0;
}

void Log(const char* message) {
    g_host.log(message);
}

// Make every site writable before changing any of them. If one fails, no
// partial roster (or detour set) is left behind. Restore in reverse order
// because more than one site can occupy a single page.
struct WriteSite {
    std::uint8_t* address = nullptr;
    std::array<std::uint8_t, 6> bytes{};
    std::size_t size = 0;
    DWORD protection = 0;
};

bool WriteSites(const std::span<WriteSite> sites) {
    std::size_t unlocked = 0;
    for (auto& site : sites) {
        if (!VirtualProtect(site.address, site.size, PAGE_EXECUTE_READWRITE, &site.protection)) {
            break;
        }
        ++unlocked;
    }
    const bool ready = unlocked == sites.size();
    if (ready) {
        for (const auto& site : sites) {
            std::memcpy(site.address, site.bytes.data(), site.size);
            FlushInstructionCache(GetCurrentProcess(), site.address, site.size);
        }
    }
    while (unlocked > 0) {
        const auto& site = sites[--unlocked];
        DWORD previous;
        VirtualProtect(site.address, site.size, site.protection, &previous);
    }
    return ready;
}

template <typename Fn>
WriteSite JumpSite(const std::uint32_t address, const std::size_t size, const Fn target) {
    WriteSite site{At(address), {}, size};
    site.bytes.fill(0x90);
    site.bytes[0] = 0xE9;
    const auto next = reinterpret_cast<std::uintptr_t>(site.address + 5);
    const auto displacement = reinterpret_cast<std::uintptr_t>(target) - next;
    std::memcpy(site.bytes.data() + 1, &displacement, sizeof(displacement));
    return site;
}

template <typename Fn>
WriteSite PointerSite(const std::uint32_t address, const Fn target) {
    WriteSite site{At(address), {}, sizeof(target)};
    std::memcpy(site.bytes.data(), &target, sizeof(target));
    return site;
}

WriteSite RosterSite(const std::uint32_t address, const bool four) {
    return {At(address), {static_cast<std::uint8_t>(four ? 4 : 3)}, 1};
}

bool ApplyRosterLimit(const bool four) {
    if (four == g_applied) {
        return true;
    }
    if (g_patch_failed) {
        return false;
    }
    std::array<WriteSite, kRosterLimits.size()> sites{};
    for (std::size_t index = 0; index < sites.size(); ++index) {
        auto* const limit = At(kRosterLimits[index]);
        if (*limit != (g_applied ? 4 : 3)) {
            g_patch_failed = true;
            break;
        }
        sites[index] = RosterSite(kRosterLimits[index], four);
    }
    if (!g_patch_failed && WriteSites(sites)) {
        g_applied = four;
        Log(four ? "four_party_combat applied=4" : "four_party_combat applied=3");
        return true;
    }
    g_patch_failed = true;
    Log("four_party_combat could not change roster limits");
    return false;
}

bool IsCombatActive() {
    if (g_in_combat_dispatch) {
        return true;
    }
    const auto* const manager = *At<const std::uint8_t* const*>(kGameManager);
    if (!manager) {
        return false;
    }
    const auto* const state = *reinterpret_cast<const void* const*>(manager + kGameManagerActiveState);
    return state &&
        (*reinterpret_cast<CombatUpdateFn const* const*>(state))[kStateUpdateVtableIndex] ==
            *At<CombatUpdateFn const*>(kCombatUpdateSlot);
}

bool IsForeground() {
    DWORD process = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &process);
    return process == GetCurrentProcessId();
}

void TogglePartyMode() {
    const bool desired = !PartyEnabled();
    if (!g_host.save_enabled(desired ? 1 : 0)) {
        Log("four_party_combat settings save failed");
        return;
    }
    if (desired != g_applied) {
        Log(desired ? "four_party_combat pending=4" : "four_party_combat pending=3");
    }
}

const Vec3* __fastcall HookFormation(void* self, void*) {
    using GetSlotFn = int (__thiscall*)(void*);
    const auto get_slot = (*static_cast<GetSlotFn**>(self))[5];
    const auto slot = get_slot(self);
    if (g_applied) {
        return slot >= 0 && slot < 4 ? &kFourPartyPos[slot] : At<const Vec3*>(kFallbackPosition);
    }
    return slot < 3 ? At<const Vec3*>(kNativeFormation) + slot : At<const Vec3*>(kFallbackPosition);
}

int __fastcall HookMovePlayerIcon(void* self, void*, const int slot, const float progress) {
    g_main_window = self;
    return g_original_move_icon(self, slot, progress);
}

char __fastcall HookRefreshRoleColours(void* self, void*) {
    g_role_window = self;
    return g_original_refresh_colours(self);
}

void ResetCombatHud() {
    g_main_window = nullptr;
    g_role_window = nullptr;
    if (!g_hud_needs_reset) {
        return;
    }
    g_hud_needs_reset = false;
    try {
        four_party::UpdateHud(false, nullptr, nullptr);
    } catch (...) {
        Log("four_party_combat could not restore the native HUD");
    }
}

int __fastcall HookCombatEnter(void* self, void*, const int previous_state, void* arguments) {
    // This is before the native Entry routine creates the battle roster, even
    // if there was no intervening rendered scene after the previous battle.
    ResetCombatHud();
    ApplyRosterLimit(PartyEnabled());
    g_in_combat_dispatch = true;
    const int result = g_original_combat_enter(self, previous_state, arguments);
    g_in_combat_dispatch = false;
    return result;
}

int __fastcall HookCombatUpdate(void* self, void*, const float delta, const int arg2, const int arg3) {
    g_in_combat_dispatch = true;
    if (g_applied) {
        g_hud_needs_reset = true;
        try {
            four_party::UpdateHud(true, g_main_window, g_role_window);
        } catch (...) {
            // Keep the native update running if optional CEGUI resources are unavailable.
        }
    }
    const int result = g_original_combat_update(self, delta, arg2, arg3);
    g_in_combat_dispatch = false;
    if (!IsCombatActive()) {
        ResetCombatHud();
    }
    return result;
}

struct CeguiString {
    const CeguiBindings& api;
    OpaqueCeguiString value{};
    CeguiString(const CeguiBindings& bindings, const char* text) : api(bindings) {
        api.cegui_string_ctor_from_ansi(&value, text);
    }
    ~CeguiString() { api.cegui_string_dtor(&value); }
};

void* FindWindow(const CeguiBindings& api, void* manager, const char* name) {
    const CeguiString key(api, name);
    return api.window_manager_is_window_present(manager, &key.value)
        ? api.window_manager_get_window(manager, &key.value) : nullptr;
}

void* FindVisibleQueue(const CeguiBindings& api, void* manager) {
    void* const root = FindWindow(api, manager, "roleStateWindow/Root");
    void* const first_role = FindWindow(api, manager, "roleStateWindow/RolePanel1");
    return root && first_role && api.window_is_visible(root, false) &&
        api.window_is_visible(first_role, false) ? root : nullptr;
}

struct QueueBindings {
    using CreateWindow = void* (__thiscall*)(void*, const void*, const void*);
    using AddChild = void (__thiscall*)(void*, void*);
    using SetProperty = void (__thiscall*)(void*, const void*, const void*);
    using SetText = void (__thiscall*)(void*, const void*);
    using Utf8Ctor = void (__thiscall*)(void*, const unsigned char*);
    using SetFlag = void (__thiscall*)(void*, bool);
    using IsHit = bool (__thiscall*)(const void*, const void*);

    const HMODULE module = GetModuleHandleW(L"CEGUIBase.dll");
    const CreateWindow create = Bind<CreateWindow>("?createWindow@WindowManager@CEGUI@@QAEPAVWindow@2@ABVString@2@0@Z");
    const AddChild add_child = Bind<AddChild>("?addChildWindow@Window@CEGUI@@QAEXPAV12@@Z");
    const SetProperty set_property = Bind<SetProperty>("?setProperty@Window@CEGUI@@QAEXABVString@2@0@Z");
    const SetText set_text = Bind<SetText>("?setText@Window@CEGUI@@QAEXABVString@2@@Z");
    const Utf8Ctor utf8_ctor = Bind<Utf8Ctor>("??0String@CEGUI@@QAE@PBE@Z");
    const SetFlag set_on_top = Bind<SetFlag>("?setAlwaysOnTop@Window@CEGUI@@QAEX_N@Z");
    const IsHit is_hit = Bind<IsHit>("?isHit@Window@CEGUI@@UBE_NABVVector2@2@@Z");

    template <typename Fn>
    Fn Bind(const char* name) const { return reinterpret_cast<Fn>(GetProcAddress(module, name)); }

    bool Ready() const {
        return create && add_child && set_property && set_text && utf8_ctor && set_on_top &&
            is_hit;
    }
};

constexpr char kQueueButton[] = "roleStateWindow/BtnFourPartyCombat";

const QueueBindings& GetQueueBindings() {
    static const QueueBindings queue;
    return queue;
}

UiViewportPlan CurrentQueueViewport() {
    const auto* const config = *At<const int* const*>(ida::kGameConfigGlobal);
    if (!config || !g_host.widescreen_viewport()) {
        return {};
    }
    return BuildActiveUiViewportPlan(config[0], config[1]);
}

void UpdateQueueButton() {
    CeguiBindings api{};
    if (!TryGetCeguiBindings(&api, nullptr)) {
        return;
    }
    void* const manager = api.get_window_manager_singleton_ptr();
    void* const root = manager ? FindVisibleQueue(api, manager) : nullptr;
    if (!root) {
        return;
    }
    const auto& queue = GetQueueBindings();
    if (!queue.Ready()) {
        return;
    }
    void* button = FindWindow(api, manager, kQueueButton);
    if (!button) {
        const CeguiString type(api, "OiramLook/StaticText");
        const CeguiString name(api, kQueueButton);
        button = queue.create(manager, &type.value, &name.value);
        if (!button) {
            return;
        }
        queue.add_child(root, button);
        queue.set_on_top(button, true);
        api.window_set_clipped_by_parent(button, false);
        const auto set_property = [&](const char* key, const char* value) {
            const CeguiString property(api, key);
            const CeguiString content(api, value);
            queue.set_property(button, &property.value, &content.value);
        };
        set_property("Font", "system");
        set_property("HorzFormatting", "HorzCentred");
        set_property("VertFormatting", "VertCentred");
        set_property("FrameEnabled", "False");
        set_property("BackgroundEnabled", "True");
        api.window_set_window_size(button, {{0, 114}, {0, 28}});
    }
    const auto plan = CurrentQueueViewport();
    const float width = plan.apply && !plan.use_original_variant ? plan.logical_width : 800.0F;
    api.window_set_window_position(button, {{0, 280.0F + width * 0.5F}, {0, 158}});

    const auto* label = PartyEnabled() ? u8"出战：4人" : u8"出战：3人";
    if (std::strcmp(api.cegui_string_c_str(api.window_get_text(button)),
                    reinterpret_cast<const char*>(label)) == 0) {
        return;
    }
    OpaqueCeguiString text{};
    queue.utf8_ctor(&text, reinterpret_cast<const unsigned char*>(label));
    queue.set_text(button, &text);
    api.cegui_string_dtor(&text);
}

void __fastcall HookRenderGui(void* self, void*) {
    try {
        if (!IsCombatActive()) {
            ResetCombatHud();
            ApplyRosterLimit(PartyEnabled());
        }
        UpdateQueueButton();
    } catch (...) {
        // The optional queue control cannot prevent PAL4 from rendering its GUI.
    }
    g_original_render_gui(self);
}

std::int32_t PAL4_MOD_CALL Change(const std::int32_t enabled) {
    const bool four = enabled != 0;
    if (!g_installed || g_patch_failed) {
        return 0;
    }
    return PartyEnabled() == four || IsCombatActive() || ApplyRosterLimit(four);
}

std::int32_t PAL4_MOD_CALL Install(
    const Pal4FourPartyHostV1* host, char* error, const std::uint32_t capacity) {
    const auto fail = [&](const char* message) {
        if (error && capacity > 0) {
            const auto size = (std::min)(std::strlen(message), static_cast<std::size_t>(capacity - 1));
            std::memcpy(error, message, size);
            error[size] = '\0';
        }
        return 0;
    };
    if (error && capacity > 0) {
        error[0] = '\0';
    }
    if (g_installed) {
        return 1;
    }
    if (!host || host->struct_size < sizeof(*host) || !host->image_base || !host->log ||
        !host->enabled || !host->save_enabled || !host->widescreen_viewport) {
        return fail("four-party host services are unavailable");
    }
    const auto* const dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(host->image_base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0) {
        return fail("unsupported game image");
    }
    const auto* const nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(host->image_base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE ||
        nt->OptionalHeader.SizeOfImage <= kGameManager - ida::kLaunchExeBase + sizeof(void*)) {
        return fail("unsupported game image");
    }
    g_host = *host;

    constexpr std::array<std::uint8_t, 5> formation{0x8B, 0x01, 0xFF, 0x50, 0x14};
    constexpr std::array<std::uint8_t, 6> move_icon{0x83, 0xEC, 0x08, 0x56, 0x8B, 0xF1};
    constexpr std::array<std::uint8_t, 6> role{0x81, 0xEC, 0x60, 0x01, 0x00, 0x00};
    const HMODULE cegui = GetModuleHandleW(L"CEGUIBase.dll");
    const auto render_gui = reinterpret_cast<RenderGuiFn>(
        cegui ? GetProcAddress(cegui, "?renderGUI@System@CEGUI@@QAEXXZ") : nullptr);
    if (!std::equal(formation.begin(), formation.end(), At(kFormation)) ||
        !std::equal(move_icon.begin(), move_icon.end(), At(kMovePlayerIcon)) ||
        !std::equal(role.begin(), role.end(), At(kRefreshRoleColours)) ||
        *At<void* const*>(kCombatEnterSlot) != At<void*>(kCombatEnter) ||
        *At<void* const*>(kCombatUpdateSlot) != At<void*>(kCombatUpdate) ||
        !render_gui || *At<RenderGuiFn const*>(kRenderGuiIat) != render_gui) {
        return fail("PAL4 1.1 combat or CEGUI fingerprint mismatch");
    }
    constexpr std::array<std::uint8_t, 4> compare_opcode{0xFF, 0xF8, 0xF8, 0xF8};
    for (std::size_t index = 0; index < kRosterLimits.size(); ++index) {
        const auto* const instruction = At(kRosterLimits[index] - 2);
        if (instruction[0] != 0x83 || instruction[1] != compare_opcode[index] ||
            instruction[2] != 3) {
            return fail("PAL4 1.1 roster limit fingerprint mismatch");
        }
    }

    // Both capture prologues were verified above and contain no PC-relative instructions.
    constexpr std::size_t trampoline_stride = 16;
    auto* const trampolines = static_cast<std::uint8_t*>(VirtualAlloc(
        nullptr, trampoline_stride * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    if (!trampolines) {
        return fail("cannot allocate combat trampolines");
    }
    const auto prepare = [](auto* dest, const auto& prologue, auto* resume) {
        std::copy(prologue.begin(), prologue.end(), dest);
        auto* const jump = dest + prologue.size();
        jump[0] = 0xE9;
        const auto offset = reinterpret_cast<std::uintptr_t>(resume) -
            reinterpret_cast<std::uintptr_t>(jump + 5);
        std::memcpy(jump + 1, &offset, sizeof(offset));
    };
    prepare(trampolines, move_icon, At(kMovePlayerIcon) + move_icon.size());
    prepare(trampolines + trampoline_stride, role, At(kRefreshRoleColours) + role.size());
    DWORD prev;
    if (!VirtualProtect(trampolines, trampoline_stride * 2, PAGE_EXECUTE_READ, &prev)) {
        VirtualFree(trampolines, 0, MEM_RELEASE);
        return fail("cannot make combat trampolines executable");
    }
    FlushInstructionCache(GetCurrentProcess(), trampolines, trampoline_stride * 2);
    g_original_move_icon = reinterpret_cast<MovePlayerIconFn>(trampolines);
    g_original_refresh_colours = reinterpret_cast<RefreshRoleColoursFn>(trampolines + trampoline_stride);
    g_original_combat_enter = At<CombatEnterFn>(kCombatEnter);
    g_original_combat_update = At<CombatUpdateFn>(kCombatUpdate);
    g_original_render_gui = render_gui;
    constexpr std::size_t detour_count = 6;
    std::array<WriteSite, detour_count + kRosterLimits.size()> sites{
        JumpSite(kFormation, formation.size(), &HookFormation),
        JumpSite(kMovePlayerIcon, move_icon.size(), &HookMovePlayerIcon),
        JumpSite(kRefreshRoleColours, role.size(), &HookRefreshRoleColours),
        PointerSite(kCombatEnterSlot, &HookCombatEnter),
        PointerSite(kCombatUpdateSlot, &HookCombatUpdate),
        PointerSite(kRenderGuiIat, &HookRenderGui),
    };
    const bool four = PartyEnabled();
    if (four) {
        for (std::size_t index = 0; index < kRosterLimits.size(); ++index) {
            sites[detour_count + index] = RosterSite(kRosterLimits[index], true);
        }
    }
    four_party::SetHudImageBase(g_host.image_base);
    if (!WriteSites(std::span(sites).first(four ? sites.size() : detour_count))) {
        VirtualFree(trampolines, 0, MEM_RELEASE);
        return fail("cannot install combat detours and roster limits");
    }
    g_applied = four;
    g_installed = true;
    if (four) {
        Log("four_party_combat applied=4");
    }
    Log(four ? "four_party_combat installed (4)" : "four_party_combat installed (3)");
    return 1;
}

std::int32_t PAL4_MOD_CALL HandleInput(
    const std::uint32_t message, const std::uintptr_t key, const std::intptr_t data) {
    if (!g_installed || g_patch_failed) {
        return false;
    }
    if (key == VK_F10) {
        if (message == WM_KEYDOWN || message == WM_SYSKEYDOWN) {
            if ((data & (1L << 30)) == 0) {
                TogglePartyMode();
            }
            return true;
        }
        if (message == WM_KEYUP || message == WM_SYSKEYUP) {
            return true;
        }
    }
    if (message == WM_LBUTTONUP && g_consume_mouse_up) {
        g_consume_mouse_up = false;
        return true;
    }
    if (message != WM_LBUTTONDOWN) {
        return false;
    }
    g_consume_mouse_up = false;
    try {
        CeguiBindings api{};
        if (!TryGetCeguiBindings(&api, nullptr)) {
            return false;
        }
        void* const manager = api.get_window_manager_singleton_ptr();
        if (!manager || !FindVisibleQueue(api, manager)) {
            return false;
        }
        const auto& queue = GetQueueBindings();
        void* const button = FindWindow(api, manager, kQueueButton);
        if (!queue.Ready() || !button) {
            return false;
        }
        const auto packed = static_cast<LPARAM>(data);
        float position[] = {
            static_cast<float>(static_cast<short>(LOWORD(packed))),
            static_cast<float>(static_cast<short>(HIWORD(packed))),
        };
        const auto plan = CurrentQueueViewport();
        if (plan.apply && !plan.use_original_variant &&
            !PhysicalToUiLogical(plan, position[0], position[1], &position[0], &position[1])) {
            return false;
        }
        if (queue.is_hit(button, position)) {
            TogglePartyMode();
            g_consume_mouse_up = true;
        }
    } catch (...) {
        // A missing queue widget must not interfere with native input.
    }
    return g_consume_mouse_up;
}

std::int32_t PAL4_MOD_CALL HandleGamepadY(const std::int32_t pressed, const std::int32_t just_pressed) {
    if (!pressed || just_pressed) {
        g_consume_y = false;
    }
    if (g_installed && !g_patch_failed && just_pressed && IsForeground() && !IsCombatActive()) {
        CeguiBindings api{};
        try {
            if (TryGetCeguiBindings(&api, nullptr)) {
                void* const manager = api.get_window_manager_singleton_ptr();
                if (manager && FindVisibleQueue(api, manager)) {
                    g_consume_y = true;
                    TogglePartyMode();
                }
            }
        } catch (...) {
            // A missing queue widget must not interfere with controller input.
        }
    }
    return g_consume_y;
}

std::int32_t PAL4_MOD_CALL OwnsLayout(const void* panel) {
    return g_installed && four_party::OwnsStatusCardLayout(panel);
}

}  // namespace

const Pal4FourPartyV1& LegacyFourPartyImplementation() noexcept {
    static const Pal4FourPartyV1 implementation{
        sizeof(Pal4FourPartyV1), &Install, &Change, &HandleInput, &HandleGamepadY, &OwnsLayout};
    return implementation;
}

}  // namespace pal4::inject
