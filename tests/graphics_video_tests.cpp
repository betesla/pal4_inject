#include "../src/official/legacy_features.h"
#include "pal4mods/graphics_video.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <cstring>
namespace pal4::inject { void BindGraphicsSettingsHost(const Pal4ModHostV1*); }
static uint32_t PAL4_MOD_CALL Setting(void*, const char* key, char* out, uint32_t cap) {
    const char* text = std::strcmp(key, "msaa_level") == 0 ? "\"4x\"" :
        std::strcmp(key, "bink_scaling_mode") == 0 ? "\"fill_width_crop\"" : nullptr;
    if (!text) return 0;
    const auto size = static_cast<uint32_t>(std::strlen(text) + 1);
    if (out && cap >= size) std::memcpy(out, text, size);
    return size;
}

struct State { int updates = 0; int draws = 0; int closes = 0; bool has_frame = false; bool has_texture = true; };
static int32_t PAL4_MOD_CALL Update(void* p) { auto& s = *static_cast<State*>(p); ++s.updates; return s.has_frame; }
static void PAL4_MOD_CALL Draw(void* p, const int32_t rect[4]) { auto& s = *static_cast<State*>(p); ++s.draws; assert(rect[2] == 640); }
static int32_t PAL4_MOD_CALL HasTexture(void* p) { return static_cast<State*>(p)->has_texture; }
static void PAL4_MOD_CALL Close(void* p) { ++static_cast<State*>(p)->closes; }
int main() {
    const auto& base = pal4::inject::LegacyGraphicsImplementation();
    assert(base.struct_size >= sizeof(Pal4GraphicsVideoV1));
    const auto& ext = *reinterpret_cast<const Pal4GraphicsVideoV1*>(&base);
    Pal4ModHostV1 settings_host{};
    settings_host.get_setting = &Setting;
    pal4::inject::BindGraphicsSettingsHost(&settings_host);
    int32_t msaa = -1, scaling = -1;
    assert(ext.settings(&msaa, &scaling));
    assert(msaa == 2 && scaling == 1);
    pal4::inject::BindGraphicsSettingsHost(nullptr);
    State s{};
    Pal4VideoOperationsV1 ops{sizeof(ops), &s, &Update, &Draw, &Close, &HasTexture};
    const int32_t rect[4]{0, 0, 640, 480};
    assert(ext.render_video(&ops, 0, rect) == PAL4_VIDEO_INACTIVE);
    assert(s.updates == 0 && s.draws == 0 && s.closes == 0);
    s.has_frame = true;
    assert(ext.render_video(&ops, 1, rect) == PAL4_VIDEO_DRAWN);
    assert(s.updates == 1 && s.draws == 1 && s.closes == 0);
    s.has_frame = false;
    assert(ext.render_video(&ops, 1, rect) == PAL4_VIDEO_ENDED);
    assert(s.updates == 2 && s.draws == 1 && s.closes == 1);
    s.has_texture = false;
    assert(ext.render_video(&ops, 1, rect) == PAL4_VIDEO_ENDED);
    assert(s.closes == 1);
    ops.struct_size = 0;
    assert(ext.render_video(&ops, 1, rect) < 0);
}
