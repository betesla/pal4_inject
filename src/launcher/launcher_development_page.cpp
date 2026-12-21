#include "launcher_development_page.h"

#include <algorithm>
#include <string>

#include "development_links.h"
#include "imgui.h"
#include "imgui_host.h"

namespace pal4::inject::launcher {

void DrawDevelopmentPage(void* qq_qr) {
    ImGui::SeparatorText("MOD 作者自助发布");
    ImGui::TextWrapped("已收录的 MOD 可沿用原 ID、签名密钥和更新地址。提交作者清单，核对通过后即可自行上架、更新和下架。");
    ImGui::TextLinkOpenURL("发布与迁移指南", kAuthorGuideUrl);
    ImGui::SameLine();
    ImGui::TextLinkOpenURL("Gitee 申请入驻", kGiteeAuthorEnrollmentUrl);
    ImGui::SameLine();
    ImGui::TextLinkOpenURL("GitHub 申请入驻", kAuthorEnrollmentUrl);
    ImGui::TextDisabled("入驻或迁移任选一站，填写「MOD 作者入驻」表单即可。");
    ImGui::SeparatorText("AI 开发 Skill");
    ImGui::TextLinkOpenURL("查看 pal4-mod-author Skill", kAuthorSkillUrl);
    ImGui::SameLine();
    if (ImGui::Button("复制给 AI")) {
        const std::string prompt = std::string("按 pal4-mod-author Skill 为 PAL4Mods 开发和测试 MOD。\n") +
            "发布与迁移指南：" + kAuthorGuideUrl + "\n" +
            "作者入驻或迁移（任选一站）：Gitee " + kGiteeAuthorEnrollmentUrl + " 或 GitHub " + kAuthorEnrollmentUrl + "\n" +
            "自包含作者 Skill：" + kAuthorSkillUrl + "\n" +
            "作者 SDK、函数索引和参考源码（同一个 ZIP）：" + kAuthorSdkUrl + "\n" +
            "Gitee 发行镜像：" + kAuthorMirrorUrl + "\n" +
            "Gitee MOD 源码示例：" + kModExamplesUrl + "\n" +
            "剧情 MOD《色关：帐里人》：" + kDreamTrialExampleUrl;
        ImGui::SetClipboardText(prompt.c_str());
    }
    ImGui::TextLinkOpenURL("下载作者 SDK 与参考源码", kAuthorSdkUrl);
    ImGui::SameLine();
    ImGui::TextLinkOpenURL("Gitee 发行镜像", kAuthorMirrorUrl);
    ImGui::TextLinkOpenURL("Gitee MOD 源码示例", kModExamplesUrl);
    ImGui::SameLine();
    ImGui::TextLinkOpenURL("《色关：帐里人》", kDreamTrialExampleUrl);

    ImGui::Spacing();
    ImGui::SeparatorText("帮助与支持");
    ImGui::TextLinkOpenURL("加入 QQ 群「仙剑4研究所」", kSupportGroupUrl);
    ImGui::SameLine();
    ImGui::Text("群号 %s", kSupportGroupNumber);
    ImGui::PushFont(nullptr, 15.0F);
    ImGui::PushTextWrapPos(0.0F);
    ImGui::TextDisabled("（请确认您已经（曾经）购买过正版仙剑4）");
    ImGui::PopTextWrapPos();
    ImGui::PopFont();

    const float side = std::min(272.0F * ImGuiHostDpiScale(), ImGui::GetContentRegionAvail().x);
    if (qq_qr && side > 0.0F) ImGui::Image(qq_qr, ImVec2(side, side));
}

}  // namespace pal4::inject::launcher
