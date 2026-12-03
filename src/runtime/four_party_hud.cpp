#include "four_party_hud.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include "cegui_bindings.h"
#include "pal4inject/ida_addresses.h"
#include "runtime_state.h"
namespace pal4::inject {
namespace {
std::uintptr_t Resolve(std::uint32_t address) {
    auto& state = GetRuntimeState();
    auto base = state.MainModuleBase();
    if (!base) { base = reinterpret_cast<std::uintptr_t>(GetModuleHandleA(nullptr)); state.SetMainModuleBase(base); }
    return base ? ida::ResolveRuntimeAddress(base, address) : 0;
}
// ---- CEGUI 0.4/0.5 ABI bindings ----
struct CeguiUDim { float scale; float offset; };
struct CeguiUVector2 { CeguiUDim x; CeguiUDim y; };
struct CeguiVector2 { float x; float y; };
struct OpaqueCeguiString { char storage[160]; };

using WmGetSingletonPtrFn = void*(__cdecl*)();
using WmIsWindowPresentFn = bool(__thiscall*)(void*, const void*);
using WmGetWindowFn = void*(__thiscall*)(void*, const void*);
using WmCreateWindowFn = void*(__thiscall*)(void*, const void*, const void*);
using McGetSingletonPtrFn = void*(__cdecl*)();
using McGetPositionFn = CeguiVector2*(__thiscall*)(void*, CeguiVector2*);
using WinAddChildFn = void(__thiscall*)(void*, void*);
using WinSetPropertyFn = void(__thiscall*)(void*, const void*, const void*);
using WinSetTextFn = void(__thiscall*)(void*, const void*);
using WinSetVisibleFn = void(__thiscall*)(void*, bool);
using WinIsVisibleFn = bool(__thiscall*)(const void*, bool);
using WinIsHitFn = bool(__thiscall*)(const void*, const CeguiVector2&);
using WinSetAlphaFn = void(__thiscall*)(void*, float);
using WinSetAlwaysOnTopFn = void(__thiscall*)(void*, bool);
using WinSetClippedFn = void(__thiscall*)(void*, bool);
using WinGetWindowPosFn = const CeguiUVector2*(__thiscall*)(void*);
using WinSetWindowPosFn = void(__thiscall*)(void*, const CeguiUVector2&);
using WinSetWindowSizeFn = void(__thiscall*)(void*, const CeguiUVector2&);
using WinSetPosAbsFn = void(__thiscall*)(void*, int, const CeguiVector2&);
using WinSetWidthAbsFn = void(__thiscall*)(void*, int, float);
using StaticImgSetImagePtrFn = void(__thiscall*)(void*, const void*);
using StaticImgSetImagePairFn = void(__thiscall*)(void*, const void*, const void*);
using StrCtorFn = void(__thiscall*)(void*, const char*);
using StrCtorUtf8Fn = void(__thiscall*)(void*, const unsigned char*);
using StrDtorFn = void(__thiscall*)(void*);

struct CeguiApi {
    bool ready = false;
    WmGetSingletonPtrFn wm_get_ptr = nullptr;
    WmIsWindowPresentFn wm_is_present = nullptr;
    WmGetWindowFn wm_get_window = nullptr;
    WmCreateWindowFn wm_create_window = nullptr;
    McGetSingletonPtrFn mc_get_ptr = nullptr;
    McGetPositionFn mc_get_pos = nullptr;
    WinAddChildFn win_add_child = nullptr;
    WinSetPropertyFn win_set_property = nullptr;
    WinSetTextFn win_set_text = nullptr;
    WinSetVisibleFn win_set_visible = nullptr;
    WinIsVisibleFn win_is_visible = nullptr;
    WinIsHitFn win_is_hit = nullptr;
    WinSetAlphaFn win_set_alpha = nullptr;
    WinSetAlwaysOnTopFn win_set_always_on_top = nullptr;
    WinSetClippedFn win_set_clipped = nullptr;
    WinGetWindowPosFn win_get_pos = nullptr;
    WinSetWindowPosFn win_set_pos = nullptr;
    WinSetWindowSizeFn win_set_size = nullptr;
    WinSetPosAbsFn win_set_pos_abs = nullptr;
    WinSetWidthAbsFn win_set_width_abs = nullptr;
    StaticImgSetImagePtrFn img_set_ptr = nullptr;
    StaticImgSetImagePairFn img_set_pair = nullptr;
    StrCtorFn str_ctor = nullptr;
    StrCtorUtf8Fn str_ctor_utf8 = nullptr;
    StrDtorFn str_dtor = nullptr;
};

CeguiApi g_cegui;

struct ScopedCeguiStr {
    OpaqueCeguiString buf;
    explicit ScopedCeguiStr(const char* s) { g_cegui.str_ctor(&buf, s ? s : ""); }
    ~ScopedCeguiStr() { g_cegui.str_dtor(&buf); }
    const void* ptr() const { return &buf; }
};

struct ScopedCeguiUtf8 {
    OpaqueCeguiString buf;
    explicit ScopedCeguiUtf8(const char* utf8) {
        g_cegui.str_ctor_utf8(&buf, reinterpret_cast<const unsigned char*>(utf8 ? utf8 : ""));
    }
    ~ScopedCeguiUtf8() { g_cegui.str_dtor(&buf); }
    const void* ptr() const { return &buf; }
};

bool InitCeguiApi() {
    if (g_cegui.ready) return true;
    HMODULE mod = GetModuleHandleA("CEGUIBase.dll");
    if (!mod) return false;

    auto resolve = [mod](const char* sym) -> FARPROC {
        return GetProcAddress(mod, sym);
    };

    g_cegui.wm_get_ptr = reinterpret_cast<WmGetSingletonPtrFn>(
        resolve("?getSingletonPtr@WindowManager@CEGUI@@SAPAV12@XZ"));
    g_cegui.wm_is_present = reinterpret_cast<WmIsWindowPresentFn>(
        resolve("?isWindowPresent@WindowManager@CEGUI@@QBE_NABVString@2@@Z"));
    g_cegui.wm_get_window = reinterpret_cast<WmGetWindowFn>(
        resolve("?getWindow@WindowManager@CEGUI@@QBEPAVWindow@2@ABVString@2@@Z"));
    g_cegui.wm_create_window = reinterpret_cast<WmCreateWindowFn>(
        resolve("?createWindow@WindowManager@CEGUI@@QAEPAVWindow@2@ABVString@2@0@Z"));
    g_cegui.mc_get_ptr = reinterpret_cast<McGetSingletonPtrFn>(
        resolve("?getSingletonPtr@MouseCursor@CEGUI@@SAPAV12@XZ"));
    g_cegui.mc_get_pos = reinterpret_cast<McGetPositionFn>(
        resolve("?getPosition@MouseCursor@CEGUI@@QBE?AVVector2@2@XZ"));
    g_cegui.win_add_child = reinterpret_cast<WinAddChildFn>(
        resolve("?addChildWindow@Window@CEGUI@@QAEXPAV12@@Z"));
    g_cegui.win_set_property = reinterpret_cast<WinSetPropertyFn>(
        resolve("?setProperty@Window@CEGUI@@QAEXABVString@2@0@Z"));
    g_cegui.win_set_text = reinterpret_cast<WinSetTextFn>(
        resolve("?setText@Window@CEGUI@@QAEXABVString@2@@Z"));
    g_cegui.win_set_visible = reinterpret_cast<WinSetVisibleFn>(
        resolve("?setVisible@Window@CEGUI@@QAEX_N@Z"));
    g_cegui.win_is_visible = reinterpret_cast<WinIsVisibleFn>(
        resolve("?isVisible@Window@CEGUI@@QBE_N_N@Z"));
    g_cegui.win_is_hit = reinterpret_cast<WinIsHitFn>(
        resolve("?isHit@Window@CEGUI@@UBE_NABVVector2@2@@Z"));
    g_cegui.win_set_alpha = reinterpret_cast<WinSetAlphaFn>(
        resolve("?setAlpha@Window@CEGUI@@QAEXM@Z"));
    g_cegui.win_set_always_on_top = reinterpret_cast<WinSetAlwaysOnTopFn>(
        resolve("?setAlwaysOnTop@Window@CEGUI@@QAEX_N@Z"));
    g_cegui.win_set_clipped = reinterpret_cast<WinSetClippedFn>(
        resolve("?setClippedByParent@Window@CEGUI@@QAEX_N@Z"));
    g_cegui.win_get_pos = reinterpret_cast<WinGetWindowPosFn>(
        resolve("?getWindowPosition@Window@CEGUI@@QBEABVUVector2@2@XZ"));
    g_cegui.win_set_pos = reinterpret_cast<WinSetWindowPosFn>(
        resolve("?setWindowPosition@Window@CEGUI@@QAEXABVUVector2@2@@Z"));
    g_cegui.win_set_size = reinterpret_cast<WinSetWindowSizeFn>(
        resolve("?setWindowSize@Window@CEGUI@@QAEXABVUVector2@2@@Z"));
    g_cegui.win_set_pos_abs = reinterpret_cast<WinSetPosAbsFn>(
        resolve("?setPosition@Window@CEGUI@@QAEXW4MetricsMode@2@ABVVector2@2@@Z"));
    g_cegui.win_set_width_abs = reinterpret_cast<WinSetWidthAbsFn>(
        resolve("?setWidth@Window@CEGUI@@QAEXW4MetricsMode@2@M@Z"));
    g_cegui.img_set_ptr = reinterpret_cast<StaticImgSetImagePtrFn>(
        resolve("?setImage@StaticImage@CEGUI@@QAEXPBVImage@2@@Z"));
    g_cegui.img_set_pair = reinterpret_cast<StaticImgSetImagePairFn>(
        resolve("?setImage@StaticImage@CEGUI@@QAEXABVString@2@0@Z"));
    g_cegui.str_ctor = reinterpret_cast<StrCtorFn>(
        resolve("??0String@CEGUI@@QAE@PBD@Z"));
    g_cegui.str_ctor_utf8 = reinterpret_cast<StrCtorUtf8Fn>(
        resolve("??0String@CEGUI@@QAE@PBE@Z"));
    g_cegui.str_dtor = reinterpret_cast<StrDtorFn>(
        resolve("??1String@CEGUI@@QAE@XZ"));

    g_cegui.ready = g_cegui.wm_get_ptr && g_cegui.wm_is_present && g_cegui.wm_get_window &&
                    g_cegui.wm_create_window && g_cegui.mc_get_ptr && g_cegui.mc_get_pos &&
                    g_cegui.win_add_child && g_cegui.win_set_property && g_cegui.win_set_text &&
                    g_cegui.win_set_visible && g_cegui.win_is_visible && g_cegui.win_is_hit &&
                    g_cegui.win_set_alpha && g_cegui.win_set_always_on_top &&
                    g_cegui.win_set_clipped && g_cegui.win_get_pos && g_cegui.win_set_pos &&
                    g_cegui.win_set_size && g_cegui.win_set_pos_abs && g_cegui.win_set_width_abs &&
                    g_cegui.img_set_ptr && g_cegui.img_set_pair && g_cegui.str_ctor &&
                    g_cegui.str_ctor_utf8 && g_cegui.str_dtor;
    return g_cegui.ready;
}

void* GetWindowIfPresent(void* wm, const char* name) {
    ScopedCeguiStr s(name);
    if (!g_cegui.wm_is_present(wm, s.ptr())) return nullptr;
    return g_cegui.wm_get_window(wm, s.ptr());
}

void SetProp(void* win, const char* key, const char* val) {
    if (!win) return;
    ScopedCeguiStr k(key);
    ScopedCeguiStr v(val);
    g_cegui.win_set_property(win, k.ptr(), v.ptr());
}

void SetRect(void* win, float x, float y, float w, float h) {
    if (!win) return;
    CeguiUVector2 pos = {{0.0f, x}, {0.0f, y}};
    CeguiUVector2 sz = {{0.0f, w}, {0.0f, h}};
    g_cegui.win_set_pos(win, pos);
    g_cegui.win_set_size(win, sz);
}

void* CreateChild(void* wm, void* parent, const char* type, const char* name,
                  float x, float y, float w, float h) {
    void* existing = GetWindowIfPresent(wm, name);
    if (existing) return existing;
    ScopedCeguiStr t(type);
    ScopedCeguiStr n(name);
    void* win = g_cegui.wm_create_window(wm, t.ptr(), n.ptr());
    if (!win) return nullptr;
    g_cegui.win_add_child(parent, win);
    SetRect(win, x, y, w, h);
    SetProp(win, "UnifiedMaxSize", "{{1.000000,0.000000},{1.000000,0.000000}}");
    return win;
}
// ---- 4th-Hero Combat HUD & ATB Icon ----
struct FourthHeroUi {
    void* frame = nullptr;
    void* kuang = nullptr;
    void* bar_hp = nullptr;
    void* bar_rage = nullptr;
    void* bar_mp = nullptr;
    void* txt_hp = nullptr;
    void* txt_rage = nullptr;
    void* txt_mp = nullptr;
    void* portrait = nullptr;
    void* name_bg = nullptr;
    void* name_img = nullptr;
    void* status_panel = nullptr;
    void* status_icons[10] = {};
    void* atb_icon = nullptr;
    int last_role_id = -1;
    bool saved_orig_x = false;
    bool moved_for_4party = false;
    bool sub_visible[3] = {};
    CeguiUDim orig_x[3] = {};
};

FourthHeroUi g_ui4;
void* g_role_root = nullptr;
void* g_main_root = nullptr;
void* g_wm = nullptr;

void EnsureFourthHeroWidgets(void* wm) {
    void* panel_role_state = GetWindowIfPresent(wm, "CombatRoleState/PanelRoleState");
    if (panel_role_state) {
        g_cegui.win_set_clipped(panel_role_state, false);
        void* existing_frame = GetWindowIfPresent(wm, "CombatRoleState/ImageFrame4");
        if (!existing_frame) {
            g_ui4.last_role_id = -1;
            g_ui4.frame = CreateChild(wm, panel_role_state, "OiramLook/StaticImage",
                                      "CombatRoleState/ImageFrame4", 772.0f, 0.0f, kFourPartyStatusCardWidth, 142.0f);
            if (g_ui4.frame) {
                g_cegui.win_set_clipped(g_ui4.frame, false);
                SetProp(g_ui4.frame, "BackgroundColours", "tl:FFDFDFDF tr:FFDFDFDF bl:FFDFDFDF br:FFDFDFDF");

                g_ui4.kuang = CreateChild(wm, g_ui4.frame, "OiramLook/StaticImage",
                                          "CombatRoleState/zhangdoukuang4", 23.0f, 31.0f, 182.0f, 108.0f);
                if (g_ui4.kuang) {
                    g_cegui.win_set_clipped(g_ui4.kuang, false);
                    SetProp(g_ui4.kuang, "Image", "set:kuang20 image:touxiangkuang");
                    SetProp(g_ui4.kuang, "olNormalImage", "set:kuang20 image:touxiangkuang");

                    g_ui4.bar_hp = CreateChild(wm, g_ui4.kuang, "OiramLook/StaticImage",
                                               "CombatRoleState/ImageHp4", 107.0f, 15.0f, 72.0f, 4.0f);
                    SetProp(g_ui4.bar_hp, "Image", "set:gy0 image:hong");
                    SetProp(g_ui4.bar_hp, "olNormalImage", "set:gy0 image:hong");

                    g_ui4.bar_rage = CreateChild(wm, g_ui4.kuang, "OiramLook/StaticImage",
                                                 "CombatRoleState/ImageRage4", 107.0f, 38.0f, 72.0f, 4.0f);
                    SetProp(g_ui4.bar_rage, "Image", "set:gy0 image:lan");
                    SetProp(g_ui4.bar_rage, "olNormalImage", "set:gy0 image:lan");

                    g_ui4.bar_mp = CreateChild(wm, g_ui4.kuang, "OiramLook/StaticImage",
                                               "CombatRoleState/ImageMp4", 107.0f, 61.0f, 72.0f, 4.0f);
                    SetProp(g_ui4.bar_mp, "Image", "set:gy0 image:huang");
                    SetProp(g_ui4.bar_mp, "olNormalImage", "set:gy0 image:huang");
                }

                g_ui4.txt_mp = CreateChild(wm, g_ui4.frame, "OiramLook/StaticText",
                                           "CombatRoleState/StaticRoleMp4", 135.0f, 78.0f, 60.0f, 15.0f);
                if (g_ui4.txt_mp) g_cegui.win_set_always_on_top(g_ui4.txt_mp, true);
                SetProp(g_ui4.txt_mp, "Font", "Figures5");

                g_ui4.txt_rage = CreateChild(wm, g_ui4.frame, "OiramLook/StaticText",
                                             "CombatRoleState/StaticRoleRage4", 135.0f, 55.0f, 60.0f, 15.0f);
                if (g_ui4.txt_rage) g_cegui.win_set_always_on_top(g_ui4.txt_rage, true);
                SetProp(g_ui4.txt_rage, "Font", "Figures5");

                g_ui4.txt_hp = CreateChild(wm, g_ui4.frame, "OiramLook/StaticText",
                                           "CombatRoleState/StaticRoleHp4", 135.0f, 32.0f, 60.0f, 15.0f);
                if (g_ui4.txt_hp) g_cegui.win_set_always_on_top(g_ui4.txt_hp, true);
                SetProp(g_ui4.txt_hp, "Font", "Figures5");

                g_ui4.portrait = CreateChild(wm, g_ui4.frame, "OiramLook/StaticImage",
                                             "CombatRoleState/ImageRole4", 0.0f, 7.0f, 198.0f, 138.0f);
                if (g_ui4.portrait) {
                    g_cegui.win_set_always_on_top(g_ui4.portrait, true);
                    g_cegui.win_set_clipped(g_ui4.portrait, false);
                    SetProp(g_ui4.portrait, "HorzFormatting", "LeftAligned");

                    g_ui4.name_bg = CreateChild(wm, g_ui4.portrait, "OiramLook/StaticImage",
                                                "CombatRoleState/mingzikuang4", 3.0f, 10.0f, 21.0f, 86.0f);
                    if (g_ui4.name_bg) {
                        g_cegui.win_set_always_on_top(g_ui4.name_bg, true);
                        SetProp(g_ui4.name_bg, "Image", "set:gy0 image:mingzikuang");
                        SetProp(g_ui4.name_bg, "olNormalImage", "set:gy0 image:mingzikuang");

                        g_ui4.name_img = CreateChild(wm, g_ui4.name_bg, "OiramLook/StaticImage",
                                                     "CombatRoleState/ImgName4", 2.0f, 14.0f, 17.0f, 57.0f);
                    }

                    g_ui4.status_panel = CreateChild(wm, g_ui4.portrait, "OiramLook/StaticImage",
                                                     "CombatRoleState/StatusPanel4", 0.0f, 115.0f, 220.0f, 22.0f);
                    if (g_ui4.status_panel) {
                        g_cegui.win_set_always_on_top(g_ui4.status_panel, true);
                        g_cegui.win_set_clipped(g_ui4.status_panel, false);
                        for (int s = 0; s < 10; ++s) {
                            char sname[48];
                            wsprintfA(sname, "CombatRoleState/ImgStatus4%d", s);
                            g_ui4.status_icons[s] = CreateChild(
                                wm, g_ui4.status_panel, "OiramLook/StaticImage", sname,
                                static_cast<float>(s * 22), 0.0f, 22.0f, 22.0f);
                            if (g_ui4.status_icons[s]) {
                                g_cegui.win_set_visible(g_ui4.status_icons[s], false);
                            }
                        }
                    }
                }
            }
        } else {
            g_ui4.frame = existing_frame;
        }
    }

    void* main_root = GetWindowIfPresent(wm, "CombatMainWindow/Root");
    if (main_root) {
        void* existing_atb = GetWindowIfPresent(wm, "CombatMainWindow/StaticRole4");
        if (!existing_atb) {
            g_ui4.atb_icon = CreateChild(wm, main_root, "OiramLook/StaticImage",
                                         "CombatMainWindow/StaticRole4", 454.0f, 0.0f, 64.0f, 64.0f);
            if (g_ui4.atb_icon) {
                g_cegui.win_set_always_on_top(g_ui4.atb_icon, true);
                g_cegui.win_set_clipped(g_ui4.atb_icon, false);
            }
        } else {
            g_ui4.atb_icon = existing_atb;
        }
    }
}

void* GetAllyActorBySlot(int slot) {
    using GetActorMgrFn = void*(__cdecl*)();
    using GetBySlotFn = void*(__thiscall*)(void*, int);
    void* mgr = reinterpret_cast<GetActorMgrFn>(Resolve(0x00529770))();
    if (!mgr) return nullptr;
    return reinterpret_cast<GetBySlotFn>(Resolve(0x0053B390))(static_cast<char*>(mgr) + 0x20, slot);
}

int GetActorCurAttr(void* actor, int attr_id) {
    using GetAttrFn = int(__thiscall*)(void*, int);
    void** vt = *reinterpret_cast<void***>(actor);
    return reinterpret_cast<GetAttrFn>(vt[0x34 / 4])(actor, attr_id);
}

int GetActorMaxAttr(void* actor, int attr_id) {
    using GetAttrFn = int(__thiscall*)(void*, int);
    void** vt = *reinterpret_cast<void***>(actor);
    return reinterpret_cast<GetAttrFn>(vt[0x30 / 4])(actor, attr_id);
}

int GetActorHpState(void* actor) {
    using GetStateFn = int(__thiscall*)(void*);
    void** vt = *reinterpret_cast<void***>(actor);
    return reinterpret_cast<GetStateFn>(vt[0xA8 / 4])(actor);
}

bool IsActorDead(void* actor) {
    using IsDeadFn = bool(__thiscall*)(void*);
    return reinterpret_cast<IsDeadFn>(Resolve(0x00585350))(actor);
}

float GetActorAtbProgress(void* actor) {
    using GetAtbFn = float(__thiscall*)(void*);
    return reinterpret_cast<GetAtbFn>(Resolve(0x00529700))(static_cast<char*>(actor) + 0x2CC);
}

const void* GetRolePortraitImage(int role_id) {
    using GetPortraitFn = const void*(__cdecl*)(int, int, int);
    return reinterpret_cast<GetPortraitFn>(Resolve(0x004AC3C0))(role_id, 1, 0);
}

void UpdateHud(bool enabled, void* combat_main_window, void* combat_role_state_window) {

    if (!InitCeguiApi()) return;
    void* wm = g_cegui.wm_get_ptr();
    if (!wm) return;

    void* role_root = GetWindowIfPresent(wm, "CombatRoleState/PanelRoleState");
    void* main_root = GetWindowIfPresent(wm, "CombatMainWindow/Root");
    if (role_root != g_role_root || main_root != g_main_root || wm != g_wm) {
        g_ui4 = FourthHeroUi{};
        g_role_root = role_root; g_main_root = main_root; g_wm = wm;
    }
    void* const old_portrait = g_ui4.portrait;
    void* const old_name_img = g_ui4.name_img;
    void* const old_atb = g_ui4.atb_icon;
    if (enabled) EnsureFourthHeroWidgets(wm);
    // WindowManager is authoritative; never trust widget pointers after layout reload.
    g_ui4.frame = GetWindowIfPresent(wm, "CombatRoleState/ImageFrame4");
    g_ui4.kuang = GetWindowIfPresent(wm, "CombatRoleState/zhangdoukuang4");
    g_ui4.bar_hp = GetWindowIfPresent(wm, "CombatRoleState/ImageHp4");
    g_ui4.bar_rage = GetWindowIfPresent(wm, "CombatRoleState/ImageRage4");
    g_ui4.bar_mp = GetWindowIfPresent(wm, "CombatRoleState/ImageMp4");
    g_ui4.txt_hp = GetWindowIfPresent(wm, "CombatRoleState/StaticRoleHp4");
    g_ui4.txt_rage = GetWindowIfPresent(wm, "CombatRoleState/StaticRoleRage4");
    g_ui4.txt_mp = GetWindowIfPresent(wm, "CombatRoleState/StaticRoleMp4");
    void* portrait = GetWindowIfPresent(wm, "CombatRoleState/ImageRole4");
    void* atb = GetWindowIfPresent(wm, "CombatMainWindow/StaticRole4");
    void* name_img = GetWindowIfPresent(wm, "CombatRoleState/ImgName4");
    if (portrait != old_portrait || atb != old_atb || name_img != old_name_img)
        g_ui4.last_role_id = -1;
    g_ui4.portrait = portrait; g_ui4.atb_icon = atb;
    g_ui4.name_img = name_img;
    for (int s = 0; s < 10; ++s) {
        char name[48]; wsprintfA(name, "CombatRoleState/ImgStatus4%d", s);
        g_ui4.status_icons[s] = GetWindowIfPresent(wm, name);
    }

    const char* frame_names[4] = {
        "CombatRoleState/ImageFrame1",
        "CombatRoleState/ImageFrame2",
        "CombatRoleState/ImageFrame3",
        "CombatRoleState/ImageFrame4",
    };

    if (!g_ui4.saved_orig_x) {
        bool all_found = true;
        for (int i = 0; i < 3; ++i) {
            void* f = GetWindowIfPresent(wm, frame_names[i]);
            if (f) {
                const CeguiUVector2* cur = g_cegui.win_get_pos(f);
                if (cur) g_ui4.orig_x[i] = cur->x;
            } else {
                all_found = false;
            }
        }
        if (all_found) g_ui4.saved_orig_x = true;
    }

    void* actor3 = enabled ? GetAllyActorBySlot(3) : nullptr;
    if (!actor3) {
        if (g_ui4.frame) g_cegui.win_set_visible(g_ui4.frame, false);
        if (g_ui4.atb_icon) g_cegui.win_set_visible(g_ui4.atb_icon, false);
        if (g_ui4.moved_for_4party && g_ui4.saved_orig_x) {
            for (int i = 0; i < 3; ++i) {
                void* f = GetWindowIfPresent(wm, frame_names[i]);
                if (f) {
                    const CeguiUVector2* cur = g_cegui.win_get_pos(f);
                    CeguiUVector2 restored = {g_ui4.orig_x[i], cur ? cur->y : CeguiUDim{0.0f, 0.0f}};
                    g_cegui.win_set_pos(f, restored);
                }
            }
            const char* names[3] = {"CombatRoleState/BtnSubstitution1", "CombatRoleState/BtnSubstitution2", "CombatRoleState/BtnSubstitution3"};
            for (int i = 0; i < 3; ++i) {
                void* button = GetWindowIfPresent(wm, names[i]);
                if (button) g_cegui.win_set_visible(button, g_ui4.sub_visible[i]);
            }
            g_ui4.moved_for_4party = false;
        }
        return;
    }

    // Card offsets are relative to the bottom panel, which can extend beyond
    // the centered 800x600 root on each side.
    CeguiBindings bindings{};
    const float panel_width = role_root && TryGetCeguiBindings(&bindings, nullptr) &&
            bindings.window_get_absolute_width
        ? bindings.window_get_absolute_width(role_root) : 800.0F;
    const auto card_offsets = BuildFourPartyStatusCardOffsets(panel_width);

    if (!g_ui4.moved_for_4party) {
        const char* names[3] = {"CombatRoleState/BtnSubstitution1", "CombatRoleState/BtnSubstitution2", "CombatRoleState/BtnSubstitution3"};
        for (int i = 0; i < 3; ++i) {
            void* button = GetWindowIfPresent(wm, names[i]);
            g_ui4.sub_visible[i] = button && g_cegui.win_is_visible(button, false);
        }
    }
    g_ui4.moved_for_4party = true;
    for (std::size_t i = 0; i < card_offsets.size(); ++i) {
        void* f = GetWindowIfPresent(wm, frame_names[i]);
        if (f) {
            g_cegui.win_set_clipped(f, false);
            const CeguiUVector2* cur = g_cegui.win_get_pos(f);
            const float x = card_offsets[i];
            if (!cur || cur->x.scale != 0.0F || std::fabs(cur->x.offset - x) > 0.01F) {
                const CeguiUVector2 next = {{0.0F, x}, cur ? cur->y : CeguiUDim{0.0F, 0.0F}};
                g_cegui.win_set_pos(f, next);
            }
        }
    }

    // Hide all "换人" buttons in 4-hero battle (no reserve member left, keeps all 4 cards uniform)
    const char* sub_btns[3] = {
        "CombatRoleState/BtnSubstitution1",
        "CombatRoleState/BtnSubstitution2",
        "CombatRoleState/BtnSubstitution3",
    };
    for (int i = 0; i < 3; ++i) {
        void* sb = GetWindowIfPresent(wm, sub_btns[i]);
        if (sb) g_cegui.win_set_visible(sb, false);
    }

    int role_id = *reinterpret_cast<const int*>(static_cast<const char*>(actor3) + 0x4A8);
    bool dead = IsActorDead(actor3);

    if (g_ui4.frame) {
        g_cegui.win_set_visible(g_ui4.frame, true);

        if (role_id != g_ui4.last_role_id) {
            g_ui4.last_role_id = role_id;
            if (g_ui4.portrait) {
                const void* img = GetRolePortraitImage(role_id);
                if (img) g_cegui.img_set_ptr(g_ui4.portrait, img);
            }
            if (g_ui4.name_img) {
                const char* name_imgs[4] = {"tianhezi", "lingshazi", "menlizi", "murongzi"};
                const char* img_name = (role_id >= 0 && role_id < 4) ? name_imgs[role_id] : "menlizi";
                ScopedCeguiStr s_set("zi0");
                ScopedCeguiStr s_img(img_name);
                g_cegui.img_set_pair(g_ui4.name_img, s_set.ptr(), s_img.ptr());
            }
            if (g_ui4.atb_icon) {
                // Exact Pal4db.db Role table mapping: 0=天河(101), 1=菱纱(103), 2=梦璃(106), 3=紫英(105)
                const char* atb_imgs[4] = {"101", "103", "106", "105"};
                const char* img_name = (role_id >= 0 && role_id < 4) ? atb_imgs[role_id] : "106";
                ScopedCeguiStr s_set("zhangdouxiaotouxiang0");
                ScopedCeguiStr s_img(img_name);
                g_cegui.img_set_pair(g_ui4.atb_icon, s_set.ptr(), s_img.ptr());
            }
        }

        int hp = GetActorCurAttr(actor3, 7);
        int rage = GetActorCurAttr(actor3, 8);
        int mp = GetActorCurAttr(actor3, 9);
        int max_hp = GetActorMaxAttr(actor3, 0);
        int max_mp = GetActorMaxAttr(actor3, 2);
        if (hp < 0) hp = 0;
        if (rage < 0) rage = 0;
        if (mp < 0) mp = 0;
        if (max_hp <= 0) max_hp = 1;
        if (max_mp <= 0) max_mp = 1;

        if (g_ui4.portrait) {
            g_cegui.win_set_alpha(g_ui4.portrait, 1.0f);
            if (dead || hp <= 0) {
                // Match native 0x551d34: solid black silhouette on death
                SetProp(g_ui4.portrait, "ImageColours", "tl:FF000000 tr:FF000000 bl:FF000000 br:FF000000");
            } else if (GetActorHpState(actor3) == 2) {
                // Match native 0x551f09: exact engine low-HP/critical state & synced flash byte [0x8f95b4]
                bool phase = (*reinterpret_cast<const BYTE*>(Resolve(0x008F95B4))) != 0;
                SetProp(g_ui4.portrait, "ImageColours",
                        phase ? "tl:FFD1CEE9 tr:FFD1CEE9 bl:FFD1CEE9 br:FFD1CEE9"
                              : "tl:FF9391CA tr:FF9391CA bl:FF9391CA br:FF9391CA");
            } else {
                SetProp(g_ui4.portrait, "ImageColours", "tl:FFFFFFFF tr:FFFFFFFF bl:FFFFFFFF br:FFFFFFFF");
            }
        }

        char numbuf[32];
        if (g_ui4.txt_hp) {
            wsprintfA(numbuf, "%d", hp);
            ScopedCeguiStr s(numbuf);
            g_cegui.win_set_text(g_ui4.txt_hp, s.ptr());
        }
        if (g_ui4.txt_rage) {
            wsprintfA(numbuf, "%d", rage);
            ScopedCeguiStr s(numbuf);
            g_cegui.win_set_text(g_ui4.txt_rage, s.ptr());
        }
        if (g_ui4.txt_mp) {
            wsprintfA(numbuf, "%d", mp);
            ScopedCeguiStr s(numbuf);
            g_cegui.win_set_text(g_ui4.txt_mp, s.ptr());
        }

        auto clamp01 = [](float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); };
        if (g_ui4.bar_hp) {
            g_cegui.win_set_width_abs(g_ui4.bar_hp, 1, 72.0f * clamp01(static_cast<float>(hp) / max_hp));
        }
        if (g_ui4.bar_rage) {
            g_cegui.win_set_width_abs(g_ui4.bar_rage, 1, 72.0f * clamp01(static_cast<float>(rage) / 100.0f));
        }
        if (g_ui4.bar_mp) {
            g_cegui.win_set_width_abs(g_ui4.bar_mp, 1, 72.0f * clamp01(static_cast<float>(mp) / max_mp));
        }

        // Update positive & negative status buff/debuff icons (exact native 0x551780..0x551858 logic)
        {
            for (int s = 0; s < 10; ++s) {
                if (g_ui4.status_icons[s]) {
                    g_cegui.win_set_visible(g_ui4.status_icons[s], false);
                    g_cegui.img_set_ptr(g_ui4.status_icons[s], nullptr);
                }
            }
            const void* const* icon_table = combat_role_state_window
                ? reinterpret_cast<const void* const*>(static_cast<const char*>(combat_role_state_window) + 0x120)
                : nullptr;
            int slot_out = 0;
            using GetIterFn = void(__thiscall*)(void*, void**);
            using GetIconIdFn = int(__thiscall*)(void*);
            using IterIsEndFn = bool(__thiscall*)(void*);
            using IterCurFn = void*(__thiscall*)(void*);
            using IterNextFn = void(__thiscall*)(void*);
            using IterDtorFn = void(__thiscall*)(void*, int);

            const uintptr_t iter_getters[2] = {0x005894C0, 0x00589520};
            for (int pass = 0; pass < 2 && icon_table && slot_out < 10; ++pass) {
                void* iter = nullptr;
                reinterpret_cast<GetIterFn>(Resolve(static_cast<std::uint32_t>(iter_getters[pass])))(actor3, &iter);
                if (!iter) continue;
                void** ivt = *reinterpret_cast<void***>(iter);
                auto is_end = reinterpret_cast<IterIsEndFn>(ivt[0x18 / 4]);
                auto get_cur = reinterpret_cast<IterCurFn>(ivt[0x0C / 4]);
                auto next_fn = reinterpret_cast<IterNextFn>(ivt[0x24 / 4]);
                auto dtor_fn = reinterpret_cast<IterDtorFn>(ivt[0]);
                while (!is_end(iter) && slot_out < 10) {
                    void* buff = get_cur(iter);
                    if (buff) {
                        int icon_id = reinterpret_cast<GetIconIdFn>(Resolve(0x00588F60))(buff);
                        if (icon_id > 0 && icon_id < 29 && g_ui4.status_icons[slot_out]) {
                            const void* img = icon_table[icon_id];
                            if (img) {
                                g_cegui.img_set_ptr(g_ui4.status_icons[slot_out], img);
                                g_cegui.win_set_visible(g_ui4.status_icons[slot_out], true);
                                ++slot_out;
                            }
                        }
                    }
                    next_fn(iter);
                }
                dtor_fn(iter, 1);
            }
        }
    }

    if (g_ui4.atb_icon) {
        if (dead) {
            g_cegui.win_set_visible(g_ui4.atb_icon, false);
        } else {
            g_cegui.win_set_visible(g_ui4.atb_icon, true);
            float progress = GetActorAtbProgress(actor3);
            if (progress < 0.0f) progress = 0.0f;
            if (progress > 64.0f) progress = 64.0f;

            float icon_x = 454.0f + 256.0f * (progress * 0.015625f);
            float icon_y = 0.0f;
            if (combat_main_window) {
                // Exact native 0x54c750 formula: start_x + (end_x - start_x) * (progress * 0.015625f)
                const float* cmw = reinterpret_cast<const float*>(static_cast<const char*>(combat_main_window) + 0x2C);
                float atb_start_x = cmw[0];
                icon_y = cmw[1];
                float end_x = cmw[2];
                icon_x = atb_start_x + (end_x - atb_start_x) * (progress * 0.015625f);
            }
            CeguiVector2 pos = {icon_x, icon_y};
            g_cegui.win_set_pos_abs(g_ui4.atb_icon, 1, pos);
        }
    }
}

} // namespace

std::array<float, 4> BuildFourPartyStatusCardOffsets(float panel_width) noexcept {
    constexpr float kDefaultPanelWidth = 800.0F;
    if (!std::isfinite(panel_width) || panel_width <= 0.0F) {
        panel_width = kDefaultPanelWidth;
    }

    const float space_between_first_and_last = std::max(0.0F, panel_width - kFourPartyStatusCardWidth);
    const float preferred_step = panel_width >= 920.0F ? 228.0F : 198.0F;
    const float step = std::min(preferred_step, space_between_first_and_last / 3.0F);
    const float start = (space_between_first_and_last - 3.0F * step) * 0.5F;
    return {start, start + step, start + 2.0F * step, start + 3.0F * step};
}

bool FourPartyOwnsStatusCardLayout(const void* panel) noexcept {
    return panel && panel == g_role_root && g_ui4.moved_for_4party;
}

void UpdateFourthHeroHud(bool enabled, void* combat_main_window, void* combat_role_state_window) {
    UpdateHud(enabled, combat_main_window, combat_role_state_window);
}
} // namespace pal4::inject
