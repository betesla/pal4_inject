#include "dialogue_voice_osd.h"
#include "feature_providers.h"

namespace pal4::inject {

void ShowGiTalkVolumeOsd(float volume) noexcept {
    if (const auto* provider = DialogueVolumeProvider()) provider->show_osd(volume);
}

bool TryGetGiTalkVolumeOsdSnapshot(GiTalkVolumeOsdSnapshot* out) noexcept {
    const auto* provider = DialogueVolumeProvider();
    return provider && out && provider->snapshot_osd(&out->volume, &out->opacity) != 0;
}

}  // namespace pal4::inject
