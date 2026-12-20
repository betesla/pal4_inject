#pragma once

namespace pal4::inject {

// Display scaling helpers for Windows 7 through Windows 11.
// Per-monitor DPI APIs are resolved at runtime; Windows 7 and 8 fall back to
// the system DPI reported for the calling process.
int QuerySystemDpi();
int QueryMonitorDpi(void* monitor);
int ScalePercentFromDpi(int dpi);
// Used only to migrate a resolution stored by preview builds that divided
// config.cfg by the Windows scale.
int LogicalToPhysicalPixels(int logical, int scale_percent);

}  // namespace pal4::inject
