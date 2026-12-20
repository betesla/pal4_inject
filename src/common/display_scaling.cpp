#include "pal4inject/display_scaling.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <cmath>

namespace pal4::inject {
namespace {

using GetDpiForMonitorFn = HRESULT (WINAPI*)(HMONITOR, int, UINT*, UINT*);

constexpr int kMonitorDpiTypeEffective = 0;
constexpr int kMinimumScalePercent = 50;
constexpr int kMaximumScalePercent = 500;

int SystemDpi() {
    const HDC dc = GetDC(nullptr);
    if (!dc) {
        return 96;
    }
    const int dpi = GetDeviceCaps(dc, LOGPIXELSX);
    ReleaseDC(nullptr, dc);
    return dpi > 0 ? dpi : 96;
}

}  // namespace

int QuerySystemDpi() {
    return SystemDpi();
}

int QueryMonitorDpi(void* const monitor) {
    if (monitor) {
        // GetDpiForMonitor exists on Windows 8.1 and later. Load shcore lazily so
        // Windows 7 and 8 keep using the system DPI without importing new APIs.
        HMODULE shcore = GetModuleHandleW(L"shcore.dll");
        if (!shcore) {
            shcore = LoadLibraryW(L"shcore.dll");
        }
        if (shcore) {
            const auto get_dpi = reinterpret_cast<GetDpiForMonitorFn>(
                GetProcAddress(shcore, "GetDpiForMonitor"));
            UINT dpi_x = 0;
            UINT dpi_y = 0;
            if (get_dpi &&
                SUCCEEDED(get_dpi(static_cast<HMONITOR>(monitor),
                    kMonitorDpiTypeEffective, &dpi_x, &dpi_y)) &&
                dpi_x > 0) {
                return static_cast<int>(dpi_x);
            }
        }
    }
    return SystemDpi();
}

int ScalePercentFromDpi(const int dpi) {
    if (dpi <= 0) {
        return 100;
    }
    const long percent = std::lround(static_cast<double>(dpi) * 100.0 / 96.0);
    if (percent < kMinimumScalePercent) {
        return kMinimumScalePercent;
    }
    if (percent > kMaximumScalePercent) {
        return kMaximumScalePercent;
    }
    return static_cast<int>(percent);
}

int PhysicalToLogicalPixels(const int physical, const int scale_percent) {
    if (physical <= 0 || scale_percent <= 0 || scale_percent == 100) {
        return physical;
    }
    const long value = std::lround(
        static_cast<double>(physical) * 100.0 / static_cast<double>(scale_percent));
    return value > 0 ? static_cast<int>(value) : 1;
}

int LogicalToPhysicalPixels(const int logical, const int scale_percent) {
    if (logical <= 0 || scale_percent <= 0 || scale_percent == 100) {
        return logical;
    }
    const long value = std::lround(
        static_cast<double>(logical) * static_cast<double>(scale_percent) / 100.0);
    return value > 0 ? static_cast<int>(value) : 1;
}

int EffectiveScalePercent(const int stored_percent, const int windows_percent) {
    const int selected = stored_percent > 0 ? stored_percent : windows_percent;
    if (selected < kMinimumScalePercent || selected > kMaximumScalePercent) {
        return 100;
    }
    return selected;
}

}  // namespace pal4::inject
