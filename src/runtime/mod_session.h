#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string_view>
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
std::optional<std::filesystem::path> ResolveModResource(std::string_view path, bool text_script);
bool DispatchModEvent(std::uint32_t id, std::uint32_t phase,
                      std::int32_t code = 0, std::int32_t value = 0) noexcept;
void RecordModPhase(std::string_view phase);
bool SaveModFeatureSetting(std::string_view feature, std::string_view key,
                           std::int32_t value, std::string& error);

}  // namespace pal4::inject
