#include "../src/official/widescreen/layout.h"
#include "../src/official/legacy_features.h"

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <map>
#include <string>

namespace {

constexpr char kRoot[] = "CombatRoleState/Root";
constexpr char kPanel[] = "CombatRoleState/PanelRoleState";
constexpr char kCard1[] = "CombatRoleState/ImageFrame1";
constexpr char kCard4[] = "CombatRoleState/ImageFrame4";

std::map<std::string, Pal4ModUiGeometryV1, std::less<>> g_windows;
const char* g_visible_node = nullptr;

void Require(bool result, const char* detail) {
    if (!result) {
        std::cerr << detail << '\n';
        std::exit(EXIT_FAILURE);
    }
}

bool Near(float actual, float expected) {
    return std::fabs(actual - expected) < 0.01F;
}

Pal4ModUiGeometryV1 Geometry(std::uint64_t id, float width) {
    Pal4ModUiGeometryV1 result{};
    result.struct_size = sizeof(result);
    result.window_id = id;
    result.flags = PAL4_MOD_UI_VISIBLE | PAL4_MOD_UI_CLIPPED_BY_PARENT;
    result.width = width;
    result.size_x = {0.0F, width};
    result.maximum_x = {1.0F, 0.0F};
    return result;
}

std::int32_t PAL4_MOD_CALL Read(std::uint64_t, const char* path, Pal4ModUiGeometryV1* result) {
    const auto it = g_windows.find(path);
    if (it == g_windows.end()) return 0;
    *result = it->second;
    return 1;
}

std::int32_t PAL4_MOD_CALL Write(std::uint64_t, const char* path, const Pal4ModUiGeometryV1* requested,
                               std::uint32_t fields) {
    auto& state = g_windows.at(path);
    Require(state.window_id == requested->window_id, "a stale widget was targeted");
    if (fields & PAL4_MOD_UI_POSITION_X) state.position_x = requested->position_x;
    if (fields & PAL4_MOD_UI_POSITION_Y) state.position_y = requested->position_y;
    if (fields & PAL4_MOD_UI_MAX_SIZE_X) state.maximum_x = requested->maximum_x;
    if (fields & PAL4_MOD_UI_SIZE_X) {
        state.size_x = requested->size_x;
        state.width = requested->size_x.offset;
    }
    if (fields & PAL4_MOD_UI_CLIP) {
        state.flags = (state.flags & ~static_cast<std::uint32_t>(PAL4_MOD_UI_CLIPPED_BY_PARENT)) |
            (requested->flags & PAL4_MOD_UI_CLIPPED_BY_PARENT);
    }
    return 1;
}

void PAL4_MOD_CALL VisitVisible(Pal4WideVisibleNodeV1 visitor, void* data) {
    visitor(data, g_visible_node);
}

void TestAdapterDecisions() {
    const auto& api = pal4::inject::LegacyWidescreenImplementation();
    Require(api.renderer_enabled(1920, 1080), "wide renderer policy was disabled");
    Require(!api.renderer_enabled(800, 600) && !api.renderer_enabled(1280, 800),
        "native aspect/renderer was overridden");
    g_visible_node = "desktop/HelpWindow/Root";
    Require(api.pillarbox(1920, 1080, &VisitVisible), "help page lost pillarbox");
    g_visible_node = "minimap/Root";
    Require(!api.pillarbox(1920, 1080, &VisitVisible), "normal HUD got pillarbox");
    std::int32_t rect[4]{};
    Require(api.minimap_rect(1920, 1080, rect) && rect[0] == 4 && rect[2] == 311,
        "wide minimap rectangle changed");
    Require(!api.minimap_rect(1280, 800, rect), "native widescreen minimap was overridden");
    float x = 0.0F;
    float y = 0.0F;
    Require(api.mouse_position(1920, 1080, 960, 540, &x, &y) && Near(x, 400) && Near(y, 300),
        "wide mouse inverse projection changed");
    constexpr std::uint32_t result_object = 0x444450;
    Require(api.battle_overlay_candidate(result_object) && !api.battle_overlay_candidate(0), "battle class dispatch changed");
    Require(api.battle_overlay_position(1920, 1080, result_object, 400, 280, &x, &y),
        "battle result overlay lost positioning");
    Require(!api.battle_overlay_position(1920, 1080, result_object, 0, 280, &x, &y),
        "unrelated default image was repositioned");
    Pal4WideFontTargetV1 font{};
    Require(api.font_target("gamedata/font/Dialog_Simsun.font", 1920, 1080, &font) && font.apply &&
        std::string(font.name) == "dialog_simsun", "dialog font resync policy changed");
    Require(!api.font_target("unrelated.font", 1920, 1080, &font), "unrelated font was resynced");
}

}  // namespace

int main() {
    TestAdapterDecisions();
    const Pal4ModUiV1 api{sizeof(api), &Read, &Write};
    Pal4ModUiLayoutEventV1 event{sizeof(event), PAL4_MOD_UI_LAYOUT_EXPANDED, 1, 1920, 1080, 800, 600, 133, &api};
    g_windows.emplace(kRoot, Geometry(1, 800));
    auto& panel = g_windows.emplace(kPanel, Geometry(2, 800)).first->second;
    auto& first = g_windows.emplace(kCard1, Geometry(3, 207)).first->second;
    first.position_x = {0.25F, 20};
    first.position_y = {0.5F, 10};

    pal4::inject::widescreen::ApplyLayout(event);
    Require(Near(panel.width, 1066) && Near(panel.position_x.offset, -133), "wide panel did not expand");
    Require(Near(first.position_x.offset, 119.75F) && Near(first.position_x.scale, 0), "three-card offset changed");
    Require(Near(first.position_y.offset, 10) && Near(first.position_y.scale, 0.5F), "untouched Y axis changed");

    auto& fourth = g_windows.emplace(kCard4, Geometry(4, 207)).first->second;
    fourth.position_x.offset = 773;
    first.position_x = {0.0F, 87};
    panel.position_x.offset = 0;
    pal4::inject::widescreen::ApplyLayout(event);
    Require(Near(first.position_x.offset, 119.75F), "additional widget changed the default layout");
    Require(Near(fourth.position_x.offset, 773), "widescreen moved a widget it did not declare");
    Require(Near(panel.width, 1066) && Near(panel.position_x.offset, -133), "bottom panel lost expansion");

    g_windows[kCard1] = Geometry(5, 207);
    first.position_x = {0.125F, 45};
    pal4::inject::widescreen::ApplyLayout(event);
    Require(Near(first.position_x.offset, 144.75F), "replacement widget inherited the old baseline");

    event.flags = 0;
    pal4::inject::widescreen::ApplyLayout(event);
    Require(Near(panel.width, 800) && Near(panel.maximum_x.scale, 1), "panel geometry was not restored");
    Require(Near(first.position_x.offset, 45) && Near(first.position_x.scale, 0.125F), "original affine position was not restored");
    Require((first.flags & PAL4_MOD_UI_CLIPPED_BY_PARENT) != 0, "parent clipping was not restored");
}
