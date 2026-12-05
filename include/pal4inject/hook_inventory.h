#pragma once

#include <vector>

#include "pal4inject/types.h"

namespace pal4::inject {

bool IsBootstrapHook(HookId id) noexcept;
std::vector<HookDescriptor> BuildHookInventorySkeleton();

}  // namespace pal4::inject
