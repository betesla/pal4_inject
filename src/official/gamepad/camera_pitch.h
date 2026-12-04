#pragma once

#include <cstdint>

#include "pal4mods/host.h"

namespace pal4::inject {

std::int32_t PAL4_MOD_CALL InstallGamepadCameraPitch(
    std::uintptr_t image_base, char* buffer, std::uint32_t capacity);

}  // namespace pal4::inject
