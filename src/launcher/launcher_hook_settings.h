#pragma once

#include <algorithm>

#include "pal4inject/inject_settings.h"

namespace pal4::inject::launcher {

inline PersistedHookSetting* FindHookSetting(
    InjectPersistedSettings* const settings,
    const HookId id) {
    if (!settings) {
        return nullptr;
    }
    const auto found = std::find_if(
        settings->hooks.begin(),
        settings->hooks.end(),
        [id](const PersistedHookSetting& setting) { return setting.id == id; });
    return found == settings->hooks.end() ? nullptr : &*found;
}

inline void ToggleFeature(PersistedHookSetting* const setting, const bool enabled) {
    if (!setting) {
        return;
    }
    if (enabled) {
        setting->mode = setting->active_mode == HookMode::observe_only
            ? HookMode::replace_with_fallback
            : setting->active_mode;
    } else {
        if (setting->mode != HookMode::observe_only) {
            setting->active_mode = setting->mode;
        }
        setting->mode = HookMode::observe_only;
    }
}

}  // namespace pal4::inject::launcher
