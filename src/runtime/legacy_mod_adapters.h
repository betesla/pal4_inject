#pragma once

#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "../mods/store.h"
#include "pal4inject/inject_settings.h"

namespace pal4::inject {

// Compatibility for signed official packages published without required_hooks.
// An absent result means this package must be upgraded before registration.
std::optional<std::span<const HookId>> LegacyOfficialHooks(std::string_view feature);
void PrepareLegacyModSettings(const mods::Installed& mod, InjectPersistedSettings& settings);

class LegacyModSettingChange {
public:
    LegacyModSettingChange(const mods::Manifest& mod, std::string_view key);
    ~LegacyModSettingChange();
    LegacyModSettingChange(const LegacyModSettingChange&) = delete;
    LegacyModSettingChange& operator=(const LegacyModSettingChange&) = delete;

    bool Prepare(const nlohmann::json& value, std::string& error);
    void Commit(const nlohmann::json& value);

private:
    enum class Field { none, four_party, dialogue_gain };
    Field field_ = Field::none;
    std::optional<bool> previous_four_party_;
};

}  // namespace pal4::inject
