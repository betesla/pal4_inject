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
};

// Edits the caller-owned draft. The caller decides when to apply and persist it.
bool DrawModPanel(const nlohmann::json& panel, nlohmann::json& values, PanelState& state);

}  // namespace pal4::mods
