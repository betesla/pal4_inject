#include "ui_layout_runtime.h"

#include <pal4mods/ui_layout.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <string>
#include <string_view>
#include <unordered_map>

#include "cegui_bindings.h"
#include "feature_providers.h"
#include "mod_session.h"
#include "pal4inject/ida_addresses.h"
#include "pal4inject/ui_coordinate_space.h"
#include "runtime_state.h"

namespace pal4::inject {
namespace {

constexpr unsigned int kMaxTreeDepth = 64;
constexpr std::size_t kMaxPathLength = 4096;
constexpr float kEpsilon = 0.05F;
constexpr std::uint32_t kAllFields =
    PAL4_MOD_UI_POSITION_X | PAL4_MOD_UI_POSITION_Y | PAL4_MOD_UI_SIZE_X |
    PAL4_MOD_UI_SIZE_Y | PAL4_MOD_UI_MAX_SIZE_X | PAL4_MOD_UI_MAX_SIZE_Y | PAL4_MOD_UI_CLIP;

struct UiScope {
    CeguiBindings api;
    void* manager;
    void* sheet;
    std::uint64_t id;
};

struct WindowIdentity {
    void* window = nullptr;
    void* parent = nullptr;
    std::uint64_t id = 0;
    std::uint64_t last_seen = 0;
};

std::atomic_uint64_t g_next_id{0};
thread_local UiScope* g_ui = nullptr;
thread_local std::unordered_map<std::string, WindowIdentity> g_windows;
thread_local void* g_previous_sheet = nullptr;
thread_local void* g_previous_manager = nullptr;

struct ScopedUiDispatch {
    explicit ScopedUiDispatch(UiScope& scope) noexcept { g_ui = &scope; }
    ~ScopedUiDispatch() { g_ui = nullptr; }
};

std::uint64_t NextId() noexcept {
    return g_next_id.fetch_add(1, std::memory_order_relaxed) + 1;
}

void* ActiveSheet(const CeguiBindings& api) {
    void* const system = api.get_system_singleton_ptr();
    return system ? api.get_gui_sheet(system) : nullptr;
}

bool IsAttached(const UiScope& scope, void* window) {
    for (unsigned int depth = 0; window && depth < kMaxTreeDepth; ++depth) {
        if (window == scope.sheet) return true;
        window = scope.api.window_get_parent(window);
    }
    return false;
}

struct ScopedUiName {
    const CeguiBindings& api;
    OpaqueCeguiString name;

    ScopedUiName(const CeguiBindings& bindings, const char* text) : api(bindings) {
        api.cegui_string_ctor_from_ansi(&name, text);
    }
    ~ScopedUiName() { api.cegui_string_dtor(&name); }
};

void* FindPath(const CeguiBindings& api, void* window, std::string_view remaining, unsigned int depth) {
    if (!window || depth >= kMaxTreeDepth) return nullptr;
    const auto* const name = api.window_get_name(window);
    const char* const text = name ? api.cegui_string_c_str(name) : nullptr;
    if (!text || !*text) return nullptr;
    const std::string_view part(text);
    if (remaining == part) return window;
    if (remaining.size() <= part.size() || !remaining.starts_with(part) || remaining[part.size()] != '/') {
        return nullptr;
    }
    remaining.remove_prefix(part.size() + 1);
    const auto children = api.window_get_child_count(window);
    for (unsigned int index = 0; index < children; ++index) {
        if (auto* match = FindPath(api, api.window_get_child_at_index(window, index), remaining, depth + 1)) {
            return match;
        }
    }
    return nullptr;
}

void* ResolveWindow(const UiScope& scope, const char* path) {
    if (ActiveSheet(scope.api) != scope.sheet ||
        scope.api.get_window_manager_singleton_ptr() != scope.manager) {
        return nullptr;
    }
    if (*path != '/') {
        ScopedUiName name(scope.api, path);
        if (scope.api.window_manager_is_window_present(scope.manager, &name.name)) {
            void* const window = scope.api.window_manager_get_window(scope.manager, &name.name);
            if (IsAttached(scope, window)) return window;
        }
    }
    return FindPath(scope.api, scope.sheet, *path == '/' ? path + 1 : path, 0);
}

Pal4ModUiDimensionV1 ToModDimension(const CeguiUDim& value) {
    return {value.scale, value.offset};
}

CeguiUDim ToGameDimension(const Pal4ModUiDimensionV1& value) {
    return {value.scale, value.offset};
}

bool Near(float left, float right) {
    return std::fabs(left - right) <= kEpsilon;
}

bool UpdateDimension(CeguiUDim& dimension, const Pal4ModUiDimensionV1& target) {
    if (dimension.scale == target.scale && Near(dimension.offset, target.offset)) return false;
    dimension = ToGameDimension(target);
    return true;
}

bool ValidDimension(const Pal4ModUiDimensionV1& value, float parent, bool nonnegative) {
    if (!std::isfinite(value.scale) || !std::isfinite(value.offset)) return false;
    const float resolved = value.scale * parent + value.offset;
    return std::isfinite(resolved) && (!nonnegative || resolved >= 0.0F);
}

UiScope* CheckScope(std::uint64_t id, const char* path, const Pal4ModUiGeometryV1* geometry) {
    if (!g_ui || g_ui->id != id || !path || !*path || !geometry ||
        geometry->struct_size < sizeof(Pal4ModUiGeometryV1) ||
        strnlen_s(path, kMaxPathLength) == kMaxPathLength) {
        return nullptr;
    }
    return g_ui;
}

std::int32_t PAL4_MOD_CALL Read(std::uint64_t id, const char* path, Pal4ModUiGeometryV1* out) {
    try {
        UiScope* const scope = CheckScope(id, path, out);
        if (!scope) return 0;
        const auto& api = scope->api;
        void* const window = ResolveWindow(*scope, path);
        if (!window) {
            g_windows.erase(path);
            return 0;
        }
        const auto* const position = api.window_get_window_position(window);
        const auto* const maximum = api.window_get_window_max_size(window);
        CeguiUVector2 size{};
        if (!position || !maximum || !api.window_get_window_size(window, &size)) return 0;
        void* const parent = api.window_get_parent(window);
        auto& current = g_windows[path];
        if (current.window != window || current.parent != parent) {
            current = {window, parent, NextId(), id};
        }
        current.last_seen = id;

        Pal4ModUiGeometryV1 result{};
        result.struct_size = sizeof(result);
        if (api.window_is_visible(window, false)) result.flags |= PAL4_MOD_UI_VISIBLE;
        if (api.window_is_clipped_by_parent(window)) result.flags |= PAL4_MOD_UI_CLIPPED_BY_PARENT;
        result.window_id = current.id;
        result.x = api.window_get_absolute_x(window);
        result.y = api.window_get_absolute_y(window);
        result.absolute_x = result.x;
        result.absolute_y = result.y;
        if (parent) {
            result.parent_width = api.window_get_absolute_width(parent);
            result.parent_height = api.window_get_absolute_height(parent);
        }
        void* node = window;
        for (unsigned int depth = 0; node != scope->sheet && depth < kMaxTreeDepth; ++depth) {
            node = api.window_get_parent(node);
            if (!node) return 0;
            result.absolute_x += api.window_get_absolute_x(node);
            result.absolute_y += api.window_get_absolute_y(node);
        }
        if (node != scope->sheet) return 0;
        result.width = api.window_get_absolute_width(window);
        result.height = api.window_get_absolute_height(window);
        result.position_x = ToModDimension(position->x);
        result.position_y = ToModDimension(position->y);
        result.size_x = ToModDimension(size.x);
        result.size_y = ToModDimension(size.y);
        result.maximum_x = ToModDimension(maximum->x);
        result.maximum_y = ToModDimension(maximum->y);
        *out = result;
        return 1;
    } catch (...) {
        return 0;
    }
}

bool CheckTarget(const Pal4ModUiGeometryV1& requested, const Pal4ModUiGeometryV1& current, std::uint32_t mask) {
    return (!(mask & PAL4_MOD_UI_POSITION_X) || ValidDimension(requested.position_x, current.parent_width, false)) &&
           (!(mask & PAL4_MOD_UI_POSITION_Y) || ValidDimension(requested.position_y, current.parent_height, false)) &&
           (!(mask & PAL4_MOD_UI_MAX_SIZE_X) || ValidDimension(requested.maximum_x, current.parent_width, true)) &&
           (!(mask & PAL4_MOD_UI_MAX_SIZE_Y) || ValidDimension(requested.maximum_y, current.parent_height, true)) &&
           (!(mask & PAL4_MOD_UI_SIZE_X) || ValidDimension(requested.size_x, current.parent_width, true)) &&
           (!(mask & PAL4_MOD_UI_SIZE_Y) || ValidDimension(requested.size_y, current.parent_height, true));
}

std::int32_t PAL4_MOD_CALL Write(std::uint64_t id, const char* path, const Pal4ModUiGeometryV1* target,
                               std::uint32_t mask) {
    try {
        UiScope* const scope = CheckScope(id, path, target);
        if (!scope || !mask || (mask & ~kAllFields)) return 0;
        Pal4ModUiGeometryV1 current{};
        current.struct_size = sizeof(current);
        if (!Read(id, path, &current) || target->window_id != current.window_id || !CheckTarget(*target, current, mask)) {
            return 0;
        }
        const auto found = g_windows.find(path);
        if (found == g_windows.end()) return 0;
        void* const window = found->second.window;
        void* const parent = found->second.parent;
        const auto& api = scope->api;
        const auto still_current = [&] {
            return ResolveWindow(*scope, path) == window && api.window_get_parent(window) == parent;
        };
        const auto apply = [&](Pal4ModUiDimensionV1 x, Pal4ModUiDimensionV1 y,
                               Pal4ModUiDimensionV1 requested_x, Pal4ModUiDimensionV1 requested_y,
                               std::uint32_t x_bit, std::uint32_t y_bit, auto setter) {
            CeguiUVector2 updated{ToGameDimension(x), ToGameDimension(y)};
            const bool set_x = (mask & x_bit) && UpdateDimension(updated.x, requested_x);
            const bool set_y = (mask & y_bit) && UpdateDimension(updated.y, requested_y);
            if ((!set_x && !set_y) || !still_current()) return false;
            setter(window, updated);
            return true;
        };
        bool changed = apply(current.maximum_x, current.maximum_y, target->maximum_x, target->maximum_y,
            PAL4_MOD_UI_MAX_SIZE_X, PAL4_MOD_UI_MAX_SIZE_Y, api.window_set_window_max_size);
        changed |= apply(current.size_x, current.size_y, target->size_x, target->size_y,
            PAL4_MOD_UI_SIZE_X, PAL4_MOD_UI_SIZE_Y, api.window_set_window_size);
        changed |= apply(current.position_x, current.position_y, target->position_x, target->position_y,
            PAL4_MOD_UI_POSITION_X, PAL4_MOD_UI_POSITION_Y, api.window_set_window_position);
        const bool want_clip = (target->flags & PAL4_MOD_UI_CLIPPED_BY_PARENT) != 0;
        if ((mask & PAL4_MOD_UI_CLIP) && ((current.flags & PAL4_MOD_UI_CLIPPED_BY_PARENT) != 0) != want_clip &&
            still_current()) {
            api.window_set_clipped_by_parent(window, want_clip);
            changed = true;
        }
        if (changed && api.request_redraw && still_current()) api.request_redraw(window);
        return changed ? 1 : 0;
    } catch (...) {
        return 0;
    }
}

constexpr Pal4ModUiV1 kUi{sizeof(Pal4ModUiV1), &Read, &Write};

}  // namespace

void DispatchGameUiLayout() noexcept {
    if (g_ui || !ModSessionHasListeners(PAL4_MOD_EVENT_UI_LAYOUT)) return;
    try {
        const auto base = GetRuntimeState().MainModuleBase();
        if (!base) return;
        const auto* const config = *reinterpret_cast<int* const*>(
            ida::ResolveRuntimeAddress(base, ida::kGameConfigGlobal));
        if (!config || config[0] <= 0 || config[1] <= 0) return;
        const auto plan = BuildActiveUiViewportPlan(config[0], config[1]);
        const auto mode = GetRuntimeState().GetHookMode(HookId::cegui_renderer_constructor_2);
        const auto* const widescreen = WidescreenProvider();
        const bool expanded = widescreen && widescreen->renderer_enabled(config[0], config[1]) &&
            mode != HookMode::observe_only && mode != HookMode::mirror_compare;
        UiScope scope{};
        if (!TryGetCeguiBindings(&scope.api, nullptr) || !scope.api.window_get_window_size) return;
        scope.manager = scope.api.get_window_manager_singleton_ptr();
        scope.sheet = ActiveSheet(scope.api);
        if (!scope.manager || !scope.sheet) return;
        scope.id = NextId();
        if (g_previous_sheet != scope.sheet || g_previous_manager != scope.manager) {
            g_windows.clear();
            g_previous_sheet = scope.sheet;
            g_previous_manager = scope.manager;
        }
        const ScopedUiDispatch active(scope);
        const Pal4ModUiLayoutEventV1 layout{sizeof(layout), expanded ? PAL4_MOD_UI_LAYOUT_EXPANDED : 0u, scope.id,
            static_cast<std::uint32_t>(plan.width), static_cast<std::uint32_t>(plan.height),
            expanded ? plan.logical_width : scope.api.window_get_absolute_width(scope.sheet),
            expanded ? plan.logical_height : scope.api.window_get_absolute_height(scope.sheet),
            expanded ? plan.logical_horizontal_padding : 0.0F, &kUi};
        DispatchModEvent(PAL4_MOD_EVENT_UI_LAYOUT, PAL4_MOD_BEFORE, 0, 0, &layout);
        DispatchModEvent(PAL4_MOD_EVENT_UI_LAYOUT, PAL4_MOD_AFTER, 0, 0, &layout);
        std::erase_if(g_windows, [&](const auto& item) { return item.second.last_seen != scope.id; });
    } catch (...) {
    }
}

}  // namespace pal4::inject
