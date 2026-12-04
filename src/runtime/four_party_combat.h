#pragma once

#include <cstdint>
#include <string>

namespace pal4::inject {

bool InstallFourPartyCombat(std::string* error);
bool ChangeFourPartyCombatMode(bool enabled);
bool HandleFourPartyInputMessage(std::uint32_t message, std::uintptr_t key, std::intptr_t data);
bool TryConsumeFourPartyGamepadY(bool pressed, bool just_pressed);

}  // namespace pal4::inject
