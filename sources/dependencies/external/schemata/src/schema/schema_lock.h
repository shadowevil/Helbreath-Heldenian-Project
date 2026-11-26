#pragma once

// The advisory lock that serialises schema changes to one database.
//
// Internal: not installed, not part of the public surface. It exists so that
// `migrate()` and `ensure_schema()` -- the two entry points that change a
// schema -- take the same lock rather than each having their own idea of
// whether one is needed.

#include <algorithm>
#include <format>
#include <string>
#include <string_view>

#include <schemata/core/error.h>
#include <schemata/driver/driver.h>
#include <schemata/sql/dialect.h>

#include "core/format.h"

namespace schemata::detail {

/// Hold the schema lock for as long as this object lives.
///
/// Without it two replicas starting together both read the same schema, both
/// compute the same work, and both do it. For `migrate()` that means a
/// backfill running twice against a history that reads perfectly clean
/// afterwards. For `ensure_schema()` it means the losers throwing a raw
/// engine error -- `Table 'x' already exists` -- from a startup path the
/// documentation recommends leaving on in production, which is precisely the
/// configuration that runs it on every replica at once.
///
/// The MySQL family gets `GET_LOCK`. SQLite needs nothing here: the database
/// has a single write lock, taken at BEGIN IMMEDIATE, and how long a second
/// process waits for it is that connection's busy timeout. That lock only
/// protects what runs after it, though, so on SQLite the transaction has to
/// begin *before* the schema is read -- a diff computed from a read taken
/// outside it describes a database another process may already have changed,
/// and applying it failed with "table already exists" on every replica but
/// the first. `ensure_schema()` and `migrate()` both read inside it.
class SchemaLock {
public:
    SchemaLock(driver::Connection& c, int timeout_seconds, std::string_view purpose) : c_(c) {
        if (!is_mysql_family(c.dialect())) {
            return;
        }

        // A negative timeout used to go straight to GET_LOCK, where the two
        // servers read it in opposite directions: MySQL waits for ever and
        // MariaDB fails at once. A deploy that computes its timeout and lands
        // below zero would therefore hang on one engine and fail on the
        // other, and the message said "within -1s", which is nobody's intent.
        //
        // Clamped rather than refused. Zero already means "do not wait",
        // which is the documented shape for a deploy that would rather retry,
        // and it is the reading both engines agree on. Refusing would turn a
        // MySQL deploy that has been running for months into a hard failure
        // over an arithmetic slip that never mattered there.
        const auto wait = std::max(timeout_seconds, 0);

        // MD5 first, because it is the name every earlier build has used. A
        // deploy that replaces replicas one at a time has old and new
        // processes starting against the same database, and they only exclude
        // each other if they ask for the same lock. MySQL 9 removed MD5()
        // (1305, "FUNCTION db.MD5 does not exist"), and no earlier build ever
        // ran there, so on a server without it the other name has nobody it
        // needs to share with.
        //
        // The name is worked out once and kept. Asked again at release, it
        // would be asked of whatever schema the session is in by then, and a
        // migration statement that changed it would release a lock nobody
        // holds while the real one stayed with the connection.
        const auto name_of = [&](std::string_view sql) {
            auto stmt = c.prepare(detail::format("SELECT {}", sql));
            (void)stmt->step();
            return stmt->get_string(0);
        };
        try {
            name_ = name_of(md5_lock_name_sql);
        } catch (const database_error& e) {
            if (e.native_code() != 1305) {  // ER_SP_DOES_NOT_EXIST
                throw;
            }
            name_ = name_of(sha2_lock_name_sql);
        }
        auto stmt = c.prepare("SELECT GET_LOCK(?, ?)");
        stmt->bind(0, std::string_view{name_});
        stmt->bind(1, static_cast<std::int64_t>(wait));

        // GET_LOCK returns 1 when it has the lock, 0 on timeout, NULL on
        // error. Only 1 is good enough to go on.
        const bool held = stmt->step() && !stmt->is_null(0) && stmt->get_int64(0) == 1;
        if (!held) {
            throw schema_error(detail::format(
                "schemata: another process is {} this database and did not finish within "
                "{}s. Schema changes run one at a time, so that two replicas starting "
                "together cannot both apply the same one.",
                purpose, wait));
        }
        held_ = true;
    }

    ~SchemaLock() {
        if (!held_) {
            return;
        }
        try {
            auto stmt = c_.prepare("SELECT RELEASE_LOCK(?)");
            stmt->bind(0, std::string_view{name_});
            (void)stmt->step();
        } catch (...) {
            // The lock is held by the connection and goes when it does, so a
            // failure here outlives nothing. Throwing from a destructor would
            // replace whatever actually went wrong during the run.
        }
    }

    SchemaLock(const SchemaLock&)            = delete;
    SchemaLock& operator=(const SchemaLock&) = delete;

private:
    /// Named after the schema, not the server. `GET_LOCK` names are
    /// server-wide, so without this two databases on one server could not
    /// change schema at the same time. Hashed because a lock name is capped
    /// at 64 characters and a schema name can be 64 on its own.
    ///
    /// Deliberately the same name `migrate()` has always used, so migrating
    /// and ensuring exclude each other as well as themselves -- they are both
    /// rewriting the same schema, and a migration running against a database
    /// another process is mid-way through building is the worst of the three
    /// orderings.
    static constexpr std::string_view md5_lock_name_sql =
        "CONCAT('schemata_migrate_', MD5(IFNULL(DATABASE(), '')))";

    /// For a server without MD5(). Cut to 32 hex digits, the length of the
    /// MD5 name, which keeps the whole name inside the 64-character cap.
    static constexpr std::string_view sha2_lock_name_sql =
        "CONCAT('schemata_migrate_', LEFT(SHA2(IFNULL(DATABASE(), ''), 256), 32))";

    driver::Connection& c_;
    std::string         name_;
    bool                held_ = false;
};

} // namespace schemata::detail
