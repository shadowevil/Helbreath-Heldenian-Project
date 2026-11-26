# Schemata

Code-first relational mapping and schema management for C++20, targeting
SQLite, MySQL and MariaDB.

The C++ code is the authoritative schema. Schemata builds the database from
it, heals drift, attests that a live database matches, and can scaffold
entities back out of a database that already exists.

> **Status: usable, not yet stable.** Drivers, model, DDL, schema reader and
> differ, `ensure_schema`/`verify_schema`, the query DSL -- filters,
> `include()`, two-table joins, projection, aggregates and grouping, relationship filters,
> set-based writes, multi-row inserts and upserts, and a typed raw-SQL escape
> hatch -- the materialiser, the change tracker, the connection pool and
> `Context`, and the scaffolder all work and are tested against live SQLite,
> MySQL and MariaDB, including the SQLite table rebuild and the migration
> history.
> See [docs/plans](docs/plans).

## Why

Entity Framework Core's useful half, without the parts that do not survive
the trip to C++, and without Qt, a custom compiler pass, or a vendored
database client. See [docs/DESIGN.md](docs/DESIGN.md) for the decisions and
the survey of existing C++ ORMs.

## What it looks like

```cpp
#include <schemata/schemata.h>
#include <schemata/sqlite.h>

struct User {
    std::int64_t               id{};
    std::string                email;
    std::optional<std::string> display_name;   // optional means nullable
    bool                       active{true};
    schemata::timestamp        created_at{};
    schemata::timestamp        last_seen{};
};

template <> struct schemata::Entity<User> {
    static void describe(schemata::EntityBuilder<User>& e) {
        e.table("users");
        SCH_KEY(e, id).identity();
        SCH_PROP(e, email).max_length(255).unique();
        SCH_PROP(e, display_name).max_length(120);
        SCH_PROP(e, active).default_sql("1");
        SCH_PROP(e, created_at);
        SCH_PROP(e, last_seen);
    }
};

int main() {
    schemata::Model model;
    model.add<User>();

    auto db = schemata::sqlite("app.db");
    schemata::ensure_schema(*db, model);

    using schemata::col;
    const std::string address = "bob@example.com";
    auto recent = schemata::from<User>(*db, model)
                      .where(col(&User::email) == address && col(&User::active) == true)
                      .order_by(schemata::desc(&User::created_at))
                      .take(20)
                      .to_vector();
}
```

Nullability comes from `std::optional` rather than a separate declaration, so
the two can never disagree. Every comparand is a bound parameter -- there is
no literal node in the expression tree at all -- and comparing a column
against the wrong kind of value does not compile.

**Schemata's inserts write every mapped column**, bar a generated key, so a
`default_sql()` never applies to a row Schemata inserts: an empty
`std::optional` is written as `NULL` and a plain member as whatever it holds.
The default fills rows other code inserts, and the rows already there when the
column is added. That is why `active` above is initialised to `true` as well as
given `default_sql("1")`.

Writing goes through a change tracker, which snapshots what it is given and
sends only the columns that actually changed:

```cpp
schemata::ChangeTracker tracker(model);

User fresh;
fresh.email = "bob@example.com";
tracker.add(fresh);
tracker.save_changes(*db);        // fresh.id now holds the generated key

fresh.display_name = "Bob";
tracker.save_changes(*db);        // UPDATE users SET display_name = ? WHERE id = ?
```

### Relationships

The foreign key is the truth; a navigation is a plain value container that
stays empty unless a query asks for it.

```cpp
struct Post;                         // declared ahead of User, which holds a vector of them

struct User {
    // ... the columns above ...
    std::vector<Post> posts;         // collection navigation
};

struct Post {
    std::int64_t        id{};
    std::int64_t        author_id{};
    std::string         title;
    std::int64_t        view_count{};
    schemata::timestamp created_at{};
    std::optional<User> author;      // reference navigation
};

// in User::describe()
e.has_many("posts", &User::posts, &Post::author_id);
// in Post::describe()
e.belongs_to<User>(&Post::author_id).on_delete(schemata::ReferentialAction::cascade);
e.has_one("author", &Post::author, &Post::author_id);
```

```cpp
auto authors = schemata::from<User>(*db, model)
                   .where(col(&User::active) == true)
                   .include(&User::posts)
                   .to_vector();
```

`include()` runs a second statement rather than a join, so a parent is never
repeated across its children and two navigations never multiply against each
other. Nothing is lazy: a navigation nobody included costs no statement, and
a navigation is not a column, so declaring one cannot change the schema.

### Keys into another schema

On MySQL a key can reference a table in another schema on the same server.
The model names that schema by an alias of its own choosing; which schema the
alias means is said when the schema is ensured, because that is the
environment's business rather than the model's:

```cpp
// in PlayerItem::describe(), ensured into the player schema
e.references({"item_id"}, "world", "items", {"id"});

// in Buyback::describe(), ensured into the gamedata schema -- composite, and
// onto columns that are a unique index of characters rather than its key
e.references({"character_id", "account_id"}, "player", "characters", {"id", "account_id"})
    .on_delete(schemata::ReferentialAction::cascade);
```

```cpp
schemata::DiffOptions options;
options.schema_bindings = {{"world", "hb_dev_world"}};
schemata::ensure_schema(*player_db, player_model, options);

auto drift = schemata::verify_schema(*player_db, player_model, options.schema_bindings);
```

One connection can look after all three schemas: `options.schema = "world"`
ensures that schema instead of the session's own, and the same `schema`
argument on `migrate()`, `verify_schema()` and the ledger reads keeps each
schema's history its own. The session's default schema is the same
afterwards. An alias is resolved where the call has bindings --
`ensure_schema()` and `verify_schema()`; `migrate()`, `applied_migrations()`,
`pending_migrations()`, `missing_migrations()`, `recorded_fingerprint()` and
`read_schema()` take the
physical name, `options.schema_bindings.at("world").name` here. The multi-row
writes reach one too, through `BulkOptions::schema` -- see below. Every call
pointed at a schema this way needs the connection to have a default schema of
its own to go back to, since MySQL cannot put a session back to having none;
any will do, and a process that creates every schema it uses can connect with
`information_schema`.

The fingerprint hashes the alias and never the schema it is bound to, so one
model fingerprints the same in every environment of an engine. An alias with
no binding is refused by name rather than read as this schema.

The referenced table has to exist before the key can, so ensure the schemas in
the order their keys run -- here world, then player, then gamedata -- and drop
them in the reverse. Ensured out of order, the call says which schema to
ensure first instead of passing on MySQL's 1824. It also says, before anything
runs, when the referenced columns are not a primary key or a unique index over
exactly those columns in that order, as MySQL 8.4 requires, or are integers of
another width or signedness; bind the other schema's model as well --
`{"world", {"hb_dev_world", &world_model}}` -- and those are caught from the
model before the server is asked. Dropping a referenced schema first fails
(MySQL's 3730, a table another schema's key still references): drop the
referencing schemas first.

A key another schema holds is not this schema's to drop, so a change it
stands on -- dropping the table it references, or a column or the index under
it -- is refused naming the key and where it lives, whatever
`allow_destructive` says. Change that schema first.

MySQL only: `validate()` refuses such a key for SQLite, which enforces nothing
across attached databases, and for MariaDB. With an empty schema,
`references()` declares a key onto a table of this model by name -- the way to
declare a composite key on any engine.

### Keys into a table another model owns

Two programs sharing one database can each declare only their own tables and
still cross-reference them. `references_unowned()` declares a key into a table
of the same database that this model does not map, on every engine:

```cpp
// World's model holds characters; Login's model owns accounts.
e.references_unowned({"account_id"}, "accounts", {"id"})
    .on_delete(schemata::ReferentialAction::cascade);
```

`ensure_schema()` never creates, alters, drops or rebuilds `accounts`, and
never treats it as an extra table, `drop_extra_tables` or not. It checks the
live table: the referenced columns must be its primary key or a unique index
over exactly them, or the run is refused with a `schema_error` naming both.
While `accounts` does not exist yet the key is deferred -- reported in
`EnsureResult::deferred_foreign_keys` (`waits_for_table`) and `diff.notices`,
with the fingerprint left unrecorded -- and a later run adds it once the owner
has created the table. Rows already there are put to the key as for any new
key: ones referencing nothing make it destructive. On SQLite adding the key
rebuilds this model's table, never the owner's.

On SQLite the referenced columns may be the primary key or a unique index in
any order; on MySQL and MariaDB they must match it in its own column order.
Nothing compares the two sides' types or collations, since the other model is
not known here: a mismatch surfaces as the engine's own error when the key is
added (MySQL 3780, MariaDB 1005 errno 150). Keep both programs' columns alike.

Do not turn on `drop_extra_tables` for either program on a shared database:
the owner's model does not map the other program's tables either, and a run
with it on would propose dropping them.

### Aggregates, projection and grouping

`select()` names what comes back: mapped members, aggregates, or both. One
item yields a plain vector, two or more a vector of tuples.

```cpp
auto emails = q.select(&User::email);                    // vector<string>
auto pairs  = q.select(&User::id, &User::email);         // vector<tuple<...>>

auto by_author = schemata::from<Post>(*db, model)
                     .group_by(&Post::author_id)
                     .having(schemata::count() > 1)
                     .order_by(schemata::desc(schemata::sum(&Post::view_count)))
                     .select(&Post::author_id,
                             schemata::count(),
                             schemata::sum(&Post::view_count));
```

For one number there is a scalar form: `q.sum(&Post::view_count)`, `.avg()`,
`.minimum()`, `.maximum()`, `.count(&Post::view_count)`,
`.count_distinct(...)`. Everything but the two counts returns
`std::optional`, because `SUM` of no rows is null and not zero, where a count
of no rows is simply zero. `minimum` and `maximum` are
spelled out because `<windows.h>` defines `min` and `max` as function-like
macros.

A grouped query that the two engine families would answer *differently* is
refused on all of them. The MySQL family runs with `ONLY_FULL_GROUP_BY` and
rejects a bare column that is neither grouped nor aggregated; SQLite accepts
it and answers from an arbitrary row of the group. That divergence is the
shape of bug this library exists to prevent, so it is caught when the query
is built rather than by whichever engine happens to be underneath.

### Filtering by a relationship

```cpp
auto recent_authors = schemata::from<User>(*db, model)
                          .where_any(&User::posts, col(&Post::created_at) >= march)
                          .to_vector();

auto silent = schemata::from<User>(*db, model).where_none(&User::posts).to_vector();
```

A correlated `EXISTS`, not a join, for the reason `include()` is two
statements: the `FROM` clause stays one table, so a parent with two matching
children still comes back once and `count()` still agrees with the row count.
The inner predicate names members of the *related* entity; naming one of the
queried entity is refused, because inside the subquery it is not in scope.

### Joining two tables

```cpp
using schemata::col;

auto friends = ctx.join<CharacterFriend, Character>(
                      col(&CharacterFriend::other_character_id) == col(&Character::id))
                   .where(col(&CharacterFriend::character_id) == me)
                   .order_by(&Character::name)
                   .take(50)
                   .to_vector();          // std::vector<std::pair<CharacterFriend, Character>>

for (const auto& [link, other] : friends) { /* other.name */ }
```

One `INNER JOIN` statement, returning both entities. The filter, extra `on()`
terms (a multi-column key is `on()` called once per column pair) and the
ordering may name members of either side. Every select-list column is
aliased by side and position, so two tables that both map `id` never collide.
`left_join<A, B>()` returns `std::pair<A, std::optional<B>>`, empty where
nothing matched. In a left join, a `where()` on `B`'s columns is a WHERE, not
an ON: it runs after the join and drops the rows with no `B`. To keep them,
put the condition in `on()`, which only narrows which `B` matches --
`.on(col(&Character::level) >= 50)`. An `on()` holding only a non-equality
predicate is accepted, as a filtered cross join. Two different entities only
-- no self-joins, no third table, no projection or grouping over a join, and
tables in the connection's default schema, as with `Query<T>`.
Free-function form: `schemata::join<A, B>(conn, model, on)`.
For a model built at run time, or tables in other schemas, the rows API joins
by table and column name instead: see `JoinSpec` below.

### Set-based writes

```cpp
auto changed = schemata::from<User>(*db, model)
                   .where(col(&User::last_seen) < cutoff)
                   .update(schemata::set(&User::active, false));

auto removed = schemata::from<User>(*db, model)
                   .where(col(&User::active) == false)
                   .remove();
```

One statement, whatever the row count. Both bypass the change tracker, so an
entity already tracked in a `Context` keeps the values it had -- bulk writes
and tracked writes are two ways of owning the same row, and a row wants one
of them. Assigning to a key column is refused: a set-based key rewrite cannot
be tracked, and where foreign keys are not enforced it silently orphans
related rows.

### Multi-row inserts and upserts

```cpp
std::vector<Post> posts = load_import();
ctx.insert_many(posts);                        // INSERT ... VALUES (...), (...), ...

schemata::BulkOptions titles;
titles.update_columns = std::vector<std::string>{"title", "view_count"};
ctx.upsert_many(posts, titles);                // keyed on the primary key

schemata::BulkOptions by_sku;
by_sku.key_columns = {"sku"};
ctx.upsert_rows("stock", {"sku", "qty"},       // a table no entity maps
                {{schemata::Value("A-1"), schemata::Value(std::int64_t{4})}},
                by_sku);
```

As many rows to a statement as the engine takes: bounded by
`max_rows_per_statement`, by the parameters one statement may bind (32766 on
SQLite, 65,535 on MySQL and MariaDB), and on the servers by nine tenths of
`max_allowed_packet`, read once per session. With the statement cache on, a
statement is kept prepared by its shape -- table, columns, kind of write, row
count -- so a call repeated in one shape, a row at a time or a hundred, is one
Execute a statement after its first call (after its second, in a cache that
is already full), and on the servers a call that sets no
`max_rows_per_statement` is cut to 4,096 parameters a statement, so that
calls of any size share their full statements. The statements short of a
full one are bounded, since each row count is a statement of its own: at most
16 a connection and at most half the cache, and in a full cache one takes
another statement's place only when it is sent a second time. The 16 is
`StatementCacheOptions::max_partial_bulk_statements`. On MySQL and MariaDB,
in a cache of 40 statements or more, a row count past those is not prepared
for the call: its rows go as chunks of a few fixed sizes -- 16 rows times a
power of two, then what is left under 16 -- that every row count of the
shape shares, so a caller whose count differs on every call prepares about
twenty statements and then none (two hundred rows are 128, 64 and 8; 2.45
Executes a call for 1 to 200 rows, measured). A row count that is kept
stays one Execute, so raise the 16 for the counts that repeat -- 128 in a
cache of 256 -- and not past them: each statement kept costs the server
about 8 KiB a row of eleven columns. A row count that starts to repeat
after the 16 places are taken earns one: sent 16 times among the
connection's last 64 partial statements, it takes the place of the kept
one sent least. Size the cache for the chunks: up to 24 places for each
table written at varying row counts, beside the row counts kept and your
own queries -- a connection composes one shape for every 24 places it has
past the ones kept (one in a cache of 40, two in 64, ten in 256), and
prepares and closes for a shape past those. A call sent as several chunks
is a call of several statements, in a transaction of its own or under a
savepoint, as below. With the cache off, the default, a call is cut and
prepared as it always was.

A call is all or nothing on a table that keeps
transactions (InnoDB, SQLite) -- in a transaction of its own, or under a
savepoint in one already open; on MyISAM, MEMORY and the other
non-transactional MySQL engines the rows written before a failure stay. An
upsert keyed on a generated key inserts a new entity (key 0) with a key the
engine generates. SQLite upserts with `ON CONFLICT ...
DO UPDATE`, MySQL with `ON DUPLICATE KEY UPDATE` and a row alias, MariaDB with
`VALUE()`; on those two the key must be the primary key or a unique index,
since the server fires on any unique key. Like the set-based writes they
bypass the change tracker, and a generated key is not read back into the
entities. See `<schemata/query/bulk.h>`.

On MySQL and MariaDB the rows can go into another schema than the session's
own, by its physical name or by an alias bound as for `ensure_schema()`:

```cpp
schemata::BulkOptions into_world;
into_world.schema          = "world";
into_world.schema_bindings = {{"world", "hb_dev_world"}};
schemata::upsert_many(*db, world_model, items, into_world);
```

No `USE` is sent: each statement names the table as `` `hb_dev_world`.`items` ``,
so the session's default schema -- `information_schema`, say -- is the same
afterwards and the statement cache keeps what it holds. For a table the model
does not hold, an upsert checks its key against the table's unique keys with
one `SHOW INDEX` per connection and table, remembered until the connection's
statement cache is next emptied.

### Reads and writes by table and column name

For a table no entity maps, or code that works in rows: every name quoted,
every value bound, every statement through the statement cache.

```cpp
namespace where = schemata::where;
using schemata::Value;

schemata::ReadOptions read;
read.schema   = "hb_dev_world";                     // no USE: the table is qualified
read.order_by = {schemata::OrderBy::desc("level")};
read.limit    = 50;
auto top = schemata::select_rows(*db, "characters", {"id", "name", "level"},
                                 where::eq("guild", 7) && where::starts_with("name", "Sw"),
                                 read);
for (const auto& row : top.rows) { /* row[1].as_text(), ... */ }

schemata::TableTarget world;
world.schema = "hb_dev_world";
auto id      = schemata::insert_row(*db, "items", {"owner", "kind"},
                                    {Value(std::int64_t{7}), Value("sword")}, world);
auto matched = schemata::update_rows(*db, "items", {{"kind", Value("axe")}},
                                     where::eq("owner", 7) && where::eq("kind", "sword"),
                                     world);
auto deleted = schemata::delete_rows(*db, "items", where::in("id", {1, 2, 3}), world);
auto count   = schemata::count_rows(*db, "items", where::is_null("owner"), world);
auto newest  = schemata::max_of(*db, "items", "id", {}, world);   // NULL on no row
```

`where::` builds a filter from `eq`, `ne`, `lt`, `le`, `gt`, `ge`, `in`,
`is_null`, `is_not_null` and `starts_with`, combined with `&&`, `||` and `!`.
An empty `in` matches no row; a comparison with NULL is refused as it is built.
`starts_with` binds its prefix as `LIKE ? ESCAPE '!'` with `%`, `_` and `!`
escaped, so it is taken literally, and a prefix on an indexed column is a range
of the index on MySQL; it compares as each engine's `LIKE` does -- under the
column's collation on the servers, ASCII-case-insensitively on SQLite. Each
value in an `in` list is a bound parameter, and a statement binding more than
the connection takes (32766 on SQLite, 65,535 on the servers) is refused as it
is built. A filter built in a loop of one operator, `f = f || where::eq(...)`,
is one node of many operands rather than a tree as deep as the loop; operators
that alternate still nest, one level each.

- `update_rows()` returns the rows **matched**, on every engine, a row already
  holding the values included: SQLite counts that way, and on MySQL and MariaDB
  it is read from the server's info line (`Connection::matched_rows()`), with or
  without `found_rows`.
- `delete_rows()` returns the rows deleted from its own table; what `ON DELETE
  CASCADE` takes elsewhere is not counted.
- `delete_rows(..., filter, DeleteLimit{n, order})` deletes at most `n` rows,
  the first in `order`, and returns how many: a batched purge, called until it
  returns 0. `DELETE ... ORDER BY ... LIMIT ?` on MySQL and MariaDB; on SQLite,
  whose stock builds have no `DELETE ... LIMIT`, `DELETE ... WHERE rowid IN
  (SELECT rowid ... ORDER BY ... LIMIT ?)`, or the primary key on a WITHOUT
  ROWID table. A limit of 0 is refused. Without a model, name a unique order
  (end it on the key). An empty or tied order leaves the choice of rows to the
  engine, which MySQL flags as unsafe for statement-based replication
  (warning 1592).

  ```cpp
  using schemata::OrderBy;
  const schemata::DeleteLimit batch{1000, {OrderBy::asc("sent_at"), OrderBy::asc("id")}};
  while (schemata::delete_rows(*db, "chat_messages", where::lt("sent_at", cutoff), batch) > 0) {
  }
  ```
- `insert_row()` returns the generated key where the table has one -- an
  AUTO_INCREMENT column, SQLite's INTEGER PRIMARY KEY -- the value written where
  the caller wrote the key, and nothing for a table without one.
- An update or delete with an empty filter is refused; `where::all()` says every
  row.
- Without a model, `select_rows()` needs its columns named and sends no `ORDER
  BY` unless asked. The overloads taking a model check a table it holds, read
  every mapped column in model order sorted by the key by default, and type
  each value as the model does.

`for_each_row()` reads a row at a time into a callback, with nothing copied
that is not asked for -- `RowView::get_text()` is a view of the row's own
buffer, valid until the callback returns -- and stops when the callback returns
false. On MySQL, reading 6,600 cells (275 rows of 24 columns, half numbers,
half short text) took about 0.9 ms through `select_rows()` and 0.55 ms through
`for_each_row()` with views, in a Release build; in a Debug build, 9 ms and
1 ms. `Value` hands its text or bytes over without a copy with
`std::move(v).take_text()`, `take_blob()` or `take()`. See
`<schemata/query/rows.h>`.

A join by name, `JoinSpec`, reads two tables in one statement, each in its own
target schema, so one connection can join across two schemas. It needs no C++
entity types:

```cpp
schemata::TableTarget player;
player.schema = "hb_player";                         // the session can stay on information_schema

schemata::JoinSpec friends;
friends.left  = {player, "character_friends", {"id", "other_character_id"}};
friends.right = {player, "characters", {"id", "name"}};
friends.kind  = schemata::JoinKind::inner;           // or left
friends.on    = {{"other_character_id", "id"}};      // left column = right column, ANDed

schemata::JoinReadOptions read;
read.order_by = {schemata::OrderBy::asc("characters.name")};
auto rows = schemata::select_rows(*db, friends,
                                  where::eq("character_friends.character_id", me), read);
// rows.columns: "character_friends.id", "character_friends.other_character_id",
//               "characters.id", "characters.name"; rows.right_begin == 2
auto name_at = rows.column_index(schemata::JoinSide::right, "name");
```

- Filters, orders and `on_filter` name a column as `"<alias>.<column>"`. The
  alias is the side's table unless `JoinTable::alias` sets one. Both sides may
  have an `id`. The same table name in two schemas needs an alias on one side,
  and is refused without one. A bare column is taken only when a model holds
  both tables and exactly one of them maps the column. Anywhere else it is
  refused as ambiguous.
- The statement calls the sides `l` and `r`, whatever their aliases, so one
  shape of join is one statement text and the cache lends it again.
- A left join keeps every left row, and an unmatched row's right cells are
  NULL. A `filter` on a right column is a WHERE, so it drops those rows. Put
  the condition in `JoinSpec::on_filter` to keep them.
- `for_each_row(*db, friends, filter, read, fn)` reads it a row at a time, and
  `RowView::get_text()` returns views.
- The overloads taking a model check names against it and type values as it
  does, as `select_rows()` does. An empty `on`, an unknown column or qualifier,
  and (without a model) an empty column list are refused with
  `query_build_error`. SQLite refuses a target schema with `schema_error`.
- With neither side modelled and no `order_by`, there is no `ORDER BY`, so
  `LIMIT`/`OFFSET` pages have no fixed order.

### When the builder is not enough

Hand-written SQL still comes back typed:

```cpp
auto users = ctx.from_sql<User>(
    "SELECT u.* FROM users u JOIN orders o ON o.user_id = u.id "
    "GROUP BY u.id HAVING COUNT(*) > ?",
    {schemata::Value{std::int64_t{5}}});

auto totals = ctx.rows_from_sql<std::string, double>(
    "SELECT region, SUM(amount) FROM sales GROUP BY region");

auto touched = ctx.execute_sql("UPDATE posts SET title = ? WHERE author_id = ?",
                               {schemata::Value{std::string("Edited")},
                                schemata::Value{std::int64_t{1}}});
```

`from_sql` matches result columns to mapped columns **by name**, since a
hand-written `SELECT` will not be in declaration order; a mapped column the
result does not carry is an error naming it rather than a silent null.
`rows_from_sql` is positional and reads each column as the type asked for.
Going through the `Context` rather than reaching for `connection()` is what
keeps a raw statement inside the transaction the surrounding code is in.

Which is also why, inside a transaction, all three refuse transaction control
written out by hand -- `COMMIT`, `ROLLBACK`, `BEGIN`, `START TRANSACTION`,
`XA`, `SET autocommit` -- before it is sent. Use `transaction()`, or `begin()`,
`commit()` and `rollback()`, and `savepoint()` for a partial rollback;
`ROLLBACK TO SAVEPOINT` leaves the transaction open and is allowed. The one
thing raw SQL can still do unseen is `CALL` a procedure that commits or
restarts the transaction inside itself, which no client can observe.

### Schema management

Three front doors onto one differ:

```cpp
schemata::ensure_schema(*db, model);              // build and heal
auto drift = schemata::verify_schema(*db, model); // attest only, change nothing
schemata::migrate(*db, migrations);               // ordered, recorded, once each
```

Destructive operations are refused by default: `ensure_schema` can only add
and widen unless destruction is opted into for that call. `verify_schema`
always reads the live schema and reports what differs, in a form fit for a
log or a startup check.

A new CHECK is destructive only if a row would break it, and `ensure_schema`
asks the table's rows before it decides. When the CHECK names columns the same
run adds, each new column is read at the value the existing rows will take:
NULL for a nullable column with no default, or its default where that is a
plain numeric literal, quoted or not (`0`, `'0'`, `-1`, `'0.0000'`; a decimal
must fit its precision and scale, a `double` is compared as a double). So
`DECIMAL(5,4) NOT NULL DEFAULT '0'` with `CHECK (c BETWEEN 0 AND 1)`, or two
new columns with constant defaults and `CHECK (min <= max)`, apply in one run
without `allow_destructive`. What cannot be known is refused as destructive: a
NOT NULL column with no default, an expression or time default, a quoted string
that is not a plain number, an integer of more than 18 digits, an exponent (`1e0`) and a `float` column. A CHECK
that the rows would break at the default is still refused, naming the rows.

Two design rules are there to opt into, off by default: a unique key over a
nullable column, which holds for no row that is NULL there, and a foreign key
with no index of the model's own leading with its columns, which InnoDB fills
in with one the model never names.

```cpp
schemata::DiffOptions options;
options.validation.unique_columns_not_null = true;
options.validation.foreign_keys_indexed    = true;
schemata::ensure_schema(*db, model, options);                     // refused, naming each
schemata::verify_schema(*db, model, {}, {}, options.validation);  // the gate, alike
```

On MySQL and MariaDB a run allowed to destroy can copy the schema first:

```cpp
schemata::DiffOptions options;
options.allow_destructive = true;
options.backup            = true;  // or backup_schema = "hb_world_before_v7"
const auto result = schemata::ensure_schema(*db, model, options);
// result.backup_schema: "hb_world__bk_20260930_141503", or empty
```

The copy is made only when the diff about to be applied destroys something,
inside the schema lock the run holds and before its first statement. Each base
table is created `LIKE` its original and filled from one consistent snapshot
of the schema, read without locking the live tables: writers go on, and what
they write after the snapshot is not in the copy. It holds the columns,
indexes, CHECKs and rows, not the foreign keys, triggers or AUTO_INCREMENT
counters. `copy_schema(db, from, to)` makes the same copy on its own. On
SQLite, copy the file: the online backup API, or `VACUUM INTO`.

A table's columns follow the order the model declares them in. On MySQL and
MariaDB a new column is added at its place (`ADD COLUMN ... AFTER`, or
`FIRST`) without copying the table; SQLite can only add one last. Columns
already there in another order are a notice in `SchemaDiff::notices`, never
drift. MariaDB moves them in place unasked, where it can do that without
copying the table. It does this on the first run that reads the schema (a model
change, or `ignore_fingerprint`), not at every start. MySQL and SQLite would
rebuild the table to move them, so they do it only when a run asks. A move
changes the column's place and nothing else: the column is redefined from the
live table's own definition, keeping a default, a COMMENT or INVISIBLE that
the model does not say.

```cpp
schemata::DiffOptions options;
options.reorder_columns = true;  // reads the schema even when the fingerprint matches
schemata::ensure_schema(*db, model, options);
```

What it does not promise: a table no transaction covers -- MyISAM, Aria,
MEMORY, ARCHIVE -- has no snapshot, and is copied as it is when read. A row
written after the snapshot and before the destructive statement is in neither
the copy nor, where that statement drops what it went into, the altered table:
the lock keeps out other runs, not writers. The copy is one transaction, which
a large one can take past `max_binlog_cache_size`, and which reaches a replica
as one. A connection lost mid-copy leaves the part it made, which a later run
naming it is refused over ("already has a schema"): drop it by hand. A table
of any other engine is refused by name before anything is made -- every one,
RocksDB, TokuDB, S3 and ColumnStore included, not only MERGE, whose copy would
write into the live tables, and FEDERATED, CONNECT, SPIDER and BLACKHOLE. The
copy runs under `STRICT_ALL_TABLES`, so a value it cannot hold as it was fails
it rather than be truncated, and zero dates are copied as they are. An ENUM's
error value -- the '' a lax insert stores for a value the ENUM does not list,
which no strict insert takes -- is copied too: its row is written on its own
without strict mode, and fails the copy unless that statement drew exactly one
warning for each error value in it.

On SQLite a change that has no `ALTER` -- a type, a nullability, a
constraint -- becomes a table rebuild: the table is built again beside the
old one, the rows copied across and the two swapped over, with the triggers
put back and a `foreign_key_check` before it commits.

Because the new table is regenerated from the model, a rebuild of a table
Schemata did not write can only keep what a model can say. It carries what it
can -- the database's own spelling of a type, an index's `COLLATE` and `DESC`,
a collation the model never knew -- and refuses rather than lose the rest: a
CHECK of the application's own, a UNIQUE constraint, a generated column,
`DEFERRABLE`, `WITHOUT ROWID`, a `STRICT` the model does not ask for, an index
over an expression. The refusal names each one, so `allow_destructive` is a
decision about something specific.

A model can make a SQLite table `STRICT`, so that a value of the wrong type is
refused from any writer rather than kept as whatever it was:

```cpp
e.table("readings");
e.strict();
```

A `STRICT` column can only be declared as a storage class, so the table says
`TEXT` for a `max_length(32)` string and `REAL` for a `.decimal(10, 2)` --
neither of which SQLite enforced in any other table either. Making an existing
table `STRICT` is a rebuild, and destructive, because a row already holding the
wrong type fails the copy. On MySQL and MariaDB, whose columns are typed
already, it changes nothing.

### Collations

A collation is the one column property with no portable vocabulary. The three
engines share no names, MariaDB has no `utf8mb4_0900_ai_ci` at all, and the
obvious correspondence is false in general: SQLite's `NOCASE` folds the 26
ASCII letters and nothing else, so it behaves like an accent-insensitive
collation for ASCII names and does not for `Ärger`.

So Schemata ships no mappings and invents none. The model names an intent and
says what each engine calls it:

```cpp
model.collation("ci",  schemata::Dialect::mysql,   "utf8mb4_0900_ai_ci")
     .collation("ci",  schemata::Dialect::mariadb, "utf8mb4_uca1400_ai_ci")
     .collation("ci",  schemata::Dialect::sqlite,  "NOCASE")
     .collation("bin", schemata::Dialect::mysql,   "utf8mb4_bin")
     .collation("bin", schemata::Dialect::mariadb, "utf8mb4_bin")
     .collation("bin", schemata::Dialect::sqlite,  "BINARY");

// in describe()
SCH_PROP(e, account_name).max_length(64).collation("ci");
SCH_PROP(e, token_hash).max_length(64).fixed_length().collation("bin");
```

A collation the model does not map for the dialect in use is refused by
`validate()`, naming the line that would answer it -- not quietly replaced by
the engine's default.

A column that declares nothing is never compared, and keeps whatever the
database gave it -- unless the model gives a default (below), which it is then
held to. That half matters more than it sounds: `MODIFY COLUMN`
resets a column's collation to the table default whenever the statement does
not name one, so without this a `token_hash` pinned to `utf8mb4_bin` would
become case-insensitive because somebody lengthened a neighbouring column.
Schemata carries the database's own value into any statement that rewrites a
column it has nothing to say about -- the same treatment it already gives
triggers on a rebuild.

What a column that says nothing starts with is the table's default, and on
MySQL and MariaDB that is **not** the database's default: every table is
created `DEFAULT CHARSET=utf8mb4`, and a table that names its character set
takes that set's own default collation. So the model says it, once:

```cpp
model.collation("bin", schemata::Dialect::mysql,   "utf8mb4_0900_bin")
     .collation("bin", schemata::Dialect::mariadb, "utf8mb4_bin")
     .default_collation("bin");   // CREATE TABLE ... COLLATE=utf8mb4_0900_bin

// and, where the deployment creates its databases itself:
schemata::ensure_database(*admin, "hb_world", "utf8mb4_0900_bin");
```

The default reaches every table of the model: one created gets it, and one
already there under another default is reported by `verify_schema()` and
given it by `ensure_schema()` with `ALTER TABLE ... COLLATE=`, which changes
no column and no row. It reaches the columns too. The server records a
collation on every text column, so a table's default moving leaves the
columns it already has where they were; a text column that declares no
collation is held to the model's default, and one under another -- created
under an earlier default -- is reported and moved with `MODIFY COLUMN ...
COLLATE`, which rewrites the column and rebuilds every index over it. That is
destructive, as any collation change is (a unique index can refuse rows it
held), so `ensure_schema()` makes it only with `allow_destructive`. A column
that declares its own keeps it. Schemata's own `__schemata_*` tables stay
under utf8mb4's own default; nothing they hold is compared under a
collation.

A CHECK the database holds and the model does not declare is left alone,
since it may be a rule the database keeps for its own reasons. To take one
away, say so on the entity -- `e.retire_check("level >= 1")`, or by the
constraint's name -- and `ensure_schema()` drops it, keeping every row.

A table the model stops declaring is left alone too, for the same reason. To
take one away, retire it on the model:

```cpp
model.retire_table("legacy_notes");   // dropped wherever it is still there
schemata::DiffOptions options;
options.allow_destructive = true;     // a drop is destructive, as ever
schemata::ensure_schema(*db, model, options);
```

`verify_schema()` reports it while it is there, and nothing is proposed where
it is not. A key a kept table holds onto it is not in the model, so it comes
off first -- on SQLite by rebuilding the table holding it -- and the table
goes after. A key from a table the model does not declare would make the drop
fail, so the run is refused before it starts, naming the key. The retirement
is part of the fingerprint: adding it has the next run read the database once.
On SQLite, retire a virtual table by its own name: its shadow tables go with
it, and retiring one of those by name has no effect.

To ask before moving anything, `schemata::schema_exists(conn, "hb_world")` and
`schemata::table_exists(conn, "spawns", "hb_world")` answer in one catalog
query each. `table_exists` counts base tables only -- not views, not the
session's temporary tables -- compares names as the engine does, and without
a schema looks in the session's own.

### Migrations

`ensure_schema` handles everything a differ can work out from two schemas.
Migrations are for what it cannot: a differ sees no history, so a rename is
indistinguishable from a drop plus an add, and a backfill is invisible to it
entirely.

A column rename needs no migration, because the model can say it:

```cpp
SCH_PROP(e, value).renamed_from("sell_price");
```

`ensure_schema` then runs `ALTER TABLE ... RENAME COLUMN` (SQLite 3.25+, MySQL
8.0, MariaDB 10.5.2+). There is no rebuild, every row keeps its value, and the
operation is additive. The CHECKs, indexes and foreign keys naming the column
follow it, so the next run proposes nothing. Once the column is renamed the
declaration is a no-op, so it can stay in the model. A type change or a new
CHECK on the same column in the same release is applied after the rename. A
table that has both columns is left alone, with a notice: which column's rows
to keep is not the differ's to guess.

```cpp
const std::vector<schemata::Migration> migrations{
    {"0001_full_name", "widen the name column",
     {"ALTER TABLE users ADD COLUMN full_name VARCHAR(160)",
      "UPDATE users SET full_name = display_name"}},
};

schemata::migrate(*db, migrations);   // then ensure_schema for the rest
```

Each migration runs once, in id order, and is recorded in
`__schemata_migrations` with a checksum -- so editing one that has already
run is reported rather than ignored. On SQLite a migration runs in a
transaction; on MySQL and MariaDB, where DDL commits as it goes, progress is
recorded per statement and a migration that died partway resumes from where
it stopped -- except a migration of data statements alone (INSERT, UPDATE,
DELETE and the like), which runs there as one transaction with its record, so
a seed that fails leaves nothing behind. Keep seeds in migrations of their own.

Some steps have to run before the schema changes and some after. A migration
says which with its `phase`, and the startup is one call over the whole list,
`migrate_and_ensure()` (`<schemata/schema/manage.h>`):

```cpp
using schemata::MigrationPhase;
schemata::Migration reshape{"0004_spawn_map_id", "map_name -> map_id", {
    "ALTER TABLE spawns ADD COLUMN map_id INT NULL",
    "UPDATE spawns s JOIN maps m ON m.name = s.map_name SET s.map_id = m.id",
    "ALTER TABLE spawns MODIFY map_id INT NOT NULL",
    "ALTER TABLE spawns DROP COLUMN map_name"}};
reshape.phase  = MigrationPhase::before_schema;  // carries the rows across
backfill.phase = MigrationPhase::after_columns;  // sets new columns before their CHECKs
seed.phase     = MigrationPhase::after_schema;   // needs the model's tables

schemata::migrate_and_ensure(*db, all, model);
```

It runs the `before_schema` pass, `ensure_schema()`, the `after_columns` pass,
an `ensure_schema()` only when something waits for that backfill, the
`after_schema` pass and, only when needed, a post-seed `ensure_schema()`.

A new column whose default is not what the rows already there should hold,
under a new CHECK they would break at that default, needs its rows set between
the column and the CHECK: `blend_mode DEFAULT 0` with `CHECK (usage NOT IN
(1,2,3) OR blend_mode = 1)`. When an `after_columns` migration is pending,
`migrate_and_ensure()` has its first `ensure_schema()` add the column and hold
the CHECK back (`DiffOptions::hold_back_for_backfill`,
`EnsureResult::deferred_checks`), the migration runs the `UPDATE`, and the
next `ensure_schema()` adds the CHECK, refusing it, naming the rows, if any
still break it. A new foreign key on such a column waits the same way. Only a
constraint the rows would break at the default is held back; one on a column
already there never is. With no such migration pending, and in a bare
`ensure_schema()` that does not set the option, the CHECK is refused on the
first run with nothing applied, as before.

A new foreign key into a
table the same run creates cannot hold for rows already there until the seed
has filled that table. So the first `ensure_schema()` applies everything else,
defers the key (`EnsureResult::deferred_foreign_keys`) and clears the recorded
fingerprint. The post-seed pass then adds the key, or refuses it, naming the
rows, if any still reference nothing.

The same startup by hand:

```cpp
schemata::DiffOptions hold;
hold.hold_back_for_backfill = true;   // only with an after_columns backfill to run
schemata::migrate(*db, all, {.phase = MigrationPhase::before_schema});
schemata::ensure_schema(*db, model, hold);
schemata::migrate(*db, all, {.phase = MigrationPhase::after_columns});
// WARNING: refuses a key the first call deferred for the seed -- if both kinds
// wait in one run, use migrate_and_ensure() instead.
schemata::ensure_schema(*db, model);  // when a CHECK or key waited for the backfill
schemata::migrate(*db, all, {.phase = MigrationPhase::after_schema});
schemata::ensure_schema(*db, model);  // the post-seed pass; one query if nothing was deferred
```

A write the seed depends on that is not a migration -- a row the program
writes through the model, say an environment stamp every later write is gated
on -- goes in the `before_seed` hook rather than in the sequence above by hand.
It runs once per call, after every model table exists (the first
`ensure_schema()`, the `after_columns` pass and the `ensure_schema()` after it)
and before the first `after_schema` migration, and is given the first
`EnsureResult`:

```cpp
schemata::StartupOptions startup;          // .migrate and .schema as before
startup.before_seed = [](schemata::driver::Connection& db,
                         const schemata::EnsureResult& first) {
    write_environment_stamp(db, first);    // the seed reads it
};
schemata::migrate_and_ensure(*db, all, model, startup);
```

It runs on every startup, outside any transaction (it may open and commit its
own). If it throws, the startup stops there as at a failing step: the steps
before it stay done, nothing held back is lost, the seed has not run, and the
next call completes, calling the hook again. While an `after_schema`
migration is pending, `migrate_and_ensure()` keeps a new key into a table
already there waiting for the seed when rows reference nothing in it yet,
so a startup the hook or the seed stopped resumes; the post-seed pass still
refuses the key if the seed did not supply the rows.

A caller of a bare `ensure_schema()` must check `deferred_checks` and
`deferred_foreign_keys` and run the pass after the backfill or the seed when
they are not empty; the library logs nothing. Where one run holds back both a
CHECK for the backfill and a key for the seed, use `migrate_and_ensure()`: its
pass after the backfill keeps the key waiting for the seed, where a bare
`ensure_schema()` would put it to the still-empty table and refuse it.

A seed too large to read on every start can be given as a hash and a loader
instead of its statements: `m.content_hash = sha256_of(path)` and
`m.load_statements = [path] { return schemata::split_script(read(path),
schemata::Dialect::mysql); }`. The history compares the hash, and the file is
read only when the migration has to run.

Each migration's row in `__schemata_migrations` can carry a line for whoever
reads it later -- `Migration::note` -- and who ran it,
`MigrateOptions::applied_by`; `applied_migrations()` reads both back.

On a database with no tables yet a `before_schema` migration has nothing to
carry, so it is recorded as run without running (`MigrateResult::inert`) and
`ensure_schema()` builds the new shape. Once an earlier migration of the same
call has run, the question is asked again, so a list that builds the old
shape and then reshapes it carries its rows like any upgrade. A migration without a phase runs in
the first pass, as every migration did before phases.

A seed kept as a `.sql` file becomes a migration through `split_script()`,
which splits where the engine's own client would -- never inside a literal,
a quoted name or a comment, honouring `DELIMITER` on MySQL and a trigger's
body on SQLite:

```cpp
schemata::Migration seed{"0004_seed_items", "item catalogue",
                         schemata::split_script(read_file("seed_items.sql"), db->dialect())};
```

A directory of them is one call. `migrations_from_directory()`
(`<schemata/schema/migration_files.h>`) lists every `NNNN_<name>.sql` in it
as a migration -- the id the file's name without `.sql`, the order its number,
the phase and a note from a leading comment block, the content hash of its
bytes -- and reads a file only when it has to run, refusing one changed since
the directory was listed:

```sql
-- release: 1.4.0
-- phase: after_schema
INSERT INTO items (id, name) VALUES (1, 'Dagger');
```

The phases a file can name are `any`, `before_schema`, `after_columns` and
`after_schema`.

```cpp
schemata::DirectoryOptions options;
options.note_directive = "release";                     // "-- release: 1.4.0" is the note
options.default_phase  = MigrationPhase::after_schema;  // for a file that names none
const auto all = schemata::migrations_from_directory("db/world/data", db->dialect(), options);
schemata::migrate(*db, all, {.phase = MigrationPhase::after_schema});
```

A file marked `-- baseline` states in full what the files before it built,
and only the newest baseline onward is returned: the older files are left out,
which `migrate()` accepts of a database that ran them. The baseline is new to
that database too, and runs there, so write it to be harmless where its rows
are already there (`INSERT OR REPLACE`, `ON DUPLICATE KEY UPDATE`). A baseline
is a **new** file, numbered after every file any database has run: one numbered
lower is refused as out of order, since the ids a database recorded anchor the
order, and an existing file turned into a baseline is refused as changed. Two
files of one number, a `.sql` file named otherwise and an unknown phase are
each refused, naming the file; so is a header line with no space after its
`--` (`--phase: any`, which MySQL and MariaDB would not read as a comment) in
a file from the newest baseline onward -- on SQLite only a line spelling a
directive, any other being a comment there. Ids, descriptions and origins are
the file names' UTF-8 on every platform, byte for byte: a name is not
normalized, so one spelled in NFD records another id than in NFC. The
hash is Schemata's own; `options.hash = FileHash::fnv1a64` takes the standard
FNV-1a 64 of the bytes instead, for a history another loader recorded that
way, and `options.hash_function` any other.

A file deleted after a database ran it goes unnoticed by default, since a
recorded id the list leaves out is also what a baseline looks like. To have
it refused, list the directory with `list_migration_directory()`, which
returns the same list and, beside it, the ids of the files the newest
baseline replaced:

```cpp
const auto listing =
    schemata::list_migration_directory("db/world/data", db->dialect(), options);
schemata::MigrateOptions checked;
// Every recorded id must be named: by the list, or by a file a baseline replaced.
checked.refuse_missing = true;
checked.known_ids      = listing.superseded;
schemata::migrate(*db, listing.migrations, checked);
```

A recorded id that no file names is then refused as
`MigrationRefusal::missing`, naming the lowest, before anything runs -- a
deleted file, a renamed one, or a database a newer build has migrated. **A
superseded file therefore stays on disk:** it is the file being there that
tells a migration a baseline replaced from one that was deleted, so under the
check a directory is append-only, a baseline included. A list built in code
passes the ids it squashed as `known_ids` itself. `missing_migrations(*db,
listing.migrations, listing.superseded)` is the same test as a read, returning
the history rows nothing names, for a start-up that would rather warn.

#### Moving data out of columns: expand, then contract

Moving rows from columns the model drops into a new shape cannot happen in one
release. A `before_schema` migration runs before the new table exists, and an
`after_schema` one runs after the old columns are gone. So it takes two:

1. **Release N, expand.** The model adds the new table or columns and keeps the
   old ones. A CHECK the new rows would break is retired in the same release
   (`e.retire_check(...)`); dropping a CHECK is never destructive. An
   `after_schema` migration backfills the new shape from the old columns.
2. **Release N+1, contract.** The model drops the old columns. That is
   destructive, and is opted into for that run once the backfill has run
   everywhere.

Helbreath's shop prices are an example. `items.buy_price` and
`shop_items.gold_price` become rows of `shop_item_costs`, with gold as
`currency_item_id` 1:

```cpp
// Release N: shop_item_costs is in the model, buy_price and gold_price stay,
// and the rule that kept gold out of the table goes.
e.retire_check("currency_item_id <> 1");

schemata::Migration costs{"0012_shop_item_costs", "prices into shop_item_costs", {
    "INSERT INTO shop_item_costs (shop_item_id, currency_item_id, amount) "
    "SELECT id, 1, gold_price FROM shop_items WHERE gold_price IS NOT NULL",
    "INSERT INTO shop_item_costs (shop_item_id, currency_item_id, amount) "
    "SELECT s.id, 1, i.buy_price FROM shop_items s JOIN items i ON i.id = s.item_id "
    "WHERE s.gold_price IS NULL"}};
costs.phase = schemata::MigrationPhase::after_schema;

// Release N+1: buy_price and gold_price leave the model.
```

There is no hook for data writes in the middle of the schema pass, between the
add and the drop. It would put data writes inside the DDL pass, where a failure
leaves states no release describes. On MySQL and MariaDB every DDL statement
also commits on its own, so nothing could roll a half-moved table back. The
`after_columns` phase is not such a hook: it runs between two whole
`ensure_schema()` passes, the first of which holds back the constraints the
backfill is for.

### Schemata's own tables

Schemata keeps its bookkeeping beside the model's tables, in tables named
`__schemata_*`. A model cannot declare one, the differ never touches one, and
a later release may add another.

One of them is for reading from outside the library, and only five of its
columns. `__schemata_migrations` holds a row for each migration `migrate()`
has started, and a script, a dashboard or a person reading it with plain SQL
may rely on these:

| Column       | Holds |
|--------------|-------|
| `id`         | `Migration::id`, byte for byte -- binary on MySQL and MariaDB, so compared as bytes |
| `applied_at` | when it was first started, as text: `YYYY-MM-DD HH:MM:SS.ffffff`, UTC |
| `complete`   | 1 once it has run to its end, or was recorded as run without running; 0 while it is started and unfinished |
| `note`       | `Migration::note`, or NULL where none was given |
| `applied_by` | `MigrateOptions::applied_by`, or NULL where none was given |

Their names and what they mean stay; their types may widen, as `id`'s did
once. A history table made before rc.10 has no `note` or `applied_by` until a
`migrate()` run by a user who may ALTER adds them. The table's other columns
are internal: `checksum` is a hash whose input and form are the library's
own, and which differs while a migration is running from what it is once
done, and `steps` is resume progress, counted against a statement list the
table does not hold. `applied_migrations()` reads every column, and is the way
to read those two. A reader outside the library sees a migration as pending
only by `complete = 0`; one that has never started has no row.

`__schemata_meta` is internal whole -- its keys, its values, and whether it
exists at all. `recorded_fingerprint()` reads what it records of the model.
So is the name of the lock `migrate()` and `ensure_schema()` take on MySQL
and MariaDB.

Nothing outside the library writes to either table. Deleting a history row
has `migrate()` run that migration again, and dropping the table runs every
one. Clearing `__schemata_meta` is not a supported way to have
`ensure_schema()` read the live schema: it does that today, because an empty
record matches no model, but the table may come to hold more than a
fingerprint, and a delete races with a run in another process. Set
`DiffOptions::ignore_fingerprint`, which reads the live schema for that one
run and records what it settles as any run does.

### Connecting to a server

```cpp
schemata::MySqlOptions options;
options.host     = "db.internal";
options.user     = "game";
options.password = secret;
options.database = "hb_world";

options.found_rows              = true;   // UPDATE counts matched rows, as SQLite does
options.connect_timeout_seconds = 5;
options.read_timeout_seconds    = 30;
options.ssl_mode                = schemata::SslMode::verify_identity;
options.ssl_ca                  = "ca.pem";
options.init_statements         = {"SET SESSION lock_wait_timeout = 5"};

schemata::ConnectionPool pool([options] { return schemata::mysql(options); });
```

A connection can keep its prepared statements between uses, for one Execute
per run rather than a Prepare, an Execute and a Close. The options are the
driver's, in `schemata::driver`:

```cpp
schemata::driver::StatementCacheOptions cache;
cache.max_statements = 64;
db->set_statement_cache(cache);          // one connection

schemata::PoolOptions pool_options;
pool_options.statement_cache = cache;    // every connection a pool opens
schemata::ConnectionPool cached([options] { return schemata::mysql(options); }, pool_options);
```

`max_partial_bulk_statements`, 16 unless set, is how many of the cache's
places a multi-row write's partial statements may hold at once, and never
more than half of them; past it, and at zero, a partial statement is sent
as chunks. See
[multi-row inserts and upserts](#multi-row-inserts-and-upserts).

A statement from `prepare_cached()` is lent: hold it for the call that uses
it, never past the connection (or the pool lease) it came from.

Session statements run on every new session and again after each reset the
pool does on return. There is no automatic reconnect: a lost connection is a
`connection_error`, and the pool's ping on checkout replaces a dead one through
the same options. A statement the server refuses for want of a privilege, or
for naming a database that is not there, is a `query_error` like any other
refused statement; the connection is fine.

### Scaffolding

Reverse-engineer entities from a database that already exists. The tool uses
the same schema reader the differ does, so what it generates and what it
diffs can never disagree about what is there.

```
schemata scaffold --from sqlite:app.db --out src/model --namespace app
schemata scaffold --from mysql://root@localhost:3306/shop --out src/model
```

The password is read from `SCHEMATA_PASSWORD`; it is deliberately not a
command-line option, since arguments are visible to every process on the
machine and are kept in shell history.

Output is one header per entity plus a context header holding every
`describe()`. That split is not just EF Core's shape: `belongs_to<Parent>`
needs `Parent` complete, and two entities that reference each other cannot
both include the other. Generated files carry a marker, and the tool refuses
to overwrite any file that does not have it.

The tool only reads. A SQLite database is opened read-only, so it creates no
file, switches no journal mode and leaves no `-wal` or `-shm` file beside the
database -- and a path that is not there is an error rather than a new empty
database. Arguments are read as Unicode on every platform, so a path holding
any character your filesystem accepts reaches the tool as you typed it.

What the generated model cannot express is left out rather than written into a
model Schemata would refuse: a virtual table, a column the server computes, an
index over an expression, a foreign key onto a table you did not scaffold. Each
is listed on stderr and commented in the generated source. A schema that cannot be mapped at all -- a table with no
primary key, say -- is refused with every reason given, before any file is
written.

## Documentation

A full reference wiki lives in [`documentation/`](documentation/) -- every
public type, function and enumeration, with examples, search and a collapsible
index. It is static HTML with no build step; serve the directory and open it:

```
python -m http.server 8777 --directory documentation
```

[`HOW_TO_VENDOR.md`](HOW_TO_VENDOR.md) covers adding Schemata to your own
build, one engine at a time -- what you supply, what to set, what to link, and
the traps each one has.

[`CHANGELOG.md`](CHANGELOG.md) records what changed in each release, and
[`docs/DESIGN.md`](docs/DESIGN.md) records why -- including where the three
engines diverge and what the library does about it.

## Layout

Four archives. Backends are chosen at **link time**, not by preprocessor
switch: include the header for the engine you want and link the matching
archive.

| Archive | Contents | Header |
|---|---|---|
| `sch_core` | Model, query, differ, context. No vendor headers. | `<schemata/schemata.h>` |
| `sch_sqlite` | SQLite | `<schemata/sqlite.h>` |
| `sch_mysql` | Oracle MySQL client | `<schemata/mysql.h>` |
| `sch_mariadb` | MariaDB Connector/C | `<schemata/mariadb.h>` |

Including a backend header without linking its archive is a link error naming
the missing factory, rather than a silent misconfiguration.

`sch_mysql` and `sch_mariadb` are alternatives: link one or the other, never
both. Their client libraries export the same `mysql_*` functions, so a binary
holding both would bind every call to whichever the linker read first. CMake
refuses a target that links both, and a build outside CMake fails on a
duplicate symbol. Either archive reaches either server, because the dialect
comes from the server version, so choose by the client library you ship.
SQLite links beside either.

## Consuming the installed package

```bash
cmake --install <build> --prefix <prefix>
```

```cmake
find_package(Schemata CONFIG REQUIRED)                    # every archive installed
find_package(Schemata CONFIG REQUIRED COMPONENTS sqlite)  # only the one

target_link_libraries(app PRIVATE Schemata::core Schemata::sqlite)
```

Component names are the target names in lower case: `core`, `sqlite`,
`mysql`, `mariadb`. Naming none asks for every archive the package was built
with.

On MSVC each archive in `lib/` has its PDB beside it -- `sch_cored.lib` and
`sch_cored.pdb` -- which holds the archive's debug information. Copying an
archive somewhere else, copy its `.pdb` into the same directory, or the link
warns LNK4099 and the program cannot be stepped into Schemata. The MSVC Debug
archives are built `/Ob1`, a third smaller than `/Ob0`; the lambdas and
in-class members it inlines have no line records, so a breakpoint inside one
does not bind. Configure with `-DSCHEMATA_DEBUG_INLINE=OFF` to build them
`/Ob0` when you need one to. [HOW_TO_VENDOR.md](HOW_TO_VENDOR.md) lists the
files to copy.

**Ask for what you link.** A static archive keeps its private dependencies in
its link interface, so `Schemata::mysql` names the MySQL client and the
package must find that client before the target can be used. A plain
`find_package` against an install carrying all three archives therefore needs
all three client libraries present -- even in a program that only ever opens
a SQLite file. Naming components loads only those archives, and looks for
only their clients.

## Vendor libraries

**Schemata ships no vendor files.** The implementer supplies SQLite, MySQL
Connector/C and MariaDB Connector/C. `vendor/` is gitignored and exists for
local development only.

Point the build at what you have:

```
-DSCHEMATA_SQLITE_AMALGAMATION=<dir containing sqlite3.c and sqlite3.h>
-DMySQLClient_ROOT=<MySQL install prefix>
-DMariaDBClient_ROOT=<MariaDB install prefix>
```

Any engine whose client is not found is skipped with a message rather than
failing the build.

## Building

Requires CMake 3.23+ and a compiler with C++20 `<format>` and `<chrono>`
calendar support: **MSVC 19.29** (VS 2019 16.11), **GCC 13**, or **Clang 17**.
The `vs` preset below generates for **Visual Studio 2026**; an older MSVC that
meets the floor builds through the `windows-debug` Ninja preset instead.

```bash
cmake --preset vs          # Visual Studio solution
cmake --build out/build/vs --config Debug
ctest --test-dir out/build/vs -C Debug
```

Presets are also provided for Ninja on Windows, Linux and macOS. Copy
`CMakePresets.json` patterns into a local `CMakeUserPresets.json` to add your
own vendor paths; that file is gitignored.

Visual Studio users can Open Folder on the repository root and pick a preset
directly.

## Testing

```bash
ctest --test-dir out/build/vs -C Debug
```

Suites: `core`, `expr`, `diff_order`, `harness_crash`, `sqlite`, `mysql`,
`mariadb` and `link_guard`, plus `upgrade_*` and the `hbw_*` real-schema
checks when those are enabled, and on MSVC in Debug `debug_archive_size` and
`debug_archive_relocated`, which hold the Debug archive's size and debug it
from a copy, and everywhere `no_direct_std_format`. Only the engine suites
need a server, and they read credentials from the environment and **skip**
rather than fail when unconfigured, so the suite stays green on a machine with no
database. See [tests/README.md](tests/README.md).

Every live test creates its own scratch database and drops only that
database in teardown. The suite is safe to point at a server holding real
data.

## Platform support

Windows, Linux and macOS are all first class. There are no platform
conditionals in the library: linking the vendor client directly, rather than
resolving its symbols at runtime, is what makes that possible.

### Engine versions

CI runs the engine suites on every push against:

| Engine | Supported | Tested |
|---|---|---|
| SQLite | 3.34 and later | 3.34.1, 3.35.5, 3.37.2, the distribution's (3.45 on Ubuntu 24.04), and the current amalgamation |
| MySQL | 8.0 and later | 8.0, 8.4, and the newest 9.x |
| MariaDB | 10.6 and later | 10.6, 10.11, 11.4 and 11.8 |

Both servers are tested with `lower_case_table_names` at 0, the Linux default,
and at 1, the Windows and macOS one.

SQLite before 3.35 has no `ALTER TABLE ... DROP COLUMN`, so there a column
leaving the model is dropped by rebuilding its table. The result, and the
`allow_destructive` opt-in it needs, are the same either way. `STRICT` tables
need 3.37, and a model declaring one is refused below it. Older than 3.34
is not supported: 3.31, the last release tested below it, refuses other
statements the library emits.

## Licence

**None. All rights reserved.**

Deliberate, not an oversight. No licence is granted, so nobody has the right
to use, copy, modify or distribute this code. That is the intended state
while the project is private, and it is written down here so the absence
reads as a decision rather than as something forgotten.

Choosing one later is worth doing deliberately, because the vendor clients
bear on it: Oracle's `libmysqlclient` is GPL with a FOSS exception and
MariaDB Connector/C is LGPL, which constrains how a binary linking either of
them can be distributed. Schemata ships neither, so that question only
arises for whoever builds and ships something against it.
