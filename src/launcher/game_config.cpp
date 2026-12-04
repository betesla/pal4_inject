#include "game_config.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <span>
#include <string_view>
#include <vector>

namespace pal4::inject::launcher {
namespace {

using Bytes = std::vector<std::uint8_t>;
using ByteView = std::span<const std::uint8_t>;

struct ConfigField {
    std::string_view name;
    int GameDisplayConfig::*member;
};

constexpr std::array kFields{
    ConfigField{"fullscreen", &GameDisplayConfig::fullscreen},
    ConfigField{"height", &GameDisplayConfig::height},
    ConfigField{"sync", &GameDisplayConfig::sync},
    ConfigField{"widescreen", &GameDisplayConfig::widescreen},
    ConfigField{"width", &GameDisplayConfig::width},
};

struct AttributeRange {
    std::size_t start;
    std::size_t end;
};

struct NativeLayout {
    std::array<std::optional<AttributeRange>, kFields.size()> fields;
    std::size_t attribute_count_offset = 0;
    std::uint32_t attribute_count = 0;
    std::size_t children_offset = 0;
};

enum class Format { invalid, missing, native, legacy };

struct ConfigFile {
    Format format = Format::invalid;
    Bytes bytes;
    GameDisplayConfig display;
    NativeLayout layout;
};

std::uint32_t ReadWord(ByteView data, std::uint32_t initial = 0) {
    for (std::size_t i = 0; i < (std::min)(std::size_t{4}, data.size()); ++i) {
        const auto shift = i * 8;
        initial = (initial & ~(0xFFu << shift)) | (std::uint32_t(data[i]) << shift);
    }
    return initial;
}

std::string_view AsString(ByteView data) {
    if (data.empty()) return {};
    return {reinterpret_cast<const char*>(data.data()), data.size()};
}

void AppendWord(Bytes& data, const std::uint32_t value) {
    for (unsigned shift = 0; shift < 32; shift += 8) {
        data.push_back(static_cast<std::uint8_t>(value >> shift));
    }
}

void AppendField(Bytes& data, const ConfigField& field, const GameDisplayConfig& display) {
    AppendWord(data, 1);
    AppendWord(data, static_cast<std::uint32_t>(field.name.size()));
    data.insert(data.end(), field.name.begin(), field.name.end());
    AppendWord(data, static_cast<std::uint32_t>(display.*field.member));
}

int DecodeValue(std::uint32_t type, ByteView data, int fallback) {
    switch (type) {
    case 0:
        return std::bit_cast<std::int8_t>(data.front());
    case 1:
        return std::bit_cast<std::int32_t>(ReadWord(data));
    case 2: {
        const auto value = std::bit_cast<float>(ReadWord(data));
        if (!std::isfinite(value) || value < -2147483648.0F || value >= 2147483648.0F) {
            return (std::numeric_limits<int>::min)();
        }
        return static_cast<int>(value);
    }
    case 3: {
        const std::string text(AsString(data));
        char* end = nullptr;
        const auto value = std::strtol(text.c_str(), &end, 10);
        return end == text.c_str() ? fallback : static_cast<int>(value);
    }
    case 4:
        return std::bit_cast<std::int32_t>(ReadWord(data, static_cast<std::uint32_t>(fallback)));
    default:
        return fallback;
    }
}

// Read the game's binary XML structure and locate only the top-level display
// attributes. All other fields and child nodes stay in their original bytes.
class Reader {
public:
    explicit Reader(ByteView bytes) : bytes_(bytes) {}

    bool Parse(ConfigFile& config) {
        std::uint32_t major = 0;
        std::uint32_t minor = 0;
        return Word(major) && Word(minor) && major <= 1 && (major != 1 || minor <= 1) &&
            Node(0, config) && Remaining() == 0;
    }

private:
    std::size_t Remaining() const { return bytes_.size() - offset_; }

    bool Take(std::size_t size, ByteView& value) {
        if (size > Remaining()) return false;
        value = bytes_.subspan(offset_, size);
        offset_ += size;
        return true;
    }

    bool Word(std::uint32_t& value) {
        ByteView raw;
        if (!Take(4, raw)) return false;
        value = ReadWord(raw);
        return true;
    }

    bool Value(std::uint32_t type, ByteView& value) {
        std::uint32_t size = 0;
        switch (type) {
        case 0: size = 1; break;
        case 1:
        case 2: size = 4; break;
        case 3:
        case 4: if (!Word(size)) return false; break;
        // The original reader skips the value for unrecognized types.
        }
        return Take(size, value);
    }

    bool Node(unsigned depth, ConfigFile& config) {
        ByteView node_name;
        std::uint32_t name_size = 0;
        if (depth > 64 || !Word(name_size) || !Take(name_size, node_name)) return false;
        const auto count_offset = offset_;
        std::uint32_t count = 0;
        if (!Word(count) || count > Remaining() / 8) return false;
        for (std::uint32_t i = 0; i < count; ++i) {
            const auto start = offset_;
            std::uint32_t type = 0;
            ByteView name;
            ByteView value;
            if (!Word(type) || !Word(name_size) || !Take(name_size, name) || !Value(type, value)) {
                return false;
            }
            if (depth != 0) continue;
            for (std::size_t index = 0; index < kFields.size(); ++index) {
                const auto& field = kFields[index];
                if (AsString(name) != field.name || config.layout.fields[index]) continue;
                config.layout.fields[index] = AttributeRange{start, offset_};
                config.display.*field.member = DecodeValue(type, value, GameDisplayConfig{}.*field.member);
                break;
            }
        }
        if (depth == 0) {
            config.layout.attribute_count_offset = count_offset;
            config.layout.attribute_count = count;
            config.layout.children_offset = offset_;
        }
        std::uint32_t child_count = 0;
        if (!Word(child_count) || child_count > Remaining() / 12) return false;
        for (std::uint32_t i = 0; i < child_count; ++i) {
            if (!Node(depth + 1, config)) return false;
        }
        return true;
    }

    ByteView bytes_;
    std::size_t offset_ = 0;
};

std::optional<GameDisplayConfig> ParseLegacy(ByteView data) {
    constexpr std::size_t kPayloadSize = 55;
    if (data.size() != 20 + kPayloadSize && data.size() != 24 + kPayloadSize) return std::nullopt;
    const auto prefix_size = data.size() - kPayloadSize;
    if (!std::all_of(data.begin(), data.begin() + prefix_size, [](auto byte) { return byte == 0; })) {
        return std::nullopt;
    }
    GameDisplayConfig display;
    auto offset = prefix_size;
    for (const auto& field : kFields) {
        if (AsString(data.subspan(offset, field.name.size())) != field.name) return std::nullopt;
        offset += field.name.size();
        display.*field.member = std::bit_cast<std::int32_t>(ReadWord(data.subspan(offset, 4)));
        offset += 4;
    }
    return display;
}

ConfigFile ReadConfig(const std::filesystem::path& path) {
    ConfigFile config;
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    if (!input) {
        std::error_code error;
        const auto status = std::filesystem::symlink_status(path, error);
        if (status.type() == std::filesystem::file_type::not_found) config.format = Format::missing;
        return config;
    }
    const auto size = input.tellg();
    if (size <= 0 || size > (std::numeric_limits<int>::max)()) return config;
    config.bytes.resize(static_cast<std::size_t>(size));
    input.seekg(0);
    if (!input.read(reinterpret_cast<char*>(config.bytes.data()), static_cast<std::streamsize>(size))) {
        return config;
    }
    if (Reader(config.bytes).Parse(config)) {
        config.format = Format::native;
    } else if (const auto legacy = ParseLegacy(config.bytes)) {
        config.format = Format::legacy;
        config.display = *legacy;
    }
    return config;
}

Bytes EncodeOriginal(const GameDisplayConfig& display) {
    Bytes bytes;
    AppendWord(bytes, 1);
    AppendWord(bytes, 1);
    AppendWord(bytes, 0);
    AppendWord(bytes, static_cast<std::uint32_t>(kFields.size()));
    for (const auto& field : kFields) AppendField(bytes, field, display);
    AppendWord(bytes, 0);
    return bytes;
}

Bytes EditOriginal(const ConfigFile& current, const GameDisplayConfig& display) {
    const auto& layout = current.layout;
    std::vector<std::size_t> changes;
    std::vector<std::size_t> additions;
    for (std::size_t index = 0; index < kFields.size(); ++index) {
        const auto member = kFields[index].member;
        if (current.display.*member == display.*member) continue;
        (layout.fields[index] ? changes : additions).push_back(index);
    }
    std::sort(changes.begin(), changes.end(), [&](std::size_t left, std::size_t right) {
        return layout.fields[left]->start < layout.fields[right]->start;
    });

    Bytes bytes;
    const auto original = current.bytes.begin();
    bytes.insert(bytes.end(), original, original + layout.attribute_count_offset);
    AppendWord(bytes, layout.attribute_count + static_cast<std::uint32_t>(additions.size()));
    auto position = layout.attribute_count_offset + 4;
    for (const auto i : changes) {
        const auto range = *layout.fields[i];
        bytes.insert(bytes.end(), original + position, original + range.start);
        AppendField(bytes, kFields[i], display);
        position = range.end;
    }
    bytes.insert(bytes.end(), original + position, original + layout.children_offset);
    for (const auto i : additions) AppendField(bytes, kFields[i], display);
    bytes.insert(bytes.end(), original + layout.children_offset, current.bytes.end());
    return bytes;
}

bool WriteAtomic(const std::filesystem::path& destination, const Bytes& bytes, bool replace) {
    auto temporary = destination;
    temporary += L".pal4plus-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
        std::to_wstring(GetTickCount64()) + L".tmp";
    const HANDLE file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    const auto size = static_cast<DWORD>(bytes.size());
    DWORD written = 0;
    const bool written_ok = WriteFile(file, bytes.data(), size, &written, nullptr) &&
        written == size && FlushFileBuffers(file);
    CloseHandle(file);
    const DWORD flags = MOVEFILE_WRITE_THROUGH | (replace ? MOVEFILE_REPLACE_EXISTING : 0);
    if (written_ok && MoveFileExW(temporary.c_str(), destination.c_str(), flags)) return true;
    DeleteFileW(temporary.c_str());
    return false;
}

}  // namespace

std::optional<GameDisplayConfig> LoadGameConfig(const std::filesystem::path& path) {
    const auto config = ReadConfig(path);
    if (config.format == Format::invalid) return std::nullopt;
    return config.display;
}

bool SaveGameConfig(const std::filesystem::path& path, const GameDisplayConfig& display,
                    std::wstring* error) {
    if (error) error->clear();
    const auto current = ReadConfig(path);
    if (current.format == Format::invalid) {
        if (error) *error = L"无法识别或读取 config.cfg 的原版格式。已保留现有文件。";
        return false;
    }
    if (current.format == Format::native && current.display == display) return true;

    const auto replacement = current.format == Format::native
        ? EditOriginal(current, display) : EncodeOriginal(display);
    const bool exists = current.format != Format::missing;
    if (exists) {
        auto backup = path;
        backup += L".bak";
        if (!WriteAtomic(backup, current.bytes, true)) {
            if (error) *error = L"无法备份 config.cfg。已保留现有文件。";
            return false;
        }
    }
    if (!WriteAtomic(path, replacement, exists)) {
        if (error) *error = L"无法保存 config.cfg。请检查游戏目录的写入权限。";
        return false;
    }
    return true;
}

}  // namespace pal4::inject::launcher
