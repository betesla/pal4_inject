#pragma once

#include <cmath>
#include <numbers>

#include "imgui.h"

namespace pal4::inject::launcher {

inline bool DrawUpdateArrowButton(const char* id, float size) {
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, size * 0.30F);
    const bool pressed = ImGui::Button(id, ImVec2(size, size));
    ImGui::PopStyleVar();
    if (!ImGui::IsItemVisible()) return pressed;

    const auto top_left = ImGui::GetItemRectMin();
    const auto bottom_right = ImGui::GetItemRectMax();
    const ImVec2 center((top_left.x + bottom_right.x) * 0.5F, (top_left.y + bottom_right.y) * 0.5F);
    const float radius = size * 0.26F;
    const float stroke = size * 0.075F;
    const auto color = ImGui::GetColorU32(ImGuiCol_Text);
    auto* draw = ImGui::GetWindowDrawList();
    const auto draw_arrow = [&](float rotation) {
        const float start = rotation - 2.49F;
        const float end = rotation - 0.19F;
        draw->PathArcTo(center, radius, start, end, 12);
        draw->PathStroke(color, ImDrawFlags_None, stroke);
        draw->AddCircleFilled(
            ImVec2(center.x + radius * std::cos(start), center.y + radius * std::sin(start)),
            stroke * 0.5F, color, 8);

        const ImVec2 radial(std::cos(end), std::sin(end));
        const ImVec2 tangent(-radial.y, radial.x);
        const ImVec2 arc_end(center.x + radius * radial.x, center.y + radius * radial.y);
        const float tip_offset = size * 0.06F;
        const float base_offset = size * 0.10F;
        const float half_width = size * 0.085F;
        const ImVec2 tip(arc_end.x + tangent.x * tip_offset, arc_end.y + tangent.y * tip_offset);
        const ImVec2 base(arc_end.x - tangent.x * base_offset, arc_end.y - tangent.y * base_offset);
        draw->AddTriangleFilled(tip,
            ImVec2(base.x - radial.x * half_width, base.y - radial.y * half_width),
            ImVec2(base.x + radial.x * half_width, base.y + radial.y * half_width), color);
    };
    draw_arrow(0.0F);
    draw_arrow(std::numbers::pi_v<float>);
    return pressed;
}

}  // namespace pal4::inject::launcher
