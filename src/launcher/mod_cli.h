#pragma once

#include <filesystem>

namespace pal4::inject::launcher {

int RunModCli(int argc, wchar_t* const* argv, const std::filesystem::path& manager_root);
void PrintModCliUsage();

}  // namespace pal4::inject::launcher
