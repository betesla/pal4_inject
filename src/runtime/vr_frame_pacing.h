#pragma once
#include <cstdint>
#include <string>
namespace pal4::inject {
// Redirect only the native frame-admission comparison. Elapsed-time computation,
// accumulation and the callback's delta-time argument are left intact.
bool InstallVrFramePacing(std::uintptr_t module_base, std::string *error);
void SetVrFramePacingActive(bool active);
bool VrFramePacingActive();
} // namespace pal4::inject
