#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include <Windows.h>

#include "pal4inject/inject_settings.h"

namespace pal4::inject {

bool StartModSession(HMODULE system_d3d9) noexcept;
bool IsModSession() noexcept;
HMODULE ModSystemD3d9() noexcept;
bool ModFeatureEnabled(std::string_view feature) noexcept;
std::filesystem::path ActiveModDirectory(std::string_view feature);
bool ModSessionNeedsHook(HookId id) noexcept;
void PrepareModPreferences(InjectPersistedSettings& settings);
std::optional<std::filesystem::path> ResolveModResource(
    std::string_view path, bool text_script, bool* is_pal4_database = nullptr);
struct ModDatabaseSource {
    std::string mod_id;
    std::filesystem::path file;
};
// Lists every installed resource of active MODs whose normalized resource path
// starts with `directory` (e.g. "gamedata/dialogue_voice") and ends with `extension`.
std::vector<std::filesystem::path> FindModResources(std::string_view directory,
                                                    std::string_view extension);
std::span<const ModDatabaseSource> ModDatabaseSources() noexcept;
bool ModSessionHasListeners(std::uint32_t id) noexcept;
bool DispatchModEvent(std::uint32_t id, std::uint32_t phase,
                      std::int32_t code = 0, std::int32_t value = 0,
                      const void* payload = nullptr, const char* key = nullptr) noexcept;
void* ScriptQueryEntry() noexcept;
void SetScriptQueryOriginal(void* trampoline) noexcept;
void RecordModPhase(std::string_view phase);
bool SaveModSetting(std::string_view id, std::string_view key, std::string_view value_json,
                    std::string& error);

}  // namespace pal4::inject
