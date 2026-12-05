#include "launcher_development_page.h"

#include <algorithm>
#include <string>

#include "development_links.h"
#include "imgui.h"

namespace pal4::inject::launcher {

void DrawDevelopmentPage(void* avatar, void* qq_qr) {
    ImGui::SeparatorText("AI 开发 Skill");
    ImGui::TextWrapped("把开发入口交给 AI，它可以读取作者 Skill、下载 SDK，并查阅函数索引和参考源码。");
    ImGui::Spacing();
    ImGui::TextLinkOpenURL("查看 pal4-mod-author Skill", kAuthorSkillUrl);
    ImGui::SameLine();
    if (ImGui::Button("复制给 AI")) {
        const std::string prompt = std::string("使用 PAL4Plus 作者 Skill 开发和测试 MOD。\n") +
            "作者 Skill " + kAuthorSkillUrl + "\n" +
            "作者 SDK " + kAuthorSdkUrl + "\n" +
            "离线参考源码 " + kAuthorReferenceUrl + "\n" +
            "Gitee 发行镜像 " + kAuthorMirrorUrl;
        ImGui::SetClipboardText(prompt.c_str());
    }
    ImGui::TextLinkOpenURL("下载作者 SDK", kAuthorSdkUrl);
    ImGui::SameLine();
    ImGui::TextLinkOpenURL("下载参考源码", kAuthorReferenceUrl);

    ImGui::Spacing();
    ImGui::SeparatorText("帮助与支持");
    if (!ImGui::BeginTable("support_links", 2,
            ImGuiTableFlags_SizingStretchSame | ImGuiTableFlags_NoSavedSettings)) return;
    ImGui::TableNextColumn();
    ImGui::TextLinkOpenURL("北风7P 的 B 站主页", kDeveloperBilibiliUrl);
    const float avatar_width = ImGui::GetContentRegionAvail().x;
    ImGui::TableNextColumn();
    ImGui::TextLinkOpenURL("加入 QQ 群「仙剑4研究所」", kSupportGroupUrl);
    ImGui::Text("群号 %s", kSupportGroupNumber);

    const float image_side = std::min({272.0F, avatar_width, ImGui::GetContentRegionAvail().x});
    if (image_side > 0.0F) {
        const ImVec2 image_size(image_side, image_side);
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        if (avatar) {
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0F, 0.0F));
            const bool pressed = ImGui::ImageButton("##bilibili_avatar", avatar, image_size);
            ImGui::PopStyleVar();
            if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            const auto open_url = ImGui::GetPlatformIO().Platform_OpenInShellFn;
            if (pressed && open_url) open_url(ImGui::GetCurrentContext(), kDeveloperBilibiliUrl);
        }
        ImGui::TableNextColumn();
        if (qq_qr) ImGui::Image(qq_qr, image_size);
    }
    ImGui::EndTable();
}

}  // namespace pal4::inject::launcher
