#include "layout.h"

#include <cstdint>
#include <unordered_map>

#include "../legacy_features.h"
#include "pal4inject/widescreen_ui_layout.h"

namespace pal4::inject::widescreen {
namespace {

std::unordered_map<std::uint64_t, Pal4ModUiGeometryV1> g_originals;

bool Read(const Pal4ModUiLayoutEventV1& event, const char* path, Pal4ModUiGeometryV1& layout) {
    if (!path || !*path) return false;
    layout.struct_size = sizeof(layout);
    return event.ui->read(event.scope, path, &layout) != 0;
}

void ApplyRule(const Pal4ModUiLayoutEventV1& event, const Pal4WideRuleV1& rule, std::uint64_t key,
               const CeguiWidescreenPlan& plan, bool expanded) {
    const auto previous = g_originals.find(key);
    const char* path = rule.window_name;
    Pal4ModUiGeometryV1 current{};
    if (!Read(event, path, current)) {
        path = rule.fallback_window;
        if (!Read(event, path, current)) {
            g_originals.erase(key);
            return;
        }
    }
    if (!expanded) {
        if (previous != g_originals.end()) {
            if (current.window_id == previous->second.window_id) {
                std::uint32_t fields = 0;
                if (rule.horizontal_mode != static_cast<int>(WidescreenUiHorizontalMode::preserve)) {
                    fields |= PAL4_MOD_UI_POSITION_X;
                }
                if (rule.widescreen_y_offset != 0.0F) fields |= PAL4_MOD_UI_POSITION_Y;
                if (rule.allow_outside_parent) fields |= PAL4_MOD_UI_CLIP;
                if (rule.horizontal_mode == static_cast<int>(WidescreenUiHorizontalMode::stretch_between_edges)) {
                    fields |= PAL4_MOD_UI_MAX_SIZE_X | PAL4_MOD_UI_SIZE_X;
                }
                if (fields) event.ui->write(event.scope, path, &previous->second, fields);
            }
            g_originals.erase(previous);
        }
        return;
    }

    auto& baseline = g_originals[key];
    if (current.window_id != baseline.window_id) baseline = current;
    const auto target = BuildWidescreenUiWindowPlan(plan,
        static_cast<WidescreenUiHorizontalMode>(rule.horizontal_mode),
        baseline.position_x.offset, baseline.width, rule.horizontal_padding_factor,
        baseline.position_y.offset, rule.widescreen_y_offset);
    std::uint32_t fields = 0;
    if (rule.allow_outside_parent) {
        current.flags &= ~static_cast<std::uint32_t>(PAL4_MOD_UI_CLIPPED_BY_PARENT);
        fields |= PAL4_MOD_UI_CLIP;
    }
    if (target.set_x) {
        current.position_x = {0.0F, target.x};
        fields |= PAL4_MOD_UI_POSITION_X;
    }
    if (target.set_y) {
        current.position_y = {0.0F, target.y};
        fields |= PAL4_MOD_UI_POSITION_Y;
    }
    if (target.set_width) {
        current.maximum_x = {0.0F, target.width};
        current.size_x = {0.0F, target.width};
        fields |= PAL4_MOD_UI_MAX_SIZE_X | PAL4_MOD_UI_SIZE_X;
    }
    if (fields) event.ui->write(event.scope, path, &current, fields);
}

}  // namespace

void ApplyLayout(const Pal4ModUiLayoutEventV1& event) {
    if (event.struct_size < sizeof(event) || !event.ui || event.ui->struct_size < sizeof(Pal4ModUiV1) ||
        !event.ui->read || !event.ui->write) {
        return;
    }
    const bool expanded = (event.flags & PAL4_MOD_UI_LAYOUT_EXPANDED) != 0;
    if (!expanded && g_originals.empty()) return;
    CeguiWidescreenPlan plan{};
    plan.apply = expanded;
    plan.width = static_cast<int>(event.pixel_width);
    plan.height = static_cast<int>(event.pixel_height);
    plan.logical_width = event.logical_width;
    plan.logical_height = event.logical_height;
    plan.logical_horizontal_padding = event.horizontal_padding;

    const auto& profiles = LegacyWidescreenImplementation();
    for (std::uint32_t i = 0, count = profiles.profile_count(); i < count; ++i) {
        Pal4WideProfileV1 profile{};
        Pal4ModUiGeometryV1 root{};
        if (!profiles.profile(i, &profile) || !profile.rule_count) continue;
        if (expanded && !Read(event, profile.root, root)) continue;
        for (std::uint32_t j = 0; j < profile.rule_count; ++j) {
            Pal4WideRuleV1 rule{};
            if (!profiles.rule(i, j, &rule)) continue;
            const std::uint64_t key = (static_cast<std::uint64_t>(i) << 32) | j;
            if (!expanded && !g_originals.contains(key)) continue;
            ApplyRule(event, rule, key, plan, expanded);
        }
    }
}

}  // namespace pal4::inject::widescreen
