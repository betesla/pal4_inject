#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace pal4::inject {

// Active content MODs may ship dialogue voice tables under this directory.
// Every active *.tsv found there is merged in path order; the first entry wins
// for identical (text, previous) pairs.
inline constexpr std::string_view kDialogueVoiceTableDirectory = "gamedata/dialogue_voice";
inline constexpr std::string_view kDialogueVoiceTableExtension = ".tsv";
inline constexpr std::size_t kDialogueVoiceHistoryDepth = 8;

// Drops ASCII whitespace and the GBK full-width space (A1 A1) from raw GBK bytes.
std::string NormalizeDialogueVoiceText(std::string_view raw_gbk);

// Converts a GBK dialogue string into sanitized UTF-8 for log files.
std::string DecodeGbkForLog(std::string_view raw_gbk);

struct DialogueVoiceEntry {
    std::string voice_id;  // "" never stored; "0" marks a deliberate silent line
    std::string text;      // normalized GBK bytes
    std::string previous;  // normalized GBK bytes of the preceding line, may be empty
    std::string speaker;   // normalized GBK speaker label shown before "：", may be empty
    std::string display;   // optional UTF-8 text for logs
};

struct DialogueVoiceKey {
    std::string speaker;  // GBK speaker label before "：", empty when absent
    std::string text;     // GBK line text with markup tags removed
};

// Canonical lookup key: normalized text with markup tags (<colour ...>) removed and
// split into the speaker label and the line text.
DialogueVoiceKey CanonicalDialogueVoiceKey(std::string_view raw_gbk);

struct DialogueVoiceDecision {
    enum class Kind { kNoEntry, kPlay, kSilent, kNoMatch, kAmbiguous };
    Kind kind = Kind::kNoEntry;
    std::string voice_id;
    std::string display;
    std::size_t candidates = 0;
};

// Table format (ASCII TSV, one entry per line):
//   voice_id <TAB> text_hex <TAB> previous_hex <TAB> speaker_hex [<TAB> display_utf8]
// Lines starting with '#' and blank lines are ignored. "0" means the line is
// deliberately silent: the hook leaves the empty voice key untouched.
class DialogueVoiceLookup {
public:
    void Reset();

    // Parses one table and appends its entries. Returns the number of entries added.
    std::size_t AddTableBytes(std::string_view bytes, std::size_t* rejected = nullptr);

    std::size_t EntryCount() const noexcept { return entries_.size(); }

    // Resolves a dialogue line against the table using the history of previous lines.
    DialogueVoiceDecision Resolve(std::string_view raw_gbk) const;

    // Appends the normalized text of a performed line to the history window.
    void RecordText(std::string_view raw_gbk);

    void ResetHistory();

private:
    std::vector<DialogueVoiceEntry> entries_;
    std::unordered_map<std::string, std::vector<std::size_t>> by_text_;
    std::vector<std::string> history_;  // oldest first
};

// Host-side singleton used by the giTalk hook.
// Loads every active MOD table once (retries until the MOD session exists) and
// appends human-readable lines to mods/dialogue_voice_lookup.log.
DialogueVoiceDecision ObserveDialogueLine(std::string_view raw_gbk, bool has_native_voice);
// Same lookup for lines shown through the dialogue-box text setter outside giTalk
// (giRandTalk random NPC chatter). Logs with hook=dialogue_text_show.
DialogueVoiceDecision ObserveDialogueLineFromDialogShow(std::string_view raw_gbk,
                                                        bool has_native_voice);
void ResetDialogueVoiceLookupForTests();


}  // namespace pal4::inject
