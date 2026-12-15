#ifdef NDEBUG
#undef NDEBUG
#endif

#include <array>
#include <cassert>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <string_view>
#include <utility>

#include "pal4inject/database_merge.h"

namespace {

using pal4::inject::MergePal4Databases;
using pal4::inject::Pal4DatabaseOverlay;
using Row = std::pair<std::uint32_t, std::string_view>;

void Word(std::string& out, std::uint32_t value) {
    for (unsigned i = 0; i < 4; ++i) out.push_back(static_cast<char>((value >> (8 * i)) & 0xff));
}

void String(std::string& out, std::string_view value) {
    Word(out, static_cast<std::uint32_t>(value.size()));
    out.append(value);
}

void Table(std::string& out, std::string_view name, std::initializer_list<Row> rows,
           std::uint32_t value_type = 2) {
    String(out, name);
    Word(out, 0x01321841);
    String(out, name);
    String(out, name);
    Word(out, 0);
    Word(out, 2);
    Word(out, static_cast<std::uint32_t>(rows.size()));

    String(out, "ID");
    Word(out, 1);
    String(out, "");
    String(out, "ID");
    String(out, "VALUE");
    Word(out, value_type);
    String(out, "");
    String(out, "VALUE");
    for (const auto& [id, value] : rows) {
        Word(out, 0x0132183f);
        Word(out, id);
        if (value_type == 2) String(out, value);
        else Word(out, 0);
        Word(out, 0x01321840);
    }
    Word(out, 0x01321842);
}

std::string Database(std::initializer_list<Row> properties,
                     std::initializer_list<Row> skills = {{1, "original skill"}},
                     std::uint32_t skill_type = 2) {
    std::string out;
    String(out, "GAME_DB_FLAG");
    Word(out, 0x01321844);
    Word(out, 3);
    Table(out, "EquipRelation", {{1, "unchanged"}});
    Table(out, "Property", properties);
    Table(out, "Skill", skills, skill_type);
    return out;
}

}  // namespace

int main() {
    const auto original = Database({{1, "base"}, {2, "second"}, {3, "delete me"}, {4, "edit me"}});
    const auto first = Database(
        {{1, "first"}, {2, "second"}, {4, "edit me"}, {100, "new"}, {101, "first new"}},
        {{1, "original skill"}, {101, "different table, same ID"}});
    const auto second = Database(
        {{1, "second edit"}, {2, "second"}, {3, "edited deleted row"}, {4, "edited"},
         {100, "new"}, {101, "second new"}, {102, "another"}},
        {{1, "original skill"}});
    const std::array overlays{Pal4DatabaseOverlay{"mod.first", first},
                              Pal4DatabaseOverlay{"mod.second", second}};
    const auto merged = MergePal4Databases(original, overlays);
    assert(merged.error.empty());
    assert(merged.bytes == Database(
        {{1, "first"}, {2, "second"}, {4, "edited"}, {100, "new"}, {101, "first new"}, {102, "another"}},
        {{1, "original skill"}, {101, "different table, same ID"}}));
    assert(merged.conflict_count == 3);
    assert(merged.conflicts[0] == "table=Property id=1 kept=mod.first ignored=mod.second");

    const std::array reversed{overlays[1], overlays[0]};
    const auto reordered = MergePal4Databases(original, reversed);
    assert(reordered.bytes == Database(
        {{1, "second edit"}, {2, "second"}, {3, "edited deleted row"}, {4, "edited"},
         {100, "new"}, {101, "second new"}, {102, "another"}},
        {{1, "original skill"}, {101, "different table, same ID"}}));
    assert(MergePal4Databases(original, {}).bytes == original);
    assert(MergePal4Databases(original, std::span(overlays).first(1)).bytes == first);

    const std::array same{Pal4DatabaseOverlay{"mod.same", original}, overlays[0]};
    assert(MergePal4Databases(original, same).bytes == first);
    for (const auto& invalid : {first.substr(0, first.size() - 1),
                                Database({{1, "dup"}, {1, "dup"}}),
                                Database({{1, "changed"}}, {{1, ""}}, 1)}) {
        const std::array bad{overlays[0], Pal4DatabaseOverlay{"mod.invalid", invalid}};
        const auto rejected = MergePal4Databases(original, bad);
        assert(rejected.bytes.empty());
        assert(rejected.error.starts_with("mod.invalid:"));
    }
}
