#pragma once
#include "pal4inject/types.h"
#include "pal4inject/vr_math.h"
#include "pal4inject/vr_settings.h"
#include <map>
#include <string>

namespace pal4::inject {
void InitializeVrGraphicsFactory();
void ConfigureVr(const VrSettings &settings);
// Called by the main-thread window-message seams; consumes F9/F10 only in VR.
bool HandleVrHotkey(unsigned message, std::uintptr_t key, std::intptr_t flags);
bool VrEnabled();
void ToggleVrUi();
bool VrStoryCutsEnabled();
void QueueVrStoryShot(void *camera, const vrmath::RwMatrix &shot);
bool VrGamepadInputAllowed();
bool DispatchVrKeyboardInput(std::uint32_t key, bool key_up);
void *GetVrReplacementForHook(HookId id);
void SetVrOriginalTrampoline(HookId id, void *trampoline);
std::map<std::string, std::string> VrStatusFields();
} // namespace pal4::inject
