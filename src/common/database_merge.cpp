#include "pal4inject/database_merge.h"

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <stdexcept>

namespace pal4::inject {
namespace {

constexpr std::uint32_t kRow = 0x0132183f;
constexpr std::uint32_t kRowEnd = 0x01321840;
constexpr std::uint32_t kTable = 0x01321841;
constexpr std::uint32_t kTableEnd = 0x01321842;
constexpr std::uint32_t kDatabase = 0x01321844;
// The RW 1.1 enum section precedes the first table.
constexpr std::string_view kFirstTable{"\x0d\0\0\0" "EquipRelation" "\x41\x18\x32\x01", 21};

class Reader {
public:
    explicit Reader(std::string_view bytes) : bytes_(bytes) {}

    std::string_view Take(std::size_t size) {
        if (size > bytes_.size() - offset_) {
            throw std::runtime_error("truncated database");
        }
        const auto result = bytes_.substr(offset_, size);
        offset_ += size;
        return result;
    }

    std::uint32_t Number() {
        const auto bytes = Take(4);
        std::uint32_t result = 0;
        for (unsigned i = 0; i < 4; ++i) {
            result |= static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[i])) << (8 * i);
        }
        return result;
    }

    std::string_view String() { return Take(Number()); }

    void Expect(std::uint32_t marker) {
        if (Number() != marker) throw std::runtime_error("unexpected database marker");
    }

    std::size_t Position() const { return offset_; }

private:
    std::string_view bytes_;
    std::size_t offset_ = 0;
};

void AppendNumber(std::string& output, std::uint32_t value) {
    for (unsigned i = 0; i < 4; ++i) {
        output.push_back(static_cast<char>((value >> (8 * i)) & 0xff));
    }
}

struct Table {
    std::string_view name;
    std::string_view header;
    std::string_view columns;
    std::map<std::uint32_t, std::string_view> rows;
    std::vector<std::uint32_t> order;
};

struct Database {
    std::string_view prefix;
    std::vector<Table> tables;
};

Database Parse(std::string_view bytes) {
    if (bytes.size() > kMaxPal4DatabaseBytes) throw std::runtime_error("database exceeds size limit");
    Reader reader(bytes);
    if (reader.String() != "GAME_DB_FLAG") throw std::runtime_error("unexpected database format");
    reader.Expect(kDatabase);
    const auto table_count = reader.Number();
    const auto first_table = bytes.find(kFirstTable, reader.Position());
    if (first_table == std::string_view::npos || table_count == 0 || table_count > 128) {
        throw std::runtime_error("unexpected Pal4db.db table directory");
    }

    reader.Take(first_table - reader.Position());
    Database result{bytes.substr(0, reader.Position()), {}};
    for (std::uint32_t i = 0; i < table_count; ++i) {
        const auto header_start = reader.Position();
        Table table;
        table.name = reader.String();
        reader.Expect(kTable);
        if (reader.String() != table.name) throw std::runtime_error("inconsistent table name");
        reader.String();  // Display name.
        if (reader.Number() != 0) throw std::runtime_error("unexpected table format");
        const auto column_count = reader.Number();
        table.header = bytes.substr(header_start, reader.Position() - header_start);
        const auto row_count = reader.Number();
        const auto columns_start = reader.Position();
        if (column_count == 0 || column_count > 128 || row_count > 100000) {
            throw std::runtime_error("unexpected table size");
        }
        std::array<std::uint32_t, 128> types{};
        for (std::uint32_t column = 0; column < column_count; ++column) {
            reader.String();  // Field name.
            types[column] = reader.Number();
            if (types[column] > 3) throw std::runtime_error("unsupported column type");
            reader.String();  // Default or enum name.
            reader.String();  // Display name.
        }
        if (types[0] != 1) throw std::runtime_error("expected an integer row ID");
        table.columns = bytes.substr(columns_start, reader.Position() - columns_start);

        for (std::uint32_t row = 0; row < row_count; ++row) {
            const auto begin = reader.Position();
            reader.Expect(kRow);
            const auto id = reader.Number();
            for (std::uint32_t column = 1; column < column_count; ++column) {
                if (types[column] == 2) reader.String();
                else reader.Number();
            }
            reader.Expect(kRowEnd);
            if (!table.rows.emplace(id, bytes.substr(begin, reader.Position() - begin)).second) {
                throw std::runtime_error("duplicate ID in table " + std::string(table.name));
            }
            table.order.push_back(id);
        }
        reader.Expect(kTableEnd);
        result.tables.push_back(std::move(table));
    }
    if (reader.Position() != bytes.size()) throw std::runtime_error("unexpected trailing database data");
    return result;
}

struct Change {
    std::optional<std::string_view> row;
    std::string_view mod_id;
};

struct TableChanges {
    std::map<std::uint32_t, Change> rows;
    std::vector<std::uint32_t> additions;
};

void RecordChange(TableChanges& table, Pal4DatabaseMerge& result,
                  std::string_view table_name, std::uint32_t id, const Change& change,
                  bool is_addition) {
    const auto [previous, inserted] = table.rows.try_emplace(id, change);
    if (inserted && is_addition) table.additions.push_back(id);
    if (!inserted && previous->second.row != change.row) {
        ++result.conflict_count;
        if (result.conflicts.size() < 100) {
            result.conflicts.push_back("table=" + std::string(table_name) +
                " id=" + std::to_string(id) + " kept=" + std::string(previous->second.mod_id) +
                " ignored=" + std::string(change.mod_id));
        }
    }
}

}  // namespace

Pal4DatabaseMerge MergePal4Databases(
    std::string_view original, std::span<const Pal4DatabaseOverlay> overlays) {
    Pal4DatabaseMerge result;
    std::string_view source = "original";
    try {
        const auto base = Parse(original);
        std::vector<TableChanges> changes(base.tables.size());
        for (const auto& overlay : overlays) {
            source = overlay.mod_id;
            const auto mod = Parse(overlay.bytes);
            if (mod.prefix != base.prefix || mod.tables.size() != base.tables.size()) {
                throw std::runtime_error("database version, enums or table count differ");
            }
            for (std::size_t i = 0; i < base.tables.size(); ++i) {
                const auto& before = base.tables[i];
                const auto& after = mod.tables[i];
                if (before.header != after.header || before.columns != after.columns) {
                    throw std::runtime_error("schema differs for table " + std::string(before.name));
                }
                for (const auto id : after.order) {
                    const auto previous = before.rows.find(id);
                    const auto row = after.rows.at(id);
                    if (previous == before.rows.end() || previous->second != row) {
                        RecordChange(changes[i], result, before.name, id, {row, source},
                            previous == before.rows.end());
                    }
                }
                for (const auto id : before.order) {
                    if (!after.rows.contains(id)) {
                        RecordChange(changes[i], result, before.name, id, {std::nullopt, source}, false);
                    }
                }
            }
        }

        source = "combined";
        result.bytes.reserve(original.size());
        result.bytes.append(base.prefix);
        for (std::size_t i = 0; i < base.tables.size(); ++i) {
            const auto& table = base.tables[i];
            const auto& edits = changes[i];
            std::size_t row_count = table.rows.size() + edits.additions.size();
            for (const auto& [id, change] : edits.rows) {
                if (!change.row) --row_count;
            }
            if (row_count > 100000) throw std::runtime_error("merged table exceeds row limit");
            result.bytes.append(table.header);
            AppendNumber(result.bytes, static_cast<std::uint32_t>(row_count));
            result.bytes.append(table.columns);
            const auto append_row = [&](std::string_view row) {
                if (row.size() > kMaxPal4DatabaseBytes - result.bytes.size()) {
                    throw std::runtime_error("merged database exceeds size limit");
                }
                result.bytes.append(row);
            };
            for (const auto id : table.order) {
                const auto change = edits.rows.find(id);
                if (change == edits.rows.end()) append_row(table.rows.at(id));
                else if (change->second.row) append_row(*change->second.row);
            }
            for (const auto id : edits.additions) append_row(*edits.rows.at(id).row);
            AppendNumber(result.bytes, kTableEnd);
            if (result.bytes.size() > kMaxPal4DatabaseBytes) {
                throw std::runtime_error("merged database exceeds size limit");
            }
        }
    } catch (const std::runtime_error& error) {
        result = {};
        result.error = std::string(source) + ": " + error.what();
    }
    return result;
}

}  // namespace pal4::inject
