#pragma once

#include <string>
#include <string_view>

#include <nlohmann/json.hpp>

namespace pal4::mods {

bool ValidatePanelSchema(const nlohmann::json& panel, std::string& error);
bool ValidatePanelValue(const nlohmann::json& panel, std::string_view key,
                        const nlohmann::json& value, std::string& error);
bool IsLivePanelField(const nlohmann::json& panel, std::string_view key);
nlohmann::json ResolvePanelValues(const nlohmann::json& panel, const nlohmann::json& saved);

struct PanelState {
    std::string capturing_key;
    std::string file_pick_error;
};

// The launcher supplies a native picker. An empty path means no selection.
using PanelFilePicker = std::string (*)(const nlohmann::json& extensions);

// Edits the caller-owned draft. The caller decides when to apply and persist it.
bool DrawModPanel(const nlohmann::json& panel, nlohmann::json& values, PanelState& state,
                  PanelFilePicker pick_file = nullptr);

}  // namespace pal4::mods
