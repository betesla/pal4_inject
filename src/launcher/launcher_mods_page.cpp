#include "launcher_mods_page.h"

#include "imgui.h"
#include "launcher_hook_settings.h"

namespace pal4::inject::launcher {
namespace {

using DrawModToggle = void (*)(const char*, InjectPersistedSettings&);

struct LauncherMod {
    const char* id;
    const char* name;
    const char* author;
    const char* description;
    const char* homepage;
    DrawModToggle draw_toggle;
};

void DrawFourPartyToggle(const char* name, InjectPersistedSettings& settings) {
    ImGui::Checkbox(name, &settings.four_party_combat);
}

void DrawVrToggle(const char* name, InjectPersistedSettings& settings) {
    ImGui::Checkbox(name, &settings.vr.enabled);
}

void DrawTextScriptToggle(const char* name, InjectPersistedSettings& settings) {
    bool enabled = settings.script_mode == ScriptMode::cs;
    if (ImGui::Checkbox(name, &enabled)) {
        settings.script_mode = enabled ? ScriptMode::cs : ScriptMode::csb;
    }
}

bool IsHookReplacing(const HookMode mode) {
    return mode == HookMode::replace_with_fallback || mode == HookMode::replace_strict;
}

template <HookId Id>
void DrawHookToggle(const char* name, InjectPersistedSettings& settings) {
    auto* const hook = FindHookSetting(&settings, Id);
    bool enabled = hook && IsHookReplacing(hook->mode);
    ImGui::BeginDisabled(!hook);
    if (ImGui::Checkbox(name, &enabled) && hook) {
        if (enabled && !IsHookReplacing(hook->active_mode)) {
            hook->active_mode = HookMode::replace_with_fallback;
        }
        ToggleFeature(hook, enabled);
    }
    ImGui::EndDisabled();
}

constexpr char kNorthWindAuthor[] = "北风7P";
constexpr char kNorthWindHome[] = "https://space.bilibili.com/109801988";

constexpr LauncherMod kLauncherMods[] = {
    {
        "four_party_combat",
        "四人出战",
        "一行琉璃",
        "四名可参战角色全员上场，显示第四人的状态卡和行动条头像。游戏内可在「队列」切换。",
        "https://space.bilibili.com/524991397",
        &DrawFourPartyToggle,
    },
    {
        "steamvr",
        "SteamVR 第三人称",
        kNorthWindAuthor,
        "探索时使用双眼立体与头部跟踪，战斗、菜单和过场在虚拟大屏显示。F9 回正，F11 切换大屏。",
        kNorthWindHome,
        &DrawVrToggle,
    },
    {
        "loose_file_overlay",
        "松散文件覆盖",
        kNorthWindAuthor,
        "优先读取游戏目录下 gamepatch 中的同路径资源，便于替换贴图、模型、界面和脚本。",
        kNorthWindHome,
        &DrawHookToggle<HookId::loose_file_overlay>,
    },
    {
        "text_scripts",
        "CS 文本脚本",
        kNorthWindAuthor,
        "开启时运行 CS 文本脚本，关闭时运行原版 CSB。配合松散文件覆盖可从 gamepatch 读取文本脚本。",
        kNorthWindHome,
        &DrawTextScriptToggle,
    },
    {
        "camera_pitch_guard",
        "相机俯仰保护",
        kNorthWindAuthor,
        "限制自由镜头的上下视角，防止接近垂直方向时发生翻转。",
        kNorthWindHome,
        &DrawHookToggle<HookId::camera_update_matrix>,
    },
};

}  // namespace

void DrawModsPage(InjectPersistedSettings& settings) {
    ImGui::TextUnformatted("其他 MOD");
    ImGui::Separator();

    if (!ImGui::BeginTable(
            "other_mods",
            4,
            ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_RowBg)) {
        return;
    }
    ImGui::TableSetupColumn("MOD", ImGuiTableColumnFlags_WidthFixed, 185.0F);
    ImGui::TableSetupColumn("作者", ImGuiTableColumnFlags_WidthFixed, 90.0F);
    ImGui::TableSetupColumn("说明", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("链接", ImGuiTableColumnFlags_WidthFixed, 88.0F);
    ImGui::TableHeadersRow();

    for (const auto& mod : kLauncherMods) {
        ImGui::PushID(mod.id);
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        mod.draw_toggle(mod.name, settings);
        ImGui::TableSetColumnIndex(1);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(mod.author);
        ImGui::TableSetColumnIndex(2);
        ImGui::AlignTextToFramePadding();
        ImGui::TextWrapped("%s", mod.description);
        ImGui::TableSetColumnIndex(3);
        ImGui::AlignTextToFramePadding();
        ImGui::TextLinkOpenURL("作者主页", mod.homepage);
        ImGui::PopID();
    }
    ImGui::EndTable();
}

}  // namespace pal4::inject::launcher
