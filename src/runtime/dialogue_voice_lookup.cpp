#include "dialogue_voice_lookup.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "mod_session.h"
#include "pal4inject/runtime_paths.h"

namespace pal4::inject {
namespace {

int HexValue(const char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool DecodeHex(std::string_view hex, std::string* out) {
    if (hex.size() % 2 != 0) return false;
    out->clear();
    out->reserve(hex.size() / 2);
    for (std::size_t i = 0; i < hex.size(); i += 2) {
        const int hi = HexValue(hex[i]);
        const int lo = HexValue(hex[i + 1]);
        if (hi < 0 || lo < 0) return false;
        out->push_back(static_cast<char>((hi << 4) | lo));
    }
    return true;
}

std::string SanitizeForLog(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (const char ch : text) {
        const unsigned char byte = static_cast<unsigned char>(ch);
        out.push_back(byte < 0x20U || byte == 0x7FU ? ' ' : ch);
    }
    while (out.size() > 120) {
        // Trim by code point so UTF-8 stays valid.
        std::size_t cut = out.size() - 1;
        while (cut > 0 && (static_cast<unsigned char>(out[cut]) & 0xC0U) == 0x80U) --cut;
        out.erase(cut);
    }
    return out;
}

std::string Utf8Path(const std::filesystem::path& path) {
    const auto wide = path.generic_wstring();
    if (wide.empty()) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()),
                                         nullptr, 0, nullptr, nullptr);
    if (size <= 0) return {};
    std::string out(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), out.data(), size,
                        nullptr, nullptr);
    return out;
}

void AppendLookupLog(const std::string& line) {
    const auto path = InjectDataDirectory() / "dialogue_voice_lookup.log";
    std::ofstream output(path, std::ios::app | std::ios::binary);
    if (output) {
        output << line << "\r\n";
    }
}

DialogueVoiceLookup& GlobalLookup() {
    static DialogueVoiceLookup lookup;
    return lookup;
}

bool g_tables_loaded = false;

void EnsureDialogueVoiceTablesLoaded() {
    if (g_tables_loaded || !IsModSession()) {
        return;
    }
    // The MOD session object exists before its resource table finishes loading,
    // so only latch once at least one table is visible.
    const auto files = FindModResources(kDialogueVoiceTableDirectory, kDialogueVoiceTableExtension);
    if (files.empty()) {
        return;
    }
    g_tables_loaded = true;
    auto& lookup = GlobalLookup();
    lookup.Reset();

    std::size_t total_entries = 0;
    std::size_t total_rejected = 0;
    for (const auto& path : files) {
        std::ifstream input(path, std::ios::binary);
        if (!input) {
            AppendLookupLog("event=table_unreadable path=" + Utf8Path(path));
            continue;
        }
        const std::string bytes((std::istreambuf_iterator<char>(input)),
                                std::istreambuf_iterator<char>());
        std::size_t rejected = 0;
        const auto added = lookup.AddTableBytes(bytes, &rejected);
        total_entries += added;
        total_rejected += rejected;
        AppendLookupLog("event=table path=" + Utf8Path(path) + " entries=" + std::to_string(added) +
                        " rejected=" + std::to_string(rejected));
    }
    AppendLookupLog("event=loaded files=" + std::to_string(files.size()) +
                    " entries=" + std::to_string(total_entries) +
                    " rejected=" + std::to_string(total_rejected));
}

// Find the full-width colon (GBK A3 BA) that separates speaker from line, scanning whole
// GBK characters so a lead/trail byte pair across a character boundary is not mistaken for
// a colon (e.g. 福 = B8 A3 followed by 海 = BA A3 yields A3 BA at offset 3).
std::size_t FindDialogueVoiceColon(const std::string& plain) {
    for (std::size_t i = 0; i + 1 < plain.size();) {
        const unsigned char lead = static_cast<unsigned char>(plain[i]);
        const unsigned char trail = static_cast<unsigned char>(plain[i + 1]);
        if (lead == 0xA3U && trail == 0xBAU) {
            if (i > 0) return i;
            i += 2;
            continue;
        }
        if (lead >= 0x81U && lead <= 0xFEU && trail >= 0x40U && trail <= 0xFEU) {
            i += 2;
            continue;
        }
        ++i;
    }
    return std::string::npos;
}

}  // namespace

std::string NormalizeDialogueVoiceText(std::string_view raw_gbk) {
    std::string out;
    out.reserve(raw_gbk.size());
    for (std::size_t i = 0; i < raw_gbk.size(); ++i) {
        const unsigned char byte = static_cast<unsigned char>(raw_gbk[i]);
        if (byte == 0x20U || (byte >= 0x09U && byte <= 0x0DU)) {
            continue;
        }
        if (byte == 0xA1U && i + 1 < raw_gbk.size() &&
            static_cast<unsigned char>(raw_gbk[i + 1]) == 0xA1U) {
            ++i;  // GBK full-width space
            continue;
        }
        out.push_back(static_cast<char>(byte));
    }
    return out;
}

DialogueVoiceKey CanonicalDialogueVoiceKey(std::string_view raw_gbk) {
    std::string normalized = NormalizeDialogueVoiceText(raw_gbk);
    // Rich-text markup such as <colour red=255 green=187 blue=0 alpha=255> is not spoken.
    std::string plain;
    plain.reserve(normalized.size());
    for (std::size_t i = 0; i < normalized.size(); ++i) {
        if (normalized[i] == '<') {
            const auto close = normalized.find('>', i + 1);
            if (close != std::string::npos) {
                i = close;
                continue;
            }
        }
        plain.push_back(normalized[i]);
    }
    DialogueVoiceKey key;
    // giTalk receives "<speaker>：<line>".
    const auto colon = FindDialogueVoiceColon(plain);
    if (colon != std::string::npos && colon > 0 && colon + 2 < plain.size()) {
        key.speaker = plain.substr(0, colon);
        key.text = plain.substr(colon + 2);
    } else {
        key.text = std::move(plain);
    }
    return key;
}

std::string DecodeGbkForLog(std::string_view raw_gbk) {
    if (raw_gbk.empty()) return {};
    std::string input(raw_gbk);
    const int wide_size = MultiByteToWideChar(936, 0, input.data(), static_cast<int>(input.size()),
                                              nullptr, 0);
    if (wide_size > 0) {
        std::wstring wide(static_cast<std::size_t>(wide_size), L'\0');
        MultiByteToWideChar(936, 0, input.data(), static_cast<int>(input.size()), wide.data(),
                            wide_size);
        const int size = WideCharToMultiByte(CP_UTF8, 0, wide.data(), wide_size, nullptr, 0,
                                             nullptr, nullptr);
        if (size > 0) {
            std::string utf8(static_cast<std::size_t>(size), '\0');
            WideCharToMultiByte(CP_UTF8, 0, wide.data(), wide_size, utf8.data(), size, nullptr,
                                nullptr);
            return SanitizeForLog(utf8);
        }
    }
    std::string fallback;
    fallback.reserve(raw_gbk.size());
    for (const char ch : raw_gbk) {
        const unsigned char byte = static_cast<unsigned char>(ch);
        fallback.push_back(byte >= 0x20U && byte <= 0x7EU ? ch : '?');
    }
    return fallback;
}

void DialogueVoiceLookup::Reset() {
    entries_.clear();
    by_text_.clear();
    history_.clear();
}

void DialogueVoiceLookup::ResetHistory() { history_.clear(); }

std::size_t DialogueVoiceLookup::AddTableBytes(std::string_view bytes, std::size_t* rejected) {
    std::size_t added = 0;
    std::size_t bad = 0;
    std::size_t begin = 0;
    while (begin <= bytes.size()) {
        const auto end = bytes.find('\n', begin);
        const std::size_t stop = end == std::string_view::npos ? bytes.size() : end;
        std::string_view line = bytes.substr(begin, stop - begin);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        begin = stop + 1;
        if (line.empty() || line.front() == '#') {
            if (end == std::string_view::npos) break;
            continue;
        }
        const auto tab1 = line.find('\t');
        const auto tab2 = tab1 == std::string_view::npos ? std::string_view::npos
                                                         : line.find('\t', tab1 + 1);
        std::string_view id_col = tab1 == std::string_view::npos ? line : line.substr(0, tab1);
        std::string_view text_col = tab1 == std::string_view::npos
                                        ? std::string_view{}
                                        : line.substr(tab1 + 1, tab2 == std::string_view::npos
                                                                   ? std::string_view::npos
                                                                   : tab2 - tab1 - 1);
        std::string_view rest =
            tab2 == std::string_view::npos ? std::string_view{} : line.substr(tab2 + 1);
        const auto tab3 = rest.find('\t');
        std::string_view prev_col = tab3 == std::string_view::npos ? rest : rest.substr(0, tab3);
        std::string_view tail =
            tab3 == std::string_view::npos ? std::string_view{} : rest.substr(tab3 + 1);
        const auto tab4 = tail.find('\t');
        std::string_view speaker_col = tab4 == std::string_view::npos ? tail : tail.substr(0, tab4);
        std::string_view display_col =
            tab4 == std::string_view::npos ? std::string_view{} : tail.substr(tab4 + 1);

        const bool id_ok = !id_col.empty() &&
                           std::all_of(id_col.begin(), id_col.end(),
                                       [](const char c) { return c >= '0' && c <= '9'; });
        std::string text;
        std::string previous;
        std::string speaker;
        if (!id_ok || text_col.empty() || !DecodeHex(text_col, &text) ||
            (!prev_col.empty() && !DecodeHex(prev_col, &previous)) ||
            (!speaker_col.empty() && !DecodeHex(speaker_col, &speaker))) {
            ++bad;
            if (end == std::string_view::npos) break;
            continue;
        }
        text = NormalizeDialogueVoiceText(text);
        previous = NormalizeDialogueVoiceText(previous);
        speaker = NormalizeDialogueVoiceText(speaker);
        if (text.empty()) {
            ++bad;
            if (end == std::string_view::npos) break;
            continue;
        }
        // Skip exact duplicates so several MODs can ship the same table safely.
        bool duplicate = false;
        for (const auto index : by_text_[text]) {
            if (entries_[index].voice_id == id_col && entries_[index].previous == previous &&
                entries_[index].speaker == speaker) {
                duplicate = true;
                break;
            }
        }
        if (!duplicate) {
            DialogueVoiceEntry entry;
            entry.voice_id = std::string(id_col);
            entry.text = std::move(text);
            entry.previous = std::move(previous);
            entry.speaker = std::move(speaker);
            entry.display = SanitizeForLog(display_col);
            by_text_[entry.text].push_back(entries_.size());
            entries_.push_back(std::move(entry));
            ++added;
        }
        if (end == std::string_view::npos) break;
    }
    if (rejected) *rejected += bad;
    return added;
}

DialogueVoiceDecision DialogueVoiceLookup::Resolve(std::string_view raw_gbk) const {
    DialogueVoiceDecision decision;
    const auto key = CanonicalDialogueVoiceKey(raw_gbk);
    const auto found = by_text_.find(key.text);
    if (found == by_text_.end() || found->second.empty()) {
        return decision;  // kNoEntry
    }
    const auto& candidates = found->second;
    decision.candidates = candidates.size();
    decision.display = entries_[candidates.front()].display;

    const auto decide = [this](const std::vector<std::size_t>& matched) {
        DialogueVoiceDecision out;
        out.candidates = matched.size();
        out.display = entries_[matched.front()].display;
        const auto& first_id = entries_[matched.front()].voice_id;
        out.voice_id = first_id;
        out.kind = first_id == "0" ? DialogueVoiceDecision::Kind::kSilent
                                   : DialogueVoiceDecision::Kind::kPlay;
        return out;
    };

    if (candidates.size() == 1) {
        return decide(candidates);
    }

    // First narrow repeated lines down by the speaker label shown in the dialogue box.
    std::vector<std::size_t> pool = candidates;
    if (!key.speaker.empty()) {
        std::vector<std::size_t> same_speaker;
        for (const auto index : candidates) {
            if (entries_[index].speaker == key.speaker) same_speaker.push_back(index);
        }
        if (!same_speaker.empty()) {
            const bool same_audio = std::all_of(
                same_speaker.begin(), same_speaker.end(), [&](const std::size_t index) {
                    return entries_[index].voice_id == entries_[same_speaker.front()].voice_id;
                });
            if (same_audio) {
                return decide(same_speaker);
            }
            pool = std::move(same_speaker);
        }
    }

    // Disambiguate remaining repeated lines by the most recent known preceding line.
    for (auto turn = history_.rbegin(); turn != history_.rend(); ++turn) {
        std::vector<std::size_t> matched;
        for (const auto index : pool) {
            if (!entries_[index].previous.empty() && entries_[index].previous == *turn) {
                matched.push_back(index);
            }
        }
        if (matched.empty()) continue;
        const bool same_audio =
            std::all_of(matched.begin(), matched.end(), [&](const std::size_t index) {
                return entries_[index].voice_id == entries_[matched.front()].voice_id;
            });
        if (same_audio) {
            return decide(matched);
        }
        decision.kind = DialogueVoiceDecision::Kind::kAmbiguous;
        decision.voice_id.clear();
        decision.candidates = matched.size();
        return decision;
    }

    // No preceding line matched. Uniform candidates are still safe to answer.
    const bool same_audio =
        std::all_of(pool.begin(), pool.end(), [&](const std::size_t index) {
            return entries_[index].voice_id == entries_[pool.front()].voice_id;
        });
    if (same_audio) {
        return decide(pool);
    }
    decision.kind = DialogueVoiceDecision::Kind::kNoMatch;
    decision.voice_id.clear();
    return decision;
}

void DialogueVoiceLookup::RecordText(std::string_view raw_gbk) {
    std::string normalized = CanonicalDialogueVoiceKey(raw_gbk).text;
    if (normalized.empty()) return;
    history_.push_back(std::move(normalized));
    while (history_.size() > kDialogueVoiceHistoryDepth) {
        history_.erase(history_.begin());
    }
}

namespace {

DialogueVoiceDecision ObserveDialogueLineTagged(std::string_view raw_gbk, bool has_native_voice,
                                                const char* hook_name) {
    EnsureDialogueVoiceTablesLoaded();
    auto& lookup = GlobalLookup();
    DialogueVoiceDecision decision;
    if (!has_native_voice && lookup.EntryCount() > 0) {
        decision = lookup.Resolve(raw_gbk);
        const std::string display =
            !decision.display.empty() ? decision.display : DecodeGbkForLog(raw_gbk);
        std::string line = std::string("hook=") + hook_name + " media=voice event=voice_lookup ";
        switch (decision.kind) {
            case DialogueVoiceDecision::Kind::kPlay:
                line += "result=hit voice_key=" + decision.voice_id;
                break;
            case DialogueVoiceDecision::Kind::kSilent:
                line += "result=silent";
                break;
            case DialogueVoiceDecision::Kind::kNoMatch:
                line += "result=no_match candidates=" + std::to_string(decision.candidates);
                break;
            case DialogueVoiceDecision::Kind::kAmbiguous:
                line += "result=ambiguous candidates=" + std::to_string(decision.candidates);
                break;
            case DialogueVoiceDecision::Kind::kNoEntry:
                line += "result=miss";
                break;
        }
        line += " text=" + display;
        AppendLookupLog(line);
    }
    lookup.RecordText(raw_gbk);
    return decision;
}

}  // namespace

DialogueVoiceDecision ObserveDialogueLine(std::string_view raw_gbk, bool has_native_voice) {
    return ObserveDialogueLineTagged(raw_gbk, has_native_voice, "gi_talk");
}

DialogueVoiceDecision ObserveDialogueLineFromDialogShow(std::string_view raw_gbk,
                                                        bool has_native_voice) {
    return ObserveDialogueLineTagged(raw_gbk, has_native_voice, "dialogue_text_show");
}

void ResetDialogueVoiceLookupForTests() {
    g_tables_loaded = false;
    GlobalLookup().Reset();
}

}  // namespace pal4::inject
