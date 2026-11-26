#pragma once

// What the library has learned about the server by asking it, kept on the
// connection that asked.
//
// Internal: not installed, not part of the public surface. Reached through
// `detail::session_facts()`, which `driver::Connection` befriends.

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <schemata/driver/driver.h>

namespace schemata::detail {

/// Answers one connection had from the server, kept so a later call on it
/// need not ask again.
///
/// Forgotten, along with the statement cache, whenever
/// `Connection::clear_statement_cache()` runs: a `USE` or DDL through the
/// connection, a pool's catch-up after DDL another lease sent or
/// `ConnectionPool::clear_statement_caches()`, and a call of either by the
/// caller. `reset_session()` forgets only what the session held: the unique
/// keys and the generated-key columns, since a temporary table goes with it.
/// Always kept, whether the statement cache is on or not: it is a few names
/// per table, and it goes stale by the same rules the cache does.
///
/// One thing here is not the catalog's, nor forgotten with it:
/// `max_allowed_packet`, which only a new session can change and only
/// `reset_session()` forgets. And one is no answer of the server's at all:
/// `short_statements`, the library's own count of what it put in the
/// statement cache, emptied wherever that is.
/// A multi-row statement cut short that is kept in the statement cache under
/// its own row count: its SQL, and the hash of it that the sendings are
/// remembered by.
struct KeptShort {
    std::string text;
    std::size_t shape = 0;
};

/// A shape -- a table, its columns and a kind of write, whatever the row
/// count -- whose statements not kept are sent as chunks, and when it last
/// was: the count of `SessionFacts::partial_writes` then.
struct ComposedShape {
    std::size_t   shape = 0;
    std::uint64_t last  = 0;
};

struct SessionFacts {
    /// The column sets a MySQL-family upsert may key on, for a table the model
    /// does not hold, as `SHOW INDEX` reported them: by the target schema as
    /// resolved (empty for the session's default) and the table as the caller
    /// named it.
    ///
    /// Unbounded, but bounded by the catalog -- one entry per table upserted
    /// into -- and emptied on every session reset.
    std::map<std::pair<std::string, std::string>, std::vector<std::vector<std::string>>>
        unique_keys;

    /// The column the engine fills with a generated key, for a table the model
    /// does not hold that `insert_row()` wrote to: an AUTO_INCREMENT column as
    /// `SHOW COLUMNS` reported it on the MySQL family, a rowid alias on
    /// SQLite; none where the table has none. Keyed as `unique_keys` is, and
    /// only for a table the server found.
    std::map<std::pair<std::string, std::string>, std::optional<std::string>> generated_keys;

    /// Target schemas a call found on the server, by physical name.
    /// The server's, not the session's, so kept across a session reset: a
    /// pooled caller asks once per connection, not once per lease.
    std::set<std::string> schemas;

    /// The session's `max_allowed_packet` on the MySQL family, in bytes, once
    /// a multi-row write has asked; zero where the server gave none.
    ///
    /// The session's value is read only and set when the session starts, so
    /// it outlives a `USE`, DDL and `clear_statement_cache()`, and is asked
    /// again only after `reset_session()`, which starts a session anew.
    std::optional<std::size_t> max_allowed_packet;

    /// The multi-row statements cut short that this connection may have in
    /// its statement cache, by their text, the most recently sent last: no
    /// more than `StatementCacheOptions::max_partial_bulk_statements` (16
    /// unless set), and no more than half of what the cache
    /// may hold. Where a statement not kept is sent as chunks, these are the
    /// row counts that came first: at the bound none gives up its place.
    /// One is in the cache only while it is here; the cache may
    /// have let go of one that is still here -- evicted, idle, or closed for
    /// failing -- which is found out, and the place given up, when it or
    /// another is next sent.
    std::vector<KeptShort> short_statements;

    /// The statements cut short this connection sent last, kept or not, by
    /// the hash of their text: `bulk_recent_shorts` of them, the oldest
    /// overwritten at `short_recent_next`. Where statements not kept are
    /// sent as chunks, a row count sent often enough among these takes the
    /// kept place of the one sent least.
    std::vector<std::size_t> short_recent;
    std::size_t              short_recent_next = 0;

    /// The shapes whose statements not kept are sent as chunks: as many as
    /// the cache has room for the chunk statements of, the rest taking the
    /// rule of a cache with no room. One not composed for
    /// `bulk_composed_shape_idle` statements cut short gives its place to
    /// another that asks.
    std::vector<ComposedShape> composed_shapes;

    /// How many statements cut short this connection has planned.
    std::uint64_t partial_writes = 0;

    void forget_shorts() noexcept {
        short_statements.clear();
        short_statements_seen.clear();
        short_recent.clear();
        short_recent_next = 0;
        composed_shapes.clear();
    }

    /// The statements cut short that this connection sent while its cache
    /// was full and did not keep, by the hash of their text, the most recent
    /// last: no more than twice the bound above, and `bulk_remembered_shorts`
    /// where that is fewer. One found here is being
    /// sent a second time, and is kept from then on. Two texts of one hash
    /// are both taken for seen, which keeps one a call early and costs
    /// nothing else.
    std::vector<std::size_t> short_statements_seen;

    /// Forget what the session held, keeping what is the server's.
    void forget_session() noexcept {
        unique_keys.clear();
        generated_keys.clear();
        max_allowed_packet.reset();
        forget_shorts();
    }

    void clear() noexcept {
        unique_keys.clear();
        generated_keys.clear();
        schemas.clear();
        forget_shorts();
    }
};

} // namespace schemata::detail
