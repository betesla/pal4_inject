#pragma once

#include <cstdint>

namespace pal4::inject {

// Called once during host startup for the verified RW 1.1 LAA image.
bool InstallLaaShaderNameFix(std::uintptr_t image_base) noexcept;

}  // namespace pal4::inject
