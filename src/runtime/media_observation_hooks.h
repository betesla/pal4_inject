#pragma once

#include <filesystem>
#include <string>

#include "pal4inject/types.h"

namespace pal4::inject {

class ScopedGiTalkVoiceRequest {
public:
    ScopedGiTalkVoiceRequest() noexcept;
    ~ScopedGiTalkVoiceRequest();
    ScopedGiTalkVoiceRequest(const ScopedGiTalkVoiceRequest&) = delete;
    ScopedGiTalkVoiceRequest& operator=(const ScopedGiTalkVoiceRequest&) = delete;
};

bool IsGiTalkVoiceRequestActive() noexcept;
bool RefreshActiveGiTalkVoiceVolume(std::string* error);

// Plays gamedata\PALSound\<voice_id>.mp3 through the game's AudioSystem for
// dialogue lines that reach the dialogue box without going through giTalk
// (giRandTalk random NPC chatter). Returns true when PlaySample reported an id.
bool PlayDialogueVoiceSample(const std::string& voice_id);

void* GetMediaObservationReplacementForHook(HookId id);
void SetMediaObservationOriginalTrampoline(HookId id, void* trampoline);

// 把 MOD 内路径转成 ANSI 全名（必要时退化到 8.3 名）；不可表示时返回空串。
std::string MediaAnsiPath(const std::filesystem::path& path);

}  // namespace pal4::inject
