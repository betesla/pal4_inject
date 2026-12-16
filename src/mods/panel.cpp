#include "panel.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_set>
#include <utility>
#include <vector>

#include "imgui.h"

namespace pal4::mods {
namespace {

using Json = nlohmann::json;

const Json* Member(const Json& document, const std::string_view key) {
    if (!document.is_object()) {
        return nullptr;
    }
    const auto it = document.find(key);
    return it == document.end() ? nullptr : &*it;
}

std::string Text(const Json& document, const std::string_view key, std::string fallback = {}) {
    const Json* value = Member(document, key);
    return value && value->is_string() ? value->get<std::string>() : fallback;
}

bool Flag(const Json& document, const std::string_view key) {
    const Json* value = Member(document, key);
    return value && value->is_boolean() && value->get<bool>();
}

bool FiniteNumber(const Json& value) {
    return value.is_number() && std::isfinite(value.get<double>());
}

double Number(const Json& document, const std::string_view key, const double fallback) {
    const Json* value = Member(document, key);
    return value && FiniteNumber(*value) ? value->get<double>() : fallback;
}

const Json* FindField(const Json& panel, const std::string_view key) {
    if (!panel.is_array()) {
        return nullptr;
    }
    for (const auto& group : panel) {
        const Json* fields = Member(group, "fields");
        if (!fields || !fields->is_array()) {
            continue;
        }
        for (const auto& field : *fields) {
            if (Text(field, "id") == key) {
                return &field;
            }
        }
    }
    return nullptr;
}

std::size_t MaxLength(const Json& field) {
    return static_cast<std::size_t>(std::clamp(Number(field, "max_length", 256), 1.0, 4096.0));
}

bool IsKeyName(const std::string& key) {
    if (key.size() > 64) {
        return false;
    }
    return std::all_of(key.begin(), key.end(), [](const unsigned char ascii) {
        return (ascii >= 'A' && ascii <= 'Z') || (ascii >= 'a' && ascii <= 'z') ||
            (ascii >= '0' && ascii <= '9') || ascii == '+' || ascii == '_' || ascii == '-';
    });
}

bool ValidFieldValue(const Json& field, const Json& value) {
    const auto type = Text(field, "type");
    if (type == "bool") {
        return value.is_boolean();
    }
    if (type == "text" || type == "keybind") {
        if (!value.is_string()) {
            return false;
        }
        const auto& text = value.get_ref<const std::string&>();
        return type == "keybind" ? IsKeyName(text) :
            (text.size() <= MaxLength(field) && text.find('\0') == text.npos);
    }
    if (type == "enum") {
        const Json* options = Member(field, "options");
        return options && options->is_array() &&
            std::any_of(options->begin(), options->end(), [&value](const Json& option) {
                const Json* entry = Member(option, "value");
                return entry && *entry == value;
            });
    }
    if (type == "int" || type == "slider" || type == "float") {
        if (!FiniteNumber(value)) {
            return false;
        }
        const Json* defaults = Member(field, "default");
        const bool integral = type == "int" || (type == "slider" && defaults &&
                                                 defaults->is_number_integer());
        if (integral && (!value.is_number_integer() ||
                         value.get<double>() < (std::numeric_limits<int>::min)() ||
                         value.get<double>() > (std::numeric_limits<int>::max)())) {
            return false;
        }
        const auto n = value.get<double>();
        return n >= Number(field, "min", -(std::numeric_limits<double>::max)()) &&
            n <= Number(field, "max", (std::numeric_limits<double>::max)());
    }
    return false;
}

bool ValidFieldId(const std::string& id) {
    return !id.empty() && id.size() <= 64 &&
        std::all_of(id.begin(), id.end(), [](const unsigned char ascii) {
            return (ascii >= 'a' && ascii <= 'z') || (ascii >= '0' && ascii <= '9') ||
                ascii == '_' || ascii == '-' || ascii == '.';
        });
}

bool IsFileExtension(const Json& value) {
    if (!value.is_string()) return false;
    const auto& extension = value.get_ref<const std::string&>();
    return !extension.empty() && std::all_of(extension.begin(), extension.end(), [](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '_' || c == '-';
    });
}

bool ValidateFieldDefinition(const Json& field, std::string& error) {
    const auto id = Text(field, "id");
    const auto type = Text(field, "type");
    const Json* defaults = Member(field, "default");
    if (!defaults || !ValidFieldValue(field, *defaults)) {
        error = "字段 " + id + " 的类型或默认值无效";
        return false;
    }
    for (const char* limit : {"min", "max", "step", "max_length"}) {
        if (const Json* member = Member(field, limit); member && !FiniteNumber(*member)) {
            error = "字段 " + id + " 的数值范围无效";
            return false;
        }
    }
    if (type == "slider" &&
        (!Member(field, "min") || !Member(field, "max") ||
         Number(field, "min", 0) >= Number(field, "max", 0))) {
        error = "滑条 " + id + " 需要有效的最小值和最大值";
        return false;
    }
    if (const Json* extensions = Member(field, "file_picker"); extensions &&
        (type != "text" || !extensions->is_array() ||
         !std::all_of(extensions->begin(), extensions->end(), IsFileExtension))) {
        error = "字段 " + id + " 的文件选择扩展名无效";
        return false;
    }
    if (const Json* live = Member(field, "live"); live && !live->is_boolean()) {
        error = "字段 " + id + " 的生效方式无效";
        return false;
    }
    return true;
}

bool DrawNumeric(const Json& field, const std::string& label, Json& value) {
    const auto type = Text(field, "type");
    const Json* defaults = Member(field, "default");
    const bool integral = type == "int" || (type == "slider" && defaults &&
                                             defaults->is_number_integer());
    const bool slider = type == "slider";
    const double step = Number(field, "step", 0.0);
    constexpr auto flags = ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_NoRoundToFormat;
    if (integral) {
        constexpr int int_min = (std::numeric_limits<int>::min)() / 2;
        constexpr int int_max = (std::numeric_limits<int>::max)() / 2;
        const int lo = static_cast<int>(std::clamp(Number(field, "min", int_min),
                                                   static_cast<double>(int_min), static_cast<double>(int_max)));
        const int hi = static_cast<int>(std::clamp(Number(field, "max", int_max),
                                                   static_cast<double>(lo), static_cast<double>(int_max)));
        int current = value.get<int>();
        const int increment = static_cast<int>(std::clamp(step, 0.0, static_cast<double>(int_max)));
        const bool edited = slider
            ? ImGui::SliderInt(label.c_str(), &current, lo, hi, "%d", flags)
            : ImGui::InputInt(label.c_str(), &current, increment, 0);
        if (edited) {
            value = std::clamp(current, lo, hi);
            return true;
        }
        return false;
    }
    double current = value.get<double>();
    const double low = Number(field, "min", -1e12);
    const double high = Number(field, "max", 1e12);
    const bool edited = slider
        ? ImGui::SliderScalar(label.c_str(), ImGuiDataType_Double, &current, &low, &high, "%.4g", flags)
        : ImGui::InputDouble(label.c_str(), &current, step, 0, "%.6g");
    if (edited && std::isfinite(current) && low <= high) {
        if (slider && step > 0 && std::isfinite((current - low) / step)) {
            current = low + std::round((current - low) / step) * step;
        }
        value = std::clamp(current, low, high);
        return true;
    }
    return false;
}

bool IsBindableKey(const int key) {
    return key >= ImGuiKey_Tab && key <= ImGuiKey_AppForward &&
        key != ImGuiKey_LeftCtrl && key != ImGuiKey_RightCtrl &&
        key != ImGuiKey_LeftShift && key != ImGuiKey_RightShift &&
        key != ImGuiKey_LeftAlt && key != ImGuiKey_RightAlt &&
        key != ImGuiKey_LeftSuper && key != ImGuiKey_RightSuper;
}

bool DrawKeybind(const std::string& id, const std::string& label, Json& value, PanelState& state) {
    const auto previous = value.get<std::string>();
    if (state.capturing_key != id) {
        const auto button = (previous.empty() ? std::string("未设置") : previous) + "##bind";
        if (ImGui::Button(button.c_str())) {
            state.capturing_key = id;
        }
    } else {
        ImGui::Button("请按键，Esc 取消##bind");
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            state.capturing_key.clear();
        } else {
            for (int key = ImGuiKey_NamedKey_BEGIN; key < ImGuiKey_NamedKey_END; ++key) {
                const auto named = static_cast<ImGuiKey>(key);
                if (!(IsBindableKey(key) ||
                      (key >= ImGuiKey_GamepadStart && key <= ImGuiKey_GamepadRStickDown)) ||
                    !ImGui::IsKeyPressed(named, false)) {
                    continue;
                }
                const ImGuiIO& io = ImGui::GetIO();
                std::string next;
                if (io.KeyCtrl) next += "Ctrl+";
                if (io.KeyShift) next += "Shift+";
                if (io.KeyAlt) next += "Alt+";
                if (io.KeySuper) next += "Super+";
                next += ImGui::GetKeyName(named);
                state.capturing_key.clear();
                if (IsKeyName(next) && next != previous) {
                    value = std::move(next);
                    return true;
                }
                break;
            }
        }
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("清除##bind") && !previous.empty()) {
        value = "";
        state.capturing_key.clear();
        return true;
    }
    ImGui::SameLine();
    ImGui::TextUnformatted(label.c_str());
    return false;
}

bool DrawTextField(const Json& field, const std::string& id, const std::string& label,
                   Json& value, PanelState& state, PanelFilePicker pick_file) {
    const auto& current = value.get_ref<const std::string&>();
    std::vector<char> buffer(MaxLength(field) + 1, 0);
    std::copy_n(current.data(), (std::min)(current.size(), buffer.size() - 1), buffer.data());

    const auto* extensions = Member(field, "file_picker");
    const bool can_browse = extensions && pick_file;
    constexpr char browse[] = "浏览…";
    if (can_browse) {
        const auto& style = ImGui::GetStyle();
        const float button_width = ImGui::CalcTextSize(browse).x + style.FramePadding.x * 2;
        ImGui::SetNextItemWidth((std::max)(1.0F, ImGui::CalcItemWidth() - button_width - style.ItemSpacing.x));
    }
    bool changed = ImGui::InputText(label.c_str(), buffer.data(), buffer.size()) && current != buffer.data();
    if (changed) {
        value = std::string(buffer.data());
        if (state.file_pick_error == id) state.file_pick_error.clear();
    }
    if (can_browse) {
        ImGui::SameLine();
        if (ImGui::Button(browse)) {
            std::string selected = pick_file(*extensions);
            if (!selected.empty()) {
                if (selected.size() > MaxLength(field)) {
                    state.file_pick_error = id;
                } else {
                    changed |= value != selected;
                    value = std::move(selected);
                    if (state.file_pick_error == id) state.file_pick_error.clear();
                }
            }
        }
        if (state.file_pick_error == id) ImGui::TextWrapped("文件路径超出此字段的长度限制。");
    }
    return changed;
}

bool DrawField(const Json& field, Json& value, PanelState& state, PanelFilePicker pick_file) {
    const auto type = Text(field, "type");
    const auto id = Text(field, "id");
    const auto label = Text(field, "label", id);
    if (type == "bool") {
        bool edited = value.get<bool>();
        if (ImGui::Checkbox(label.c_str(), &edited)) {
            value = edited;
            return true;
        }
    } else if (type == "text") {
        return DrawTextField(field, id, label, value, state, pick_file);
    } else if (type == "enum") {
        const auto& options = *Member(field, "options");
        const auto current = std::find_if(options.begin(), options.end(), [&value](const Json& row) {
            const auto* option = Member(row, "value");
            return option && *option == value;
        });
        const auto preview = current == options.end() ? std::string() :
            Text(*current, "label", value.dump());
        bool changed = false;
        if (ImGui::BeginCombo(label.c_str(), preview.c_str())) {
            for (const auto& option : options) {
                const auto* choice = Member(option, "value");
                if (!choice) continue;
                const bool selected = value == *choice;
                const auto name = Text(option, "label", choice->dump());
                if (ImGui::Selectable(name.c_str(), selected) && !selected) {
                    value = *choice;
                    changed = true;
                }
                if (selected) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
        return changed;
    } else if (type == "keybind") {
        return DrawKeybind(id, label, value, state);
    } else {
        return DrawNumeric(field, label, value);
    }
    return false;
}

}  // namespace

bool ValidatePanelSchema(const Json& panel, std::string& error) {
    if (!panel.is_array() || panel.size() > 24) {
        error = "配置面板必须是一组设置分组";
        return false;
    }
    std::unordered_set<std::string> ids;
    for (const auto& group : panel) {
        const Json* fields = Member(group, "fields");
        if (!fields || !fields->is_array() || fields->size() > 128) {
            error = "配置分组的设置项无效";
            return false;
        }
        for (const auto& field : *fields) {
            const auto id = Text(field, "id");
            if (!ValidFieldId(id) || !ids.insert(id).second) {
                error = "配置字段 ID 无效或重复";
                return false;
            }
            if (!ValidateFieldDefinition(field, error)) {
                return false;
            }
        }
    }
    return true;
}

bool ValidatePanelValue(const Json& panel, const std::string_view key, const Json& value,
                        std::string& error) {
    const Json* field = FindField(panel, key);
    if (!field || !ValidFieldValue(*field, value)) {
        error = "设置值不在配置面板声明的范围内";
        return false;
    }
    return true;
}

bool IsLivePanelField(const Json& panel, const std::string_view key) {
    const Json* field = FindField(panel, key);
    return field && Flag(*field, "live");
}

Json ResolvePanelValues(const Json& panel, const Json& saved) {
    Json effective = Json::object();
    if (!panel.is_array()) {
        return effective;
    }
    for (const auto& group : panel) {
        const Json* fields = Member(group, "fields");
        if (!fields || !fields->is_array()) continue;
        for (const auto& field : *fields) {
            const auto id = Text(field, "id");
            const Json* default_value = Member(field, "default");
            if (id.empty() || !default_value || !ValidFieldValue(field, *default_value)) continue;
            const Json* saved_value = Member(saved, id);
            effective[id] = saved_value && ValidFieldValue(field, *saved_value) ? *saved_value : *default_value;
        }
    }
    return effective;
}

bool DrawModPanel(const Json& panel, Json& values, PanelState& state, PanelFilePicker pick_file) {
    if (!panel.is_array() || !values.is_object()) {
        return false;
    }
    bool changed = false;
    int group_index = 0;
    for (const auto& group : panel) {
        ImGui::PushID(group_index++);
        const auto title = Text(group, "title");
        const auto help = Text(group, "help");
        if (!title.empty()) ImGui::SeparatorText(title.c_str());
        if (!help.empty()) ImGui::TextWrapped("%s", help.c_str());
        const auto* fields = Member(group, "fields");
        if (fields && fields->is_array()) {
            for (const auto& field : *fields) {
                const auto id = Text(field, "id");
                const auto it = values.find(id);
                if (it == values.end() || !ValidFieldValue(field, *it)) continue;
                ImGui::PushID(id.c_str());
                changed |= DrawField(field, *it, state, pick_file);
                const auto help_text = Text(field, "help");
                if (!help_text.empty()) ImGui::TextDisabled("%s", help_text.c_str());
                ImGui::TextDisabled("%s", Flag(field, "live") ? "支持游戏内实时应用" : "下次启动生效");
                ImGui::Spacing();
                ImGui::PopID();
            }
        }
        ImGui::PopID();
    }
    return changed;
}

}  // namespace pal4::mods
