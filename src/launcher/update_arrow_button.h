#pragma once

#include "imgui.h"

namespace pal4::inject::launcher {

inline bool DrawUpdateArrowButton(const char* id, float size) {
    const bool pressed = ImGui::Button(id, ImVec2(size, size));
    const auto min = ImGui::GetItemRectMin();
    const auto max = ImGui::GetItemRectMax();
    const float cx = (min.x + max.x) * 0.5F;
    auto* draw = ImGui::GetWindowDrawList();
    const auto color = ImGui::GetColorU32(ImGuiCol_Text);
    draw->AddTriangleFilled(ImVec2(cx, min.y + 4), ImVec2(cx - 5, min.y + 10), ImVec2(cx + 5, min.y + 10), color);
    draw->AddLine(ImVec2(cx, min.y + 9), ImVec2(cx, max.y - 6), color, 2.0F);
    draw->AddLine(ImVec2(min.x + 5, max.y - 4), ImVec2(max.x - 5, max.y - 4), color, 2.0F);
    return pressed;
}

}  // namespace pal4::inject::launcher
