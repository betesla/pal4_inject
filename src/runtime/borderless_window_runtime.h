#pragma once

#include <string>
#include <string_view>

#include "pal4mods/official_features.h"

namespace pal4::inject {

const Pal4BorderlessV1& LegacyBorderlessImplementation() noexcept;

bool ApplyBorderlessWindowToCurrentProcess(
    std::string_view requested_monitor,
    std::string* summary);

}  // namespace pal4::inject
