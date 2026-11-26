#include <schemata/schema/migrate.h>

#include "bookkeeping.h"
#include "schema_lock.h"
#include "target_schema.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <format>
#include <map>
#include <set>

#include <schemata/core/error.h>
#include <schemata/core/hash.h>
#include <schemata/core/identifier.h>
#include <schemata/core/value.h>
#include <schemata/sql/dialect.h>

#include "core/format.h"

namespace schemata {
namespace {

using detail::valid_utf8;

/// The history key's column type on the MySQL family.
///
/// Four bytes for every character the key used to hold, so a table made by an
/// earlier release converts without truncating anything it recorded.
constexpr std::string_view history_key_type = "VARBINARY(760)";

/// The `note` and `applied_by` columns' type on the MySQL family: 255
/// characters, so `max_migration_note_length` bytes always fit.
constexpr std::string_view history_note_type = "VARCHAR(255)";

/// What a run records beside each migration it starts.
struct Ledger {
    /// Whether the history table has room for it.
    bool notes = false;

    std::string_view applied_by;
};

/// Create the history table if it is not there.
///
/// Named columns rather than a blob: the point of this table is that a
/// person can read it when a deploy has gone wrong, without the library.
void create_history_table(driver::Connection& c) {
    const auto d = c.dialect();

    const auto table    = quote_identifier(migrations_table, d);
    const auto id       = quote_identifier("id", d);
    const auto applied  = quote_identifier("applied_at", d);
    const auto checksum = quote_identifier("checksum", d);
    const auto steps    = quote_identifier("steps", d);
    const auto complete = quote_identifier("complete", d);
    const auto note     = quote_identifier("note", d);
    const auto by       = quote_identifier("applied_by", d);

    if (is_mysql_family(d)) {
        // The id is binary so the server compares it as bytes, as the library
        // does. See `max_migration_id_length` for what a collated key did.
        c.execute(detail::format(
            "CREATE TABLE IF NOT EXISTS {} ("
            "{} {} NOT NULL, {} VARCHAR(32) NOT NULL, "
            "{} VARCHAR(32) NOT NULL, {} INT NOT NULL, {} TINYINT(1) NOT NULL, "
            "{} {} NULL, {} {} NULL, "
            "PRIMARY KEY ({})"
            ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
            table, id, history_key_type, applied, checksum, steps, complete, note,
            history_note_type, by, history_note_type, id));
        return;
    }

    c.execute(detail::format(
        "CREATE TABLE IF NOT EXISTS {} ("
        "{} TEXT NOT NULL PRIMARY KEY, {} TEXT NOT NULL, {} TEXT NOT NULL, "
        "{} INTEGER NOT NULL, {} INTEGER NOT NULL, {} TEXT, {} TEXT){}",
        table, id, applied, checksum, steps, complete, note, by,
        detail::sqlite_strict_suffix(c)));
}

/// Whether the history table has the `note` and `applied_by` columns.
///
/// A table made before rc.10 has neither until `add_history_notes()` has run
/// against it, and a MySQL-family user without ALTER may never get them.
[[nodiscard]] bool history_has_notes(driver::Connection& c) {
    auto stmt = c.prepare(
        is_mysql_family(c.dialect())
            ? "SELECT COUNT(*) FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() "
              "AND TABLE_NAME = ? AND COLUMN_NAME IN ('note', 'applied_by')"
            : "SELECT COUNT(*) FROM pragma_table_info(?) WHERE name IN ('note', 'applied_by')");
    stmt->bind(0, std::string_view{migrations_table});
    return stmt->step() && stmt->get_int64(0) == 2;
}

/// Give a history table made before rc.10 its `note` and `applied_by`.
///
/// Nullable, so every row already there reads as having neither. Refused
/// ALTER on the MySQL family is tolerated as `upgrade_history_key()` tolerates
/// it: the run records no notes, and the first user who may ALTER adds them.
/// \returns whether the columns are there now.
[[nodiscard]] bool add_history_notes(driver::Connection& c) {
    if (history_has_notes(c)) {
        return true;
    }
    const auto d     = c.dialect();
    const auto table = quote_identifier(migrations_table, d);
    const auto type  = is_mysql_family(d) ? std::string{history_note_type} + " NULL"
                                          : std::string{"TEXT"};
    try {
        for (const char* column : {"note", "applied_by"}) {
            bool present = false;
            {
                auto stmt = c.prepare(
                    is_mysql_family(d)
                        ? "SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = "
                          "DATABASE() AND TABLE_NAME = ? AND COLUMN_NAME = ?"
                        : "SELECT 1 FROM pragma_table_info(?) WHERE name = ?");
                stmt->bind(0, std::string_view{migrations_table});
                stmt->bind(1, std::string_view{column});
                present = stmt->step();
            }
            if (!present) {
                c.execute(detail::format("ALTER TABLE {} ADD COLUMN {} {}", table,
                                         quote_identifier(column, d), type));
            }
        }
    } catch (const database_error& e) {
        if (!is_mysql_family(d) || e.native_code() != 1142) {  // ER_TABLEACCESS_DENIED_ERROR
            throw;
        }
        return false;
    }
    return true;
}

/// Bring a history table made by an earlier release up to a bytewise key.
///
/// Earlier releases keyed it on `VARCHAR(190)`, which compares under the
/// database's collation. Converting in place keeps every row: the bytes of a
/// utf8mb4 value are what the binary column holds, and a key unique under a
/// collation is certainly unique as bytes. Asked first rather than altered
/// every time, so a table already converted costs one read.
void upgrade_history_key(driver::Connection& c) {
    const auto d = c.dialect();
    if (!is_mysql_family(d)) {
        return;  // TEXT on SQLite compares as bytes already
    }

    std::string type;
    {
        auto stmt = c.prepare("SELECT DATA_TYPE FROM information_schema.COLUMNS "
                              "WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = ? "
                              "AND COLUMN_NAME = 'id'");
        stmt->bind(0, std::string_view{migrations_table});
        if (!stmt->step()) {
            return;
        }
        type = stmt->get_string(0);
    }

    for (char& ch : type) {
        if (ch >= 'A' && ch <= 'Z') {
            ch = static_cast<char>(ch - 'A' + 'a');
        }
    }
    if (type == "varbinary") {
        return;
    }

    // Converting needs ALTER, and a user allowed only to CREATE and write does
    // not have it -- yet every earlier release ran that user's data
    // migrations, because CREATE TABLE IF NOT EXISTS is all the history table
    // ever asked of them. Refusing here would stop a deploy that worked the
    // day before the library was upgraded. So that user keeps the old key, and
    // with it the old key's one hazard, and the first run by a user who may
    // ALTER converts it.
    try {
        c.execute(detail::format("ALTER TABLE {} MODIFY {} {} NOT NULL",
                                 quote_identifier(migrations_table, d),
                                 quote_identifier("id", d), history_key_type));
    } catch (const database_error& e) {
        if (e.native_code() != 1142) {  // ER_TABLEACCESS_DENIED_ERROR, on both servers
            throw;
        }
    }
}

/// Lowercase the ASCII letters and nothing else.
///
/// Deliberately not std::tolower, which follows the host program's global C
/// locale -- something a library has no control over. Under tr_TR on glibc it
/// maps 'I' to a dotless i, so two migration ids that the server's collation
/// calls the same would stop folding together here.
[[nodiscard]] std::string lower(std::string_view text) {
    std::string out(text);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return out;
}

/// A migration as a message names it: its id, and where it came from when
/// the caller said.
[[nodiscard]] std::string label(const Migration& migration) {
    return migration.origin.empty()
               ? detail::format("'{}'", migration.id)
               : detail::format("'{}' (from {})", migration.id, migration.origin);
}

/// True when `sql` holds more than one statement.
///
/// Scans rather than parses: the only thing that matters is whether a
/// semicolon is reached outside a literal, an identifier or a comment, with
/// something other than whitespace after it. A trailing semicolon is one
/// statement.
///
/// Quoting covers both families at once, which is deliberate -- a string this
/// rejects is one the two engines would disagree about, and disagreeing is
/// the thing being prevented. `"` is a string on MySQL and an identifier on
/// SQLite; either way its contents are not statement boundaries.
///
/// A compound body is one statement however many semicolons it holds: a
/// trigger, procedure, function or event created with `BEGIN ... END`, and
/// MariaDB's `BEGIN NOT ATOMIC ... END`. Both engines take such a body whole,
/// and `split_script()` hands it over whole. Only a statement that starts
/// with CREATE or BEGIN NOT is read that way, so `BEGIN; INSERT ...` is still
/// two. Inside, an END closes the innermost CASE or BEGIN, and `END IF`,
/// `END LOOP`, `END WHILE` and `END REPEAT` close nothing counted here.
[[nodiscard]] bool holds_multiple_statements(std::string_view sql) {
    bool separated = false;

    // Where a compound body stands. The first two words decide whether one
    // can open at all.
    std::string first;
    std::string second;
    int         words  = 0;
    int         blocks = 0;  // open BEGINs
    int         cases  = 0;  // open CASEs inside them

    const auto is_word_char = [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
               c == '_' || c == '$' || static_cast<unsigned char>(c) >= 0x80;
    };
    // The word starting at `at`, uppercased, and where it stops.
    const auto word_at = [&](std::size_t at, std::size_t& stop) {
        stop = at;
        while (stop < sql.size() && is_word_char(sql[stop])) {
            ++stop;
        }
        std::string word(sql.substr(at, stop - at));
        for (char& c : word) {
            if (c >= 'a' && c <= 'z') {
                c = static_cast<char>(c - 'a' + 'A');
            }
        }
        return word;
    };

    for (std::size_t i = 0; i < sql.size(); ++i) {
        const char ch = sql[i];

        if (is_word_char(ch)) {
            if (separated) {
                return true;
            }
            std::size_t stop = i;
            const auto  word = word_at(i, stop);
            i                = stop - 1;

            if (words == 0) {
                first = word;
            } else if (words == 1) {
                second = word;
            }
            ++words;

            const bool compound = first == "CREATE" || (first == "BEGIN" && second == "NOT");
            if (compound && word == "BEGIN") {
                ++blocks;
            } else if (compound && word == "CASE" && blocks > 0) {
                ++cases;
            } else if (compound && word == "END" && blocks > 0) {
                // What it closes depends on the word after it: END IF and its
                // kin close nothing counted, END CASE the statement form of
                // CASE, and a bare END -- or one with a label -- the innermost
                // CASE expression or BEGIN.
                std::size_t next = stop;
                while (next < sql.size() && (sql[next] == ' ' || sql[next] == '\t' ||
                                             sql[next] == '\r' || sql[next] == '\n')) {
                    ++next;
                }
                std::size_t after_stop = next;
                const auto  after      = word_at(next, after_stop);
                if (after == "IF" || after == "LOOP" || after == "WHILE" || after == "REPEAT") {
                    i = after_stop - 1;
                } else if (after == "CASE") {
                    cases = cases > 0 ? cases - 1 : 0;
                    i     = after_stop - 1;
                } else if (cases > 0) {
                    --cases;
                } else {
                    --blocks;
                }
            }
            continue;
        }

        if (ch == '-' && i + 1 < sql.size() && sql[i + 1] == '-') {
            while (i < sql.size() && sql[i] != '\n') {
                ++i;
            }
            continue;
        }
        if (ch == '#') {  // MySQL's other line comment
            while (i < sql.size() && sql[i] != '\n') {
                ++i;
            }
            continue;
        }
        if (ch == '/' && i + 1 < sql.size() && sql[i + 1] == '*') {
            i += 2;
            while (i + 1 < sql.size() && !(sql[i] == '*' && sql[i + 1] == '/')) {
                ++i;
            }
            ++i;
            continue;
        }

        if (ch == '\'' || ch == '"' || ch == '`') {
            const char quote = ch;
            ++i;
            while (i < sql.size()) {
                // A backslash escape is MySQL's default and harmless to
                // honour on SQLite, where a backslash is an ordinary
                // character and the doubled-quote form is what gets used.
                if (sql[i] == '\\' && quote != '`' && i + 1 < sql.size()) {
                    i += 2;
                    continue;
                }
                if (sql[i] == quote) {
                    if (i + 1 < sql.size() && sql[i + 1] == quote) {
                        i += 2;
                        continue;
                    }
                    break;
                }
                ++i;
            }
            continue;
        }
        if (ch == '[') {  // SQLite's bracket-quoted identifier
            while (i < sql.size() && sql[i] != ']') {
                ++i;
            }
            continue;
        }

        if (ch == ';') {
            if (blocks == 0) {
                separated = true;
            }
            continue;
        }

        const bool blank = ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
        if (separated && !blank) {
            return true;
        }
    }

    return false;
}

[[nodiscard]] std::string now_utc() {
    return format_timestamp(std::chrono::time_point_cast<std::chrono::microseconds>(
        std::chrono::system_clock::now()));
}

/// The hash of a migration's statements, which is what every migration was
/// recorded under before `content_hash` and what one without it still is.
///
/// The id is hashed with the statements, so moving a body of SQL to a
/// different id reads as a different migration rather than as the same one
/// edited.
[[nodiscard]] std::string statements_checksum(std::string_view                id,
                                              const std::vector<std::string>& statements) {
    detail::Fnv1a hash;
    hash.add(id);
    for (const auto& statement : statements) {
        hash.add(statement);
    }
    return hash.hex();
}

/// The hash a migration's record carries while it is under way.
///
/// For a migration with a content hash, the hash of the statements it is
/// actually running, until it completes and takes its content hash. The
/// content hash says what the migration holds, not how its loader split it,
/// and a migration that stopped partway resumes by statement number: if the
/// split changed, resuming would start at the wrong statement. Its record
/// shows the difference, and the partial edit is refused as ever.
[[nodiscard]] std::string progress_checksum(const Migration& migration) {
    return migration.content_hash.empty()
               ? migration_checksum(migration)
               : statements_checksum(migration.id, migration.statements);
}

/// \param complete true only for a migration recorded as run without
///        running, which has no statement to record progress after.
void insert_record(driver::Connection& c, const Migration& migration, const Ledger& ledger,
                   bool complete = false) {
    const auto d = c.dialect();
    auto stmt = c.prepare(
        ledger.notes ? detail::format(
                           "INSERT INTO {} ({}, {}, {}, {}, {}, {}, {}) "
                           "VALUES (?, ?, ?, ?, ?, ?, ?)",
                           quote_identifier(migrations_table, d), quote_identifier("id", d),
                           quote_identifier("applied_at", d), quote_identifier("checksum", d),
                           quote_identifier("steps", d), quote_identifier("complete", d),
                           quote_identifier("note", d), quote_identifier("applied_by", d))
                     : detail::format(
                           "INSERT INTO {} ({}, {}, {}, {}, {}) VALUES (?, ?, ?, ?, ?)",
                           quote_identifier(migrations_table, d), quote_identifier("id", d),
                           quote_identifier("applied_at", d), quote_identifier("checksum", d),
                           quote_identifier("steps", d), quote_identifier("complete", d)));

    const auto timestamp = now_utc();
    const auto checksum  = complete ? migration_checksum(migration) : progress_checksum(migration);

    stmt->bind(0, std::string_view{migration.id});
    stmt->bind(1, std::string_view{timestamp});
    stmt->bind(2, std::string_view{checksum});
    stmt->bind(3, std::int64_t{0});
    stmt->bind(4, complete ? std::int64_t{1} : std::int64_t{0});
    if (ledger.notes) {
        // Empty is NULL: nothing was said, which is not the same as saying "".
        const auto text = [&](int at, std::string_view value) {
            if (value.empty()) {
                stmt->bind_null(at);
            } else {
                stmt->bind(at, value);
            }
        };
        text(5, migration.note);
        text(6, ledger.applied_by);
    }
    (void)stmt->step();
}

void record_progress(driver::Connection& c, const Migration& migration, std::size_t steps,
                     bool complete) {
    const std::string& id = migration.id;
    const auto d = c.dialect();
    auto stmt = c.prepare(detail::format("UPDATE {} SET {} = ?, {} = ? WHERE {} = ?",
                                         quote_identifier(migrations_table, d),
                                         quote_identifier("steps", d),
                                         quote_identifier("complete", d),
                                         quote_identifier("id", d)));
    stmt->bind(0, static_cast<std::int64_t>(steps));
    stmt->bind(1, complete ? std::int64_t{1} : std::int64_t{0});
    stmt->bind(2, std::string_view{id});
    (void)stmt->step();

    // Every call here changes a value, so nothing matched means the row is
    // not there -- someone truncated the history table underneath a running
    // migration. Carrying on would apply statements nothing is recording.
    if (c.affected_rows() == 0) {
        throw schema_error(detail::format(
            "schemata: the history row for migration {} vanished while it was "
            "running; something else is writing to {}",
            label(migration), migrations_table));
    }
}

/// Point the record at what the migration says now, keeping its progress.
///
/// For a migration that has already finished. Only reached with
/// `allow_changed` or a listed `accept_changed` id, which is the caller saying
/// the edit is deliberate --
/// a finished migration is not going to run again, so the only thing left to
/// do about the edit is stop reporting it. Progress stays as it is because it
/// is already complete and correct.
void record_checksum(driver::Connection& c, const std::string& id,
                     const std::string& checksum) {
    const auto d = c.dialect();
    auto stmt = c.prepare(detail::format("UPDATE {} SET {} = ? WHERE {} = ?",
                                         quote_identifier(migrations_table, d),
                                         quote_identifier("checksum", d),
                                         quote_identifier("id", d)));
    stmt->bind(0, std::string_view{checksum});
    stmt->bind(1, std::string_view{id});
    (void)stmt->step();
}

/// Point the record at what the migration says now, and forget its progress.
///
/// Only reached with `allow_changed`, which is the caller saying the edit is
/// deliberate. Leaving the old hash would report the migration as changed
/// forever afterwards.
///
/// Resetting `steps` in the same statement is the part that matters. The
/// recorded count measured statements of a version that no longer exists, so
/// as resume progress against the new list it is meaningless -- and once the
/// checksum matches again, a later run would honour it and skip that many
/// statements that have never run, then mark the migration complete. A
/// backfill lost that way leaves no trace at all: the history reads clean and
/// nothing is pending.
void record_restart(driver::Connection& c, const std::string& id,
                    const std::string& checksum) {
    const auto d = c.dialect();
    auto stmt = c.prepare(detail::format("UPDATE {} SET {} = ?, {} = 0, {} = 0 WHERE {} = ?",
                                         quote_identifier(migrations_table, d),
                                         quote_identifier("checksum", d),
                                         quote_identifier("steps", d),
                                         quote_identifier("complete", d),
                                         quote_identifier("id", d)));
    stmt->bind(0, std::string_view{checksum});
    stmt->bind(1, std::string_view{id});
    (void)stmt->step();
}

/// Mark a migration that already has a row as run without running, in one
/// statement: a process killed partway must not leave it recorded as begun
/// with no progress, which the next run would take for a migration to run.
void record_inert(driver::Connection& c, const Migration& migration) {
    const auto d = c.dialect();
    auto stmt = c.prepare(detail::format("UPDATE {} SET {} = ?, {} = 0, {} = 1 WHERE {} = ?",
                                         quote_identifier(migrations_table, d),
                                         quote_identifier("checksum", d),
                                         quote_identifier("steps", d),
                                         quote_identifier("complete", d),
                                         quote_identifier("id", d)));
    stmt->bind(0, std::string_view{migration_checksum(migration)});
    stmt->bind(1, std::string_view{migration.id});
    (void)stmt->step();
}

/// Those that have not completely run, in the order they would run in.
///
/// A migration that died partway is pending: it still has statements left.
///
/// With a phase, only that pass's: its own and those of `any`. The phase
/// `any` is no one pass, and asks for all of them, as no phase does.
[[nodiscard]] std::vector<const Migration*> pending_from(
    const std::vector<Migration>&                  migrations,
    const std::map<std::string, AppliedMigration>& records,
    std::optional<MigrationPhase>                  phase = std::nullopt) {
    std::vector<const Migration*> pending;
    for (const auto& migration : migrations) {
        const auto record = records.find(migration.id);
        if (record != records.end() && record->second.complete) {
            continue;
        }
        if (phase && *phase != MigrationPhase::any && migration.phase != MigrationPhase::any &&
            migration.phase != *phase) {
            continue;
        }
        pending.push_back(&migration);
    }

    std::sort(pending.begin(), pending.end(),
              [](const Migration* a, const Migration* b) { return a->id < b->id; });
    return pending;
}

/// Whether the history table is there.
///
/// Asked outright rather than inferred from a failed SELECT. Treating every
/// database fault as "nothing has ever run" turns a dropped connection or a
/// missing SELECT grant into a report that the database is empty -- and then
/// `migrate()` tries to apply the whole history again from scratch.
[[nodiscard]] bool history_table_exists(driver::Connection& c) {
    const auto d = c.dialect();
    auto stmt = c.prepare(
        is_mysql_family(d)
            ? "SELECT 1 FROM information_schema.TABLES "
              "WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = ?"
            : "SELECT 1 FROM sqlite_master WHERE type = 'table' AND name = ?");
    stmt->bind(0, std::string_view{migrations_table});
    return stmt->step();
}

/// What the database says about each migration, by id.
[[nodiscard]] std::map<std::string, AppliedMigration> history(driver::Connection& c) {
    std::map<std::string, AppliedMigration> records;
    for (auto& record : applied_migrations(c)) {
        records.emplace(record.id, std::move(record));
    }
    return records;
}

/// Refuse a statement string holding more than one statement.
void refuse_joined_statements(const Migration& migration) {
    for (const auto& statement : migration.statements) {
        if (holds_multiple_statements(statement)) {
            throw migration_history_error(
                detail::format("schemata: a statement of migration {} holds more than one "
                               "statement. SQLite would run them all and the MySQL family "
                               "would reject the string outright; split them into separate "
                               "entries so both engines do the same thing and the recorded "
                               "step count means what it says.",
                               label(migration)),
                MigrationRefusal::malformed, migration.id);
        }
    }
}

/// Migrations whose statements a loader produced, by id.
using Loaded = std::map<std::string, Migration>;

/// The migration with its statements, loading them the first time.
const Migration& with_statements(const Migration& migration, Loaded& loaded) {
    if (!migration.load_statements) {
        return migration;
    }
    if (const auto it = loaded.find(migration.id); it != loaded.end()) {
        return it->second;
    }
    Migration copy       = migration;
    copy.statements      = migration.load_statements();
    copy.load_statements = nullptr;
    refuse_joined_statements(copy);
    return loaded.emplace(migration.id, std::move(copy)).first->second;
}

/// Move records made under a migration's statements' hash to its content hash.
///
/// A migration that gains a `content_hash` would otherwise read as edited on
/// the first run after, since what was recorded is the hash of its
/// statements. Where those statements still hash to the record, the record
/// was of this content, and it takes the new hash. Anything else is left for
/// `guard_list` to refuse.
///
/// A migration that stopped partway keeps its statements' hash in the
/// database until it completes -- see `progress_checksum` -- and is matched
/// the same way, so it resumes where it stopped only when its statements are
/// still the ones it stopped in.
///
/// Changes only what it was handed. \returns the finished migrations whose
/// records are to take their content hash, written once the list has passed
/// `guard_list`: a run it refuses changes nothing.
[[nodiscard]] std::vector<const Migration*> move_to_content_hashes(
    const std::vector<Migration>& migrations, std::map<std::string, AppliedMigration>& records,
    Loaded& loaded) {
    std::vector<const Migration*> finished;
    for (const auto& migration : migrations) {
        // A loader beside statements, or without a hash, is guard_list's to
        // refuse; it is not called here first.
        if (migration.content_hash.empty() ||
            (migration.load_statements && !migration.statements.empty())) {
            continue;
        }
        const auto record = records.find(migration.id);
        if (record == records.end()) {
            continue;
        }
        const auto content = migration_checksum(migration);
        if (record->second.checksum == content) {
            continue;
        }
        const auto& full = with_statements(migration, loaded);
        if (statements_checksum(migration.id, full.statements) != record->second.checksum) {
            continue;
        }
        if (record->second.complete) {
            finished.push_back(&migration);
        }
        record->second.checksum = content;
    }
    return finished;
}

/// The history rows nothing given names: those whose id is neither a
/// migration's nor one of `known_ids`, in id order.
///
/// Byte for byte, as the history is keyed -- see `MigrateOptions::known_ids`.
/// What `missing_migrations()` returns and `refuse_missing` refuses, so the
/// two cannot come to disagree.
[[nodiscard]] std::vector<const AppliedMigration*> missing_from(
    const std::vector<Migration>&                  migrations,
    const std::vector<std::string>&                known_ids,
    const std::map<std::string, AppliedMigration>& records) {
    std::vector<const AppliedMigration*> missing;
    if (records.empty()) {
        return missing;
    }
    std::set<std::string_view> named;
    for (const auto& migration : migrations) {
        named.insert(migration.id);
    }
    named.insert(known_ids.begin(), known_ids.end());
    for (const auto& [id, record] : records) {
        if (!named.contains(id)) {
            missing.push_back(&record);
        }
    }
    return missing;
}

/// Refuse a history holding a migration nothing given names, for
/// `MigrateOptions::refuse_missing`.
///
/// The lowest is the one named: the first a person would look for, and the
/// same one however many follow it.
void refuse_missing_migrations(const std::vector<Migration>&                  migrations,
                               const std::map<std::string, AppliedMigration>& records,
                               const MigrateOptions&                          options) {
    const auto missing = missing_from(migrations, options.known_ids, records);
    if (missing.empty()) {
        return;
    }
    const AppliedMigration& first = *missing.front();

    // With nothing to resume it, an unfinished one stays unfinished for good,
    // which is worse than the file being gone and worth its own sentence.
    const auto unfinished =
        first.complete
            ? std::string{}
            : detail::format(" It stopped after {} statement(s) and never finished: with no "
                             "migration to resume it, what it had left will never run.",
                             first.steps);

    // A known id in another case is the likeliest way to get here while
    // believing the id was vouched for. None is the id itself, or it would
    // have named it.
    std::string twin;
    for (const auto& known : options.known_ids) {
        if (lower(known) == lower(first.id)) {
            twin = detail::format(
                " MigrateOptions::known_ids holds '{}', which differs from it "
                "only in case and does not name it: ids are compared byte for "
                "byte, as the history table keys them.",
                known);
            break;
        }
    }

    const auto more =
        missing.size() == 1
            ? std::string{}
            : detail::format(" {} more recorded migration(s) are named by nothing either; "
                             "missing_migrations() lists them all.",
                             missing.size() - 1);

    throw migration_history_error(
        detail::format(
            "schemata: the database has recorded migration '{}' (first run {}), but "
            "no migration given has that id and MigrateOptions::known_ids does not "
            "name it.{}{}{} That is almost always a migration file deleted or renamed "
            "after it ran -- the database holds what it did, and one built from the "
            "migrations given now would not -- or a database that a newer build has "
            "already migrated. Put the migration back as it was. If a baseline "
            "replaced it, keep its file beside the baseline, or pass its id in "
            "MigrateOptions::known_ids.",
            first.id, first.applied_at, unfinished, twin, more),
        MigrationRefusal::missing, first.id);
}

/// Refuse a list that cannot be applied, before anything is applied.
///
/// Checked up front rather than as each migration comes round, so a run
/// either goes all the way or changes nothing -- a list that would stop
/// halfway through on a duplicate id is worse than one that never starts.
void guard_list(const std::vector<Migration>& migrations,
                const std::map<std::string, AppliedMigration>& records,
                const MigrateOptions& options) {
    // Folded, though the history key compares bytes on every engine now. Two
    // ids that differ only in case are one migration mistyped or renamed far
    // more often than two migrations, they sort in an order nobody reading
    // the list expects, and a history table an earlier release made still
    // compares them under a collation until migrate() next converts it. So
    // the pair is refused as a portability rule rather than left to chance.
    std::map<std::string, const Migration*> seen;
    for (const auto& migration : migrations) {
        if (migration.id.empty()) {
            throw migration_history_error(
                detail::format("schemata: a migration{} has no id; the id is how the database "
                               "records that it has run",
                               migration.origin.empty()
                                ? std::string{}
                                : detail::format(" (from {})", migration.origin)),
                MigrationRefusal::malformed, {});
        }
        if (migration.id.size() > max_migration_id_length) {
            throw migration_history_error(
                detail::format(
                    "schemata: migration {} has an id of {} characters; the history "
                    "table records at most {}. SQLite would take it and the MySQL "
                    "family would refuse it partway through the run.",
                    label(migration), migration.id.size(), max_migration_id_length),
                MigrationRefusal::malformed, migration.id);
        }

        if (migration.load_statements && migration.content_hash.empty()) {
            throw migration_history_error(
                detail::format(
                    "schemata: migration {} loads its statements but has no "
                    "content_hash. Without one the only way to check it against what "
                    "ran is to load it every time, which is what a loader is for "
                    "avoiding.",
                    label(migration)),
                MigrationRefusal::malformed, migration.id);
        }
        if (migration.load_statements && !migration.statements.empty()) {
            throw migration_history_error(
                detail::format("schemata: migration {} has both statements and a loader for "
                               "them; give it one or the other",
                               label(migration)),
                MigrationRefusal::malformed, migration.id);
        }
        if (!valid_utf8(migration.note)) {
            throw migration_history_error(
                detail::format(
                    "schemata: migration {} has a note that is not UTF-8; the history "
                    "table stores text",
                    label(migration)),
                MigrationRefusal::malformed, migration.id);
        }
        if (migration.note.size() > max_migration_note_length) {
            throw migration_history_error(
                detail::format(
                    "schemata: migration {} has a note of {} bytes; the history table "
                    "records at most {}",
                    label(migration), migration.note.size(), max_migration_note_length),
                MigrationRefusal::malformed, migration.id);
        }

        const auto folded  = lower(migration.id);
        const auto claimed = seen.emplace(folded, &migration);
        if (!claimed.second) {
            const Migration& other = *claimed.first->second;
            if (other.id == migration.id) {
                throw migration_history_error(
                    detail::format("schemata: migrations {} and {} share an id; ids are what "
                                   "the history table is keyed on, so they have to be unique",
                                   label(other), label(migration)),
                    MigrationRefusal::duplicate, migration.id);
            }
            throw migration_history_error(
                detail::format(
                    "schemata: migrations {} and {} differ only in case. Ids that "
                    "close are one migration mistyped far more often than two, and a "
                    "history table made by an earlier release compares them as one "
                    "row; give them ids that differ in more than case.",
                    label(other), label(migration)),
                MigrationRefusal::duplicate, migration.id);
        }

        refuse_joined_statements(migration);
    }

    // A migration with no history row whose id is a recorded one in another
    // case. Looked up byte for byte, it read as never run: SQLite ran it a
    // second time -- only a CREATE TABLE that already existed stopped it, and
    // a data migration would have gone through twice -- and the MySQL family
    // failed on a raw duplicate key. It is almost always the recorded one
    // renamed in source, and running it again is never what that means.
    // Checked on every engine, and before the out-of-order rule, which would
    // otherwise report it as something else or not at all.
    {
        std::map<std::string, std::string> recorded;
        for (const auto& [id, record] : records) {
            recorded.emplace(lower(id), id);
        }
        for (const auto& migration : migrations) {
            if (records.contains(migration.id)) {
                continue;
            }
            const auto twin = recorded.find(lower(migration.id));
            if (twin == recorded.end()) {
                continue;
            }
            throw migration_history_error(
                detail::format(
                    "schemata: migration {} has never run, but '{}' has, and the two "
                    "ids differ only in case. That is almost always the migration "
                    "that ran, renamed since -- running it would apply it a second "
                    "time. Put the id back to '{}'.",
                    label(migration), twin->second, twin->second),
                MigrationRefusal::case_twin, migration.id);
        }
    }

    // A recorded migration nothing names, where the caller asked for that to
    // be refused. After the case twin, which is the same finding said more
    // exactly -- the recorded id is in the list, respelled -- and before the
    // order rule, which would report a file renamed to a lower number as a
    // new migration out of order and never say the old one had gone.
    if (options.refuse_missing) {
        refuse_missing_migrations(migrations, records, options);
    }

    // A new migration that sorts before one already applied would run against
    // a database the later one has already changed, leaving a state a fresh
    // build never produces.
    //
    // Within a phase, since a new database runs every before_schema migration,
    // then the schema, then every after_schema one: a seed may sort before a
    // reshape that has run. A recorded migration the list does not include is
    // of no phase anyone can say, and counts for all of them.
    if (!options.allow_out_of_order) {
        std::map<std::string, MigrationPhase> phase_of;
        for (const auto& migration : migrations) {
            phase_of.emplace(migration.id, migration.phase);
        }
        const auto same_pass = [](MigrationPhase a, MigrationPhase b) {
            return a == b || a == MigrationPhase::any || b == MigrationPhase::any;
        };
        for (const auto& migration : migrations) {
            std::string highest;
            for (const auto& [id, record] : records) {
                if (!record.complete || id <= highest) {
                    continue;
                }
                const auto listed = phase_of.find(id);
                if (listed == phase_of.end() || same_pass(listed->second, migration.phase)) {
                    highest = id;
                }
            }
            if (highest.empty() || migration.id >= highest) {
                continue;
            }
            if (records.find(migration.id) != records.end()) {
                continue;  // already known to the database, wherever it sorts
            }
            throw migration_history_error(
                detail::format(
                    "schemata: migration {} has never run but sorts before '{}', "
                    "which has. Applying it now would build a state a fresh database "
                    "would never reach -- the usual cause is two branches adding "
                    "migrations at once. Renumber it to sort last, or set "
                    "MigrateOptions::allow_out_of_order if the order genuinely does "
                    "not matter.",
                    label(migration), highest),
                MigrationRefusal::out_of_order, migration.id);
        }
    }

    // Each id the caller accepts is checked on its own, so a typo or a stale
    // entry is refused rather than quietly accepting nothing -- and the
    // checks run whether or not allow_changed is also set.
    const std::set<std::string> accepted(options.accept_changed.begin(),
                                         options.accept_changed.end());
    for (const auto& id : accepted) {
        const auto listed = std::find_if(migrations.begin(), migrations.end(),
                                         [&](const Migration& m) { return m.id == id; });
        if (listed == migrations.end()) {
            throw migration_history_error(
                detail::format("schemata: MigrateOptions::accept_changed names '{}', which is "
                               "not in the migration list. Check the id for a typo, or drop "
                               "the entry.",
                               id),
                MigrationRefusal::malformed, id);
        }
        const auto record = records.find(id);
        if (record == records.end()) {
            throw migration_history_error(
                detail::format("schemata: MigrateOptions::accept_changed names {}, which has "
                               "never run, so there is no recorded content to accept a change "
                               "from.",
                               label(*listed)),
                MigrationRefusal::malformed, id);
        }
        const auto checksum = migration_checksum(*listed);
        if (record->second.checksum == checksum) {
            throw migration_history_error(
                detail::format("schemata: MigrateOptions::accept_changed names {}, which has "
                               "not changed since it ran. Check the id for a typo, or drop the "
                               "entry (a call that already accepted it leaves it unchanged).",
                               label(*listed)),
                MigrationRefusal::malformed, id);
        }
        if (!record->second.complete && !options.allow_changed && record->second.steps == 0) {
            // Stopped before any statement was recorded: there is no progress
            // to contradict, and the migration restarts as its new version
            // with or without being listed (see the guard below). Not a
            // partial one, so it is not called that.
            throw migration_history_error(
                detail::format(
                    "schemata: MigrateOptions::accept_changed names {}, which has not finished "
                    "and has no recorded progress. It will run as its new version without being "
                    "accepted; accepting applies only to a finished migration.",
                    label(*listed)),
                MigrationRefusal::malformed, id);
        }
        if (!record->second.complete && !options.allow_changed) {
            throw migration_history_error(
                detail::format(
                    "schemata: MigrateOptions::accept_changed names {}, which has not finished "
                    "(it stopped after {} statement(s)) and has been edited since. Accepting "
                    "applies only to a finished migration; restarting a partial one from its "
                    "first statement is MigrateOptions::allow_changed's decision.",
                    label(*listed), record->second.steps),
                MigrationRefusal::partial, id, record->second.checksum, checksum);
        }
    }

    if (options.allow_changed) {
        return;
    }

    for (const auto& migration : migrations) {
        const auto record = records.find(migration.id);
        if (record == records.end()) {
            continue;  // never ran
        }
        const auto checksum = migration_checksum(migration);
        if (record->second.checksum == checksum) {
            continue;
        }

        if (record->second.complete) {
            if (accepted.count(migration.id) != 0) {
                continue;  // accepted by name; migrate_locked re-records it
            }
            // A migration with a content hash is checked by that hash alone:
            // its statements were never looked at, so saying they changed
            // would send whoever reads it to compare the wrong thing.
            const auto what =
                migration.content_hash.empty()
                    ? std::string{"its statements have changed since"}
                    : detail::format(
                          "its content has changed since (content_hash is now '{}')",
                          migration.content_hash);
            throw migration_history_error(
                detail::format(
                    "schemata: migration {} has already run, but {} ({} recorded, {} "
                    "now). The database holds what it used to say and nothing will "
                    "ever apply the difference: write a new migration, or set "
                    "MigrateOptions::allow_changed if the edit genuinely changes "
                    "nothing.",
                    label(migration), what, record->second.checksum, checksum),
                MigrationRefusal::changed, migration.id, record->second.checksum, checksum);
        }

        // Stopped before any statement was recorded: a data-only migration
        // whose transaction rolled back, or one whose first statement failed.
        // There is no progress for the edit to contradict, so it restarts as
        // the new version -- which is also what SQLite does, where the failed
        // run left no record at all.
        if (record->second.steps == 0) {
            continue;
        }

        // Partly applied, and edited since. Resuming would start at a
        // statement index counted against a version that no longer exists,
        // so the index means nothing and skipping that many statements would
        // be a guess.
        throw migration_history_error(
            detail::format(
                "schemata: migration {} stopped after {} statement(s) and has been "
                "edited since. Statement {} of the version the database got through "
                "is not necessarily statement {} of this one. Put the statements back "
                "and let it finish, or set MigrateOptions::allow_changed to run it "
                "again from the start.",
                label(migration), record->second.steps, record->second.steps,
                record->second.steps),
            MigrationRefusal::partial, migration.id, record->second.checksum, checksum);
    }
}

/// Whether every statement of a migration only reads or writes rows.
///
/// Such a migration can run inside one transaction on the MySQL family, where
/// one holding DDL cannot: nothing in a data statement commits implicitly.
/// Classified by leading keyword, the same way the driver decides what a
/// failed statement did to its transaction. Anything else -- DDL, a CALL, a
/// SET, a SAVEPOINT, a word nobody here knows -- keeps the migration on the
/// per-statement path, which is always safe and only less atomic.
///
/// A statement holding an executable comment is not counted as data, whatever
/// it starts with. `/*!NNNNN ... */` and `/*M! ... */` are code on one server
/// and a comment on another, so the keyword the classifier reads through one
/// may not be the statement the server runs.
[[nodiscard]] bool only_touches_rows(const Migration& migration) {
    return !migration.statements.empty() &&
           std::all_of(migration.statements.begin(), migration.statements.end(),
                       [](const std::string& statement) {
                           return statement.find("/*!") == std::string::npos &&
                                  statement.find("/*M!") == std::string::npos &&
                                  driver::statement_kind(statement) ==
                                      driver::StatementKind::rows;
                       });
}

/// Run the statements and record completion inside one transaction.
///
/// For a data-only migration on the MySQL family. The progress row is written
/// in the same transaction as the rows, so a seed that fails at statement 150
/// leaves neither 149 rows nor a record claiming them, and a process killed
/// before COMMIT leaves both undone together -- the window the per-statement
/// path cannot close is not there.
std::size_t apply_atomically(driver::Connection& c, const Migration& migration,
                             std::size_t from) {
    c.begin();
    try {
        for (std::size_t i = from; i < migration.statements.size(); ++i) {
            c.execute(migration.statements[i]);
        }
        record_progress(c, migration, migration.statements.size(), true);
        c.commit();
    } catch (...) {
        try {
            c.rollback();
        } catch (...) {
            // The original failure is the one worth reporting.
        }
        throw;
    }
    return migration.statements.size() - from;
}

/// Run one migration's remaining statements.
///
/// \param from the statement to start at, which is how a migration that died
///        partway on the MySQL family picks up where it stopped.
std::size_t apply_one(driver::Connection& c, const Migration& migration, std::size_t from) {
    if (from >= migration.statements.size()) {
        // Nothing left to run: either the migration has no statements at all,
        // or an edit made it shorter than the progress already recorded
        // against it. Recording completion here is what stops the second case
        // from staying pending forever while every run reports it as applied.
        record_progress(c, migration, migration.statements.size(), true);
        return 0;
    }

    std::size_t ran = 0;

    if (!is_mysql_family(c.dialect())) {
        // The whole run is already inside one transaction on SQLite, so there
        // is no progress worth recording along the way: either all of it
        // commits or none of it does.
        for (std::size_t i = from; i < migration.statements.size(); ++i) {
            c.execute(migration.statements[i]);
            ++ran;
        }
        record_progress(c, migration, migration.statements.size(), true);
        return ran;
    }

    if (only_touches_rows(migration)) {
        return apply_atomically(c, migration, from);
    }

    // DDL on the MySQL family commits as it goes, so a transaction here would
    // be a lie. Progress is recorded after every statement instead, and a
    // migration that fails resumes from the statement after the last one
    // recorded.
    for (std::size_t i = from; i < migration.statements.size(); ++i) {
        c.execute(migration.statements[i]);
        ++ran;
        record_progress(c, migration, i + 1, i + 1 == migration.statements.size());
    }
    return ran;
}


} // namespace

// ---------------------------------------------------------------------------

std::string migration_checksum(const Migration& migration) {
    if (!migration.content_hash.empty()) {
        // Prefixed, so a content hash and a list of statements do not hash
        // alike by accident.
        detail::Fnv1a hash;
        hash.add("content:");
        hash.add(migration.id);
        hash.add(migration.content_hash);
        return hash.hex();
    }
    return statements_checksum(migration.id, migration.statements);
}

std::vector<AppliedMigration> applied_migrations(driver::Connection& c, std::string_view schema) {
    const detail::TargetSchema target(c, schema);
    std::vector<AppliedMigration> records;

    // No history table means nothing has ever run, which is a state rather
    // than a fault. Everything else -- a dropped connection, a missing grant,
    // a history table someone has altered -- is a real failure and is left to
    // propagate. Reporting those as an empty history would have `migrate()`
    // decide the database is fresh and start applying from the beginning.
    if (!history_table_exists(c)) {
        return records;
    }

    const auto d     = c.dialect();
    const bool notes = history_has_notes(c);
    auto stmt = c.prepare(detail::format(
        "SELECT {}, {}, {}, {}, {}{} FROM {}", quote_identifier("id", d),
        quote_identifier("applied_at", d), quote_identifier("checksum", d),
        quote_identifier("steps", d), quote_identifier("complete", d),
        notes ? detail::format(", {}, {}", quote_identifier("note", d),
                               quote_identifier("applied_by", d))
              : std::string{},
        quote_identifier(migrations_table, d)));

    while (stmt->step()) {
        AppliedMigration record;
        record.id         = stmt->get_string(0);
        record.applied_at = stmt->get_string(1);
        record.checksum   = stmt->get_string(2);
        record.steps      = static_cast<std::size_t>(stmt->get_int64(3));
        record.complete   = stmt->get_int64(4) != 0;
        if (notes) {
            record.note       = stmt->is_null(5) ? std::string{} : stmt->get_string(5);
            record.applied_by = stmt->is_null(6) ? std::string{} : stmt->get_string(6);
        }
        records.push_back(std::move(record));
    }

    // Ordered here rather than by the engine. `ORDER BY id` sorts under the
    // column's collation, which is not byte order -- on MySQL 8 an underscore
    // sorts differently from the way `pending_from` compares the same ids --
    // so the two would disagree about what "in order" means.
    std::sort(records.begin(), records.end(),
              [](const AppliedMigration& a, const AppliedMigration& b) {
                  return a.id < b.id;
              });

    return records;
}

std::vector<std::string> pending_migrations(driver::Connection&           c,
                                            const std::vector<Migration>& migrations,
                                            std::string_view              schema) {
    const detail::TargetSchema target(c, schema);
    std::vector<std::string> ids;
    for (const Migration* migration : pending_from(migrations, history(c))) {
        ids.push_back(migration->id);
    }
    return ids;
}

std::vector<AppliedMigration> missing_migrations(driver::Connection&             c,
                                                 const std::vector<Migration>&   migrations,
                                                 const std::vector<std::string>& known_ids,
                                                 std::string_view                schema) {
    const detail::TargetSchema target(c, schema);
    const auto                 records = history(c);
    std::vector<AppliedMigration> missing;
    for (const AppliedMigration* record : missing_from(migrations, known_ids, records)) {
        missing.push_back(*record);
    }
    return missing;
}

namespace {

/// Whether the schema holds no table or view but Schemata's own.
///
/// What decides that a `before_schema` migration has nothing to carry. Views
/// count, so a schema holding only views is not taken for a new one. A
/// session's temporary tables do not: MariaDB 11.2 and later list them in
/// information_schema, and one made by the caller says nothing about the
/// schema. On SQLite an unqualified sqlite_master is `main`'s alone.
[[nodiscard]] bool database_is_new(driver::Connection& c) {
    auto stmt = c.prepare(
        is_mysql_family(c.dialect())
            ? "SELECT COUNT(*) FROM information_schema.TABLES "
              "WHERE TABLE_SCHEMA = DATABASE() AND LEFT(TABLE_NAME, 11) <> '__schemata_' "
              "AND TABLE_TYPE <> 'TEMPORARY'"
            : "SELECT COUNT(*) FROM sqlite_master WHERE type IN ('table', 'view') "
              "AND substr(name, 1, 7) <> 'sqlite_' AND substr(name, 1, 11) <> '__schemata_'");
    return stmt->step() && stmt->get_int64(0) == 0;
}

} // namespace

/// Everything `migrate()` does once it holds the lock.
///
/// Split out so the lock and the transaction have one place to be taken and
/// one place to be let go, whichever way this returns.
MigrateResult migrate_locked(driver::Connection& c, const std::vector<Migration>& migrations,
                             const MigrateOptions& options) {
    MigrateResult result;

    // Asked before anything this call creates -- the history table among it.
    // Asked again before a before_schema migration once an earlier one in this
    // call has run statements: a list that builds the old shape itself, then
    // reshapes it, has rows to carry by the time the reshape comes round, and
    // recording the reshape as inert there would leave the schema to drop the
    // old column and fill the new one with nothing. Once not new, never new.
    bool fresh = database_is_new(c);

    create_history_table(c);
    upgrade_history_key(c);
    const Ledger ledger{add_history_notes(c), options.applied_by};

    // Read after the lock is held, never before. History read outside the
    // lock is a description of what some other process was partway through
    // changing.
    auto       records = history(c);
    Loaded     loaded;
    const auto moved = move_to_content_hashes(migrations, records, loaded);
    guard_list(migrations, records, options);

    // Every pending loader runs before any migration does, so statements it
    // returns that break the rules stop the run while it has changed nothing.
    // Not one that would be recorded inert: it will not run, unless the list
    // builds the old shape first, and then it is loaded when it comes round.
    const auto pending = pending_from(migrations, records, options.phase);
    for (const Migration* migration : pending) {
        if (!(fresh && migration->phase == MigrationPhase::before_schema)) {
            (void)with_statements(*migration, loaded);
        }
    }
    for (const Migration* migration : moved) {
        record_checksum(c, migration->id, migration_checksum(*migration));
    }

    if (options.allow_changed || !options.accept_changed.empty()) {
        // A migration that has already finished is not going to run again, so
        // the only thing left to do about a deliberate edit is stop reporting
        // it. Without this the next run would refuse all over again. With
        // accept_changed alone, only the named ones (guard_list refused any
        // other changed one).
        const std::set<std::string> accepted(options.accept_changed.begin(),
                                             options.accept_changed.end());
        for (const auto& migration : migrations) {
            const auto record = records.find(migration.id);
            if (record == records.end() || !record->second.complete) {
                continue;
            }
            if (!options.allow_changed && accepted.count(migration.id) == 0) {
                continue;
            }
            const auto checksum = migration_checksum(migration);
            if (record->second.checksum != checksum) {
                record_checksum(c, migration.id, checksum);
            }
        }
    }

    for (const Migration* listed : pending) {
        const auto  record = records.find(listed->id);
        std::size_t from   = 0;

        if (fresh && listed->phase == MigrationPhase::before_schema && result.statements > 0) {
            fresh = database_is_new(c);
        }
        if (fresh && listed->phase == MigrationPhase::before_schema) {
            // Nothing to carry: recorded as run, with no statement run.
            if (record == records.end()) {
                insert_record(c, *listed, ledger, true);
            } else {
                record_inert(c, *listed);
            }
            result.inert.push_back(listed->id);
            continue;
        }

        const Migration* migration = &with_statements(*listed, loaded);

        if (record == records.end()) {
            insert_record(c, *migration, ledger);
        } else {
            const auto checksum = migration_checksum(*migration);
            if (record->second.checksum == checksum) {
                // Resuming exactly where it stopped.
                from = std::min(record->second.steps, migration->statements.size());
            } else {
                // Reachable with allow_changed, or for a migration that
                // stopped before recording any statement, which guard_list
                // lets through without it. The recorded progress counts statements of
                // a version that no longer exists, so the record is put back
                // to nothing and the migration starts again from its first
                // statement. Resetting the progress is the load-bearing half:
                // leaving it would have the next run -- whose checksum now
                // matches -- honour it as resume progress and skip that many
                // statements of the new version that have never run.
                record_restart(c, migration->id, progress_checksum(*migration));
            }
        }

        result.statements += apply_one(c, *migration, from);
        if (!migration->content_hash.empty()) {
            // Finished: from here on it is checked by what it holds.
            record_checksum(c, migration->id, migration_checksum(*migration));
        }
        result.applied.push_back(migration->id);
    }

    return result;
}

/// The same refusal `ensure_schema()` makes, for the same reason.
///
/// A migration is a sequence of statements, most of them DDL, and
/// `migrate()` records progress per statement precisely because the MySQL family
/// commits DDL implicitly. Run inside a caller's transaction, that implicit
/// commit ends their transaction partway through and nothing afterwards can
/// tell.
void refuse_inside_a_transaction(const driver::Connection& connection) {
    if (!connection.in_transaction()) {
        return;
    }
    throw migration_error(
        "schemata: migrate() cannot run inside a transaction you opened. On MySQL and "
        "MariaDB DDL commits implicitly, so the first migration statement would end your "
        "transaction without saying so and a later rollback would silently do nothing. "
        "Finish the transaction first, then migrate.");
}

MigrateResult migrate(driver::Connection& c, const std::vector<Migration>& migrations,
                      const MigrateOptions& options) {
    refuse_inside_a_transaction(c);
    if (!valid_utf8(options.applied_by)) {
        throw schema_error(
            "schemata: MigrateOptions::applied_by is not UTF-8; the history table stores text");
    }
    if (options.applied_by.size() > max_migration_note_length) {
        throw schema_error(detail::format(
            "schemata: MigrateOptions::applied_by is {} bytes; the history table records at "
            "most {}",
            options.applied_by.size(), max_migration_note_length));
    }

    // Before the history is read, and outliving the lock below, which is the
    // target's. Before the empty-list return too, so a schema that would be
    // refused is refused whatever the list holds.
    const detail::TargetSchema target(c, options.schema);

    MigrateResult result;
    if (migrations.empty()) {
        // Nothing to run, but not nothing to refuse: an empty list is what a
        // directory emptied of its files hands over, and every recorded id is
        // then one nothing names. Read as a dry run reads -- no lock, and no
        // history table made for a list that will never fill it.
        if (options.refuse_missing) {
            refuse_missing_migrations(migrations, history(c), options);
        }
        return result;
    }

    if (options.dry_run) {
        // Reads and reports. It writes nothing, so it neither takes the lock
        // nor creates the history table -- asking what would run must not be
        // a thing that changes the database, and must not block on a run
        // already in progress. Newness is judged once, at the start: a dry
        // run cannot see what the list's own migrations would build.
        auto   records = history(c);
        Loaded loaded;
        (void)move_to_content_hashes(migrations, records, loaded);
        guard_list(migrations, records, options);
        const bool fresh = database_is_new(c);
        for (const Migration* migration : pending_from(migrations, records, options.phase)) {
            if (fresh && migration->phase == MigrationPhase::before_schema) {
                result.inert.push_back(migration->id);
            } else {
                // Loaded as a real run would, so a list it would refuse is
                // refused here too.
                (void)with_statements(*migration, loaded);
                result.applied.push_back(migration->id);
            }
        }
        return result;
    }

    if (is_mysql_family(c.dialect())) {
        const detail::SchemaLock lock(c, options.lock_timeout_seconds,
                                      "applying migrations to");
        return migrate_locked(c, migrations, options);
    }

    // SQLite runs the whole thing in one transaction, which is both the
    // atomicity and the mutual exclusion: BEGIN IMMEDIATE takes the
    // database's single write lock up front, so a second process waits on
    // its busy timeout rather than applying anything twice.
    c.begin();
    try {
        // `PRAGMA foreign_keys` is a no-op inside a transaction, so a
        // migration doing a manual table rebuild cannot turn enforcement off
        // the way the 12-step procedure asks. Deferring is the in-transaction
        // equivalent: checks are held to COMMIT, by which point a rebuild has
        // put the rows back. It falls away on its own at the end of the
        // transaction.
        c.execute("PRAGMA defer_foreign_keys = ON");

        result = migrate_locked(c, migrations, options);
        c.commit();
    } catch (...) {
        try {
            c.rollback();
        } catch (...) {
            // The original failure is the one worth reporting.
        }
        throw;
    }

    return result;
}

} // namespace schemata
