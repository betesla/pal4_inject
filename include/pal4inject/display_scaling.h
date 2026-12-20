#pragma once

namespace pal4::inject {

// Display scaling helpers for Windows 7 through Windows 11.
// Per-monitor DPI APIs are resolved at runtime; Windows 7 and 8 fall back to
// the system DPI reported for the calling process.
int QuerySystemDpi();
int QueryMonitorDpi(void* monitor);
int ScalePercentFromDpi(int dpi);
int PhysicalToLogicalPixels(int physical, int scale_percent);
int LogicalToPhysicalPixels(int logical, int scale_percent);
// stored_percent == 0 follows windows_percent; invalid values fall back to 100.
int EffectiveScalePercent(int stored_percent, int windows_percent);

}  // namespace pal4::inject
