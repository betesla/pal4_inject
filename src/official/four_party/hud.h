#pragma once

#include <cstdint>

namespace pal4::inject::four_party {

void SetHudImageBase(std::uintptr_t image_base) noexcept;
bool OwnsStatusCardLayout(const void* panel) noexcept;
void UpdateHud(bool enabled, void* combat_main_window, void* combat_role_state_window);

}  // namespace pal4::inject::four_party
