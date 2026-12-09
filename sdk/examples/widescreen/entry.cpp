// SPDX-License-Identifier: MIT
#include <pal4mods/official_features.h>
#include <pal4mods/ui_layout.h>

namespace {
const Pal4ModHostV1* host = nullptr;
bool renderer_logged = false, mouse_logged = false, layout_logged = false;
uint64_t last_window = 0;
Pal4ModUiDimensionV1 base_x{};

void log_once(bool& done, const char* message) {
    if (!done && host && host->log) { host->log(host->context, 0, message); done = true; }
}
uint32_t PAL4_MOD_CALL profile_count() { return 0; }
int32_t PAL4_MOD_CALL profile(uint32_t, Pal4WideProfileV1*) { return 0; }
int32_t PAL4_MOD_CALL rule(uint32_t, uint32_t, Pal4WideRuleV1*) { return 0; }
int32_t PAL4_MOD_CALL renderer_enabled(int32_t w, int32_t h) {
    if (w <= 0 || h <= 0 || static_cast<double>(w) / h <= 4.0 / 3.0) return 0;
    log_once(renderer_logged, "third-party widescreen example: renderer enabled");
    return 1;
}
int32_t PAL4_MOD_CALL mouse_position(int32_t w, int32_t h, float x, float y, float* ox, float* oy) {
    if (!ox || !oy || !renderer_enabled(w, h)) return 0;
    const float scale = static_cast<float>(h) / 600.0f;
    *ox = (x - (w - 800.0f * scale) * 0.5f) / scale;
    *oy = y / scale;
    log_once(mouse_logged, "third-party widescreen example: mouse remapped");
    return 1;
}
int32_t PAL4_MOD_CALL pillarbox(int32_t, int32_t, Pal4WideVisitVisibleV1) { return 0; }
int32_t PAL4_MOD_CALL minimap(int32_t, int32_t, int32_t[4]) { return 0; }
int32_t PAL4_MOD_CALL battle_candidate(uint32_t) { return 0; }
int32_t PAL4_MOD_CALL battle_position(int32_t, int32_t, uint32_t, float, float, float*, float*) { return 0; }
int32_t PAL4_MOD_CALL font_target(const char*, int32_t, int32_t, Pal4WideFontTargetV1*) { return 0; }

const Pal4WidescreenV1 adapter{sizeof(Pal4WidescreenV1), profile_count, profile, rule, 1,
    renderer_enabled, mouse_position, pillarbox, minimap, battle_candidate, battle_position, font_target};

int32_t PAL4_MOD_CALL layout(void*, const Pal4ModEventV1* event) {
    if (!event || event->struct_size < PAL4_MOD_EVENT_V1_PAYLOAD_SIZE || !event->payload) return 0;
    const auto* e = static_cast<const Pal4ModUiLayoutEventV1*>(event->payload);
    if (e->struct_size < sizeof(*e) || !(e->flags & PAL4_MOD_UI_LAYOUT_EXPANDED) || !e->ui ||
        e->ui->struct_size < sizeof(*e->ui) || !e->ui->read || !e->ui->write) return 0;
    Pal4ModUiGeometryV1 geometry{};
    geometry.struct_size = sizeof(geometry);
    constexpr char button[] = "MainWindow/BtnNewGame";
    if (!e->ui->read(e->scope, button, &geometry)) return 0;
    if (last_window != geometry.window_id) { last_window = geometry.window_id; base_x = geometry.position_x; }
    geometry.position_x = base_x;
    geometry.position_x.offset += 24.0f;
    if (e->ui->write(e->scope, button, &geometry, PAL4_MOD_UI_POSITION_X))
        log_once(layout_logged, "third-party widescreen example: New Game shifted 24 logical pixels");
    return 0;
}
}

extern "C" int32_t PAL4_MOD_CALL pal4_mod_register_v1(const Pal4ModHostV1* h) {
    if (!h || h->abi_version != PAL4_MOD_ABI_VERSION || h->struct_size < PAL4_MOD_HOST_V1_FEATURE_SIZE ||
        !h->offer_feature || !h->subscribe || !h->log) return 0;
    host = h;
    return h->offer_feature(h->context, PAL4_FEATURE_WIDESCREEN_V1, &adapter, sizeof(adapter)) &&
        h->subscribe(h->context, PAL4_MOD_EVENT_UI_LAYOUT, PAL4_MOD_AFTER, layout, nullptr);
}
