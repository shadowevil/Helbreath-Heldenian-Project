#include <schemata/query/query.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>

#include <schemata/core/identifier.h>

#include "core/format.h"

namespace schemata {

namespace detail {

void require_no_transaction_control(driver::Connection& connection, std::string_view sql) {
    if (!connection.in_transaction() ||
        driver::statement_kind(sql) != driver::StatementKind::transaction_control) {
        return;
    }
    throw query_build_error(detail::format(
        "schemata: '{}' was not sent, because a transaction opened through Schemata is open "
        "on this connection and this statement would end or restart it. Nothing here would "
        "see that happen: the connection's count, the change tracker and any RAII guard would "
        "go on describing a transaction the server no longer has, and the commit that followed "
        "would report work as saved that had already been committed -- or thrown away -- by "
        "this statement. Use Context::transaction(), or begin(), commit() and rollback(), "
        "which the rest of the library is watching. For a partial rollback use "
        "Context::savepoint(); ROLLBACK TO SAVEPOINT leaves the transaction open and is "
        "allowed here.",
        sql));
}

} // namespace detail

std::int64_t execute_sql(driver::Connection& connection, std::string_view sql,
                         const std::vector<Value>& params) {
    detail::require_no_transaction_control(connection, sql);

    // The statement is the caller's and is not parsed, so nothing here can
    // tell a parameter being written from one being compared. This is the
    // path for statements that write -- reads have from_sql() and
    // rows_from_sql() -- so every parameter is held to the storing rule, and
    // a bound of infinity belongs in one of those instead.
    for (const Value& param : params) {
        detail::require_storable(param, "a parameter of execute_sql(), which cannot tell a "
                                        "value being stored from one being compared,");
    }

    auto stmt = connection.prepare_cached(sql);
    bind_params(*stmt, params);

    // Stepped to completion rather than once: a statement that returns rows
    // is legal here (a caller may not care about them), and both drivers hold
    // the connection busy until the result is drained.
    while (stmt->step()) {
    }
    return connection.affected_rows();
}

namespace detail {

void bind_value(driver::Statement& stmt, int index, const Value& value) {
    // Null first, and not through kind(): a null Value reports itself as
    // text, since it carries no type of its own. Switching on kind()
    // alone would bind an empty string for every NULL.
    if (value.is_null()) {
        stmt.bind_null(index);
        return;
    }

    switch (value.kind()) {
        case ColumnType::boolean:
            stmt.bind(index, value.as_bool());
            break;
        case ColumnType::real:
            // Every path that builds a value refuses NaN already, with a
            // message that knows whether it was being compared or stored.
            // This catches the paths that build none -- a parameter handed
            // to from_sql() or rows_from_sql() -- where SQLite would bind
            // NULL in its place and the MySQL family the value itself.
            if (std::isnan(value.as_real())) {
                throw query_build_error(
                    "schemata: a NaN parameter cannot be bound. It is unequal to "
                    "everything, itself included, and SQLite would bind NULL in its "
                    "place, so the statement would not mean the same thing on every "
                    "engine. Pass the condition the NaN stands for instead.");
            }
            stmt.bind(index, value.as_real());
            break;
        case ColumnType::blob:
            stmt.bind(index, std::span<const std::byte>{value.as_blob()});
            break;
        case ColumnType::text:
            stmt.bind(index, std::string_view{value.as_text()});
            break;
        case ColumnType::uint64:
            // Its own binding, so the driver can tell the server the top
            // bit is magnitude rather than sign.
            stmt.bind(index, value.as_uint64());
            break;
        default:
            // Every other kind reaches the driver as one of the
            // alternatives above; only int64 lands here.
            stmt.bind(index, value.as_int64());
            break;
    }
}

} // namespace detail

void bind_params(driver::Statement& stmt, const std::vector<Value>& params) {
    for (std::size_t i = 0; i < params.size(); ++i) {
        detail::bind_value(stmt, static_cast<int>(i), params[i]);
    }
}

void require_storable_assignments(const Table&                   table,
                                  const std::vector<Assignment>& assignments) {
    for (const Assignment& assignment : assignments) {
        if (const Column* column = table.find_member(assignment.member)) {
            detail::require_storable(assignment.value, table, *column);
        } else {
            // An unmapped member is update_sql()'s to refuse, and it does; a
            // value is still not written just because the column is wrong.
            detail::require_storable(assignment.value, "update()");
        }
    }
}

// ---------------------------------------------------------------------------
// include()
// ---------------------------------------------------------------------------

namespace {

/// How many keys go into one `IN` list.
///
/// Bounded because every engine has a ceiling on placeholders per statement
/// -- SQLITE_MAX_VARIABLE_NUMBER, and max_prepared_stmt_count on the MySQL
/// family -- and because a list in the tens of thousands stops the planner
/// using the index it was meant to use. Chunking costs one round trip per
/// 500 distinct parents, which is still a constant next to a query per row.
constexpr std::size_t in_list_chunk = 500;

/// A stable string for grouping rows by key value.
///
/// Values compare by alternative and content but are not hashable, and a
/// linear scan would make loading a navigation quadratic in the number of
/// parents. The prefix keeps the integer 1 from colliding with the text "1".
std::string group_key(const Value& value) {
    // By alternative rather than by variant index: an index is a position in
    // a declaration that anyone may reorder, and getting it wrong here files
    // a child row under the wrong parent.
    return std::visit(
        [](const auto& v) -> std::string {
            using T = std::decay_t<decltype(v)>;
            if constexpr (std::is_same_v<T, bool>) {
                return v ? "i1" : "i0";
            } else if constexpr (std::is_same_v<T, std::int64_t>) {
                return "i" + std::to_string(v);
            } else if constexpr (std::is_same_v<T, std::uint64_t>) {
                // The same spelling a non-negative int64 gets, so a key
                // written as one and read back as the other still groups
                // together. Above 2^63 there is no int64 to collide with.
                return v <= static_cast<std::uint64_t>(INT64_MAX)
                           ? "i" + std::to_string(static_cast<std::int64_t>(v))
                           : "u" + std::to_string(v);
            } else if constexpr (std::is_same_v<T, double>) {
                // The bits, not the digits. std::to_string gives six decimal
                // places, so two keys a millionth apart would land in the
                // same group and swap their children.
                return "d" + detail::format("{:016x}", std::bit_cast<std::uint64_t>(v));
            } else if constexpr (std::is_same_v<T, std::string>) {
                return "t" + v;
            } else if constexpr (std::is_same_v<T, Blob>) {
                if (v.empty()) {
                    return "b";  // data() may be null, which reinterpret_cast is not
                }
                return "b" + std::string(reinterpret_cast<const char*>(v.data()), v.size());
            } else {
                return "n";
            }
        },
        value.storage());
}

/// The column on the principal side that a foreign key points at.
///
/// Read from the declared foreign key when there is one. Today that always
/// resolves to the principal's primary key -- `belongs_to` has no way to
/// name another column, so `resolve_references` fills it from
/// `key_columns()` -- but reading it rather than assuming it keeps the
/// navigation correct if it ever can.
///
/// The fallback is the principal's single primary key column, which is what
/// a navigation declared without a matching `belongs_to` has to mean.
const Column* referenced_column(const Table& dependent, const Table& principal,
                                const Column& foreign_key) {
    for (const ForeignKey& fk : dependent.foreign_keys) {
        if (fk.columns.size() == 1 && fk.columns.front() == foreign_key.name &&
            fk.referenced_schema.empty() && fk.referenced_table == principal.name &&
            fk.referenced_columns.size() == 1) {
            return principal.find_column(fk.referenced_columns.front());
        }
    }

    const auto keys = principal.key_columns();
    return keys.size() == 1 ? keys.front() : nullptr;
}

void load_one(driver::Connection& connection, const Model& model, const Table& table,
              const Navigation& nav, const std::vector<void*>& entities) {
    const Table* target = model.find(nav.target);
    if (target == nullptr) {
        throw query_build_error(detail::format(
            "schemata: include('{}') on '{}' needs the related entity registered in the "
            "model; call add<T>() for it",
            nav.name, table.name));
    }

    // A collection hangs off the principal and its key lives on the target;
    // a reference is the other way round. Everything below is written once in
    // terms of the two sides rather than twice in terms of the two cases.
    const Table& dependent = nav.collection ? *target : table;
    const Table& principal = nav.collection ? table : *target;

    const Column* foreign_key = dependent.find_member(nav.foreign_key);
    if (foreign_key == nullptr) {
        throw query_build_error(detail::format(
            "schemata: the foreign key behind navigation '{}' on '{}' is not mapped as a "
            "column of '{}'",
            nav.name, table.name, dependent.name));
    }

    const Column* referenced = referenced_column(dependent, principal, *foreign_key);
    if (referenced == nullptr) {
        throw query_build_error(detail::format(
            "schemata: navigation '{}' on '{}' cannot be loaded: '{}' has no single-column "
            "key for '{}.{}' to match against",
            nav.name, table.name, principal.name, dependent.name, foreign_key->name));
    }

    // `local` is read off the entities already in hand; `remote` is what the
    // second query filters on, and always belongs to the target table.
    const Column& local  = nav.collection ? *referenced : *foreign_key;
    const Column& remote = nav.collection ? *foreign_key : *referenced;

    // Clearing as we go means including twice replaces rather than appends,
    // and that an entity with no related rows ends up empty rather than
    // keeping whatever it was constructed with.
    std::unordered_map<std::string, std::vector<void*>> by_key;
    std::vector<Value>                                  wanted;
    for (void* entity : entities) {
        nav.clear(entity);

        const Value key = local.get(entity);
        if (key.is_null()) {
            continue;  // an absent foreign key points at nothing
        }

        const auto [slot, inserted] = by_key.try_emplace(group_key(key));
        if (inserted) {
            wanted.push_back(key);
        }
        slot->second.push_back(entity);
    }
    if (wanted.empty()) {
        return;
    }

    const Dialect     dialect       = connection.dialect();
    const std::string quoted_target = quote_identifier(target->name, dialect);

    std::string columns;
    std::size_t remote_index = target->columns.size();
    for (std::size_t i = 0; i < target->columns.size(); ++i) {
        if (i != 0) {
            columns += ", ";
        }
        columns += quoted_target + "." + quote_identifier(target->columns[i].name, dialect);
        if (&target->columns[i] == &remote) {
            // Its position in the select list, so each related row can be
            // handed back to the entities that asked for it without a second
            // lookup by name.
            remote_index = i;
        }
    }
    if (remote_index == target->columns.size()) {
        // Unreachable as the model is built -- both sides of `remote` are
        // interior pointers into this table's columns -- but the cost of
        // being wrong is every related row silently attaching to whichever
        // entity holds column zero, so it is asked rather than assumed.
        throw query_build_error(detail::format(
            "schemata: navigation '{}' matches on '{}.{}', which is not one of the "
            "columns being selected; the model is inconsistent",
            nav.name, target->name, remote.name));
    }

    // Related rows come back in key order rather than whatever the engine
    // finds convenient, so a collection holds the same rows in the same order
    // on every engine and a test can say what it expects.
    std::string order;
    if (const auto target_keys = target->key_columns(); target_keys.size() == 1) {
        order = " ORDER BY " + quoted_target + "." +
                quote_identifier(target_keys.front()->name, dialect);
    }

    const std::string prefix = "SELECT " + columns + " FROM " + quoted_target + " WHERE " +
                               quoted_target + "." + quote_identifier(remote.name, dialect) +
                               " IN (";

    for (std::size_t start = 0; start < wanted.size(); start += in_list_chunk) {
        const auto first = static_cast<std::ptrdiff_t>(start);
        const auto count =
            static_cast<std::ptrdiff_t>(std::min(in_list_chunk, wanted.size() - start));

        std::string sql = prefix;
        for (std::ptrdiff_t i = 0; i < count; ++i) {
            sql += i == 0 ? "?" : ", ?";
        }
        sql += ")";
        sql += order;

        // Named rather than a temporary: the MySQL driver keeps pointers into
        // what it is handed until the statement executes.
        const std::vector<Value> chunk(wanted.begin() + first, wanted.begin() + first + count);

        auto stmt = connection.prepare_cached(sql);
        bind_params(*stmt, chunk);

        while (stmt->step()) {
            const Value key = read_column(*stmt, static_cast<int>(remote_index), remote.type);
            if (key.is_null()) {
                continue;
            }
            const auto slot = by_key.find(group_key(key));
            if (slot == by_key.end()) {
                // The engine matched a row whose key is not one of the values
                // asked for, which on the MySQL family means the column's
                // collation compared equal what C++ does not: `utf8mb4_..._ci`
                // ignores case and accents, and a PAD SPACE collation ignores
                // trailing spaces. There is no way to tell which entity the
                // row belongs to, and guessing would put a child under the
                // wrong parent -- so it is refused rather than dropped.
                throw query_build_error(detail::format(
                    "schemata: loading navigation '{}' read a row of '{}' whose '{}' is "
                    "not one of the values the query asked for. The column's collation "
                    "compares values equal that the library does not -- case, accents "
                    "or trailing spaces. Key the relationship on an integer, or give "
                    "'{}.{}' a binary or case-sensitive collation.",
                    nav.name, target->name, remote.name, target->name, remote.name));
            }
            for (void* entity : slot->second) {
                nav.attach(entity, *target, *stmt);
            }
        }
    }
}

} // namespace

void load_included(driver::Connection& connection, const Model& model, const Table& table,
                   const std::vector<MemberKey>& includes,
                   const std::vector<void*>&     entities) {
    for (const MemberKey& key : includes) {
        const Navigation* nav = table.find_navigation(key);
        if (nav == nullptr) {
            throw query_build_error(detail::format(
                "schemata: include() names a member of '{}' that describe() does not declare "
                "as a navigation",
                table.name));
        }
        if (!nav->clear || !nav->attach) {
            throw query_build_error(detail::format(
                "schemata: navigation '{}' on '{}' has no accessors and cannot be loaded",
                nav->name, table.name));
        }
        load_one(connection, model, table, *nav, entities);
    }
}

} // namespace schemata
