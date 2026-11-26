# Changelog

All notable changes to Schemata. Dates are ISO; versions follow semantic
versioning, with the caveat that everything before 1.0 may change.

## v0.1.0-rc.28 -- 2026-11-07

### Grouped aggregates by name: aggregate_rows (SCH-0065)

`aggregate_rows(connection, model, table, group_columns, aggregates, filter,
target)` in `<schemata/query/rows.h>` runs `SELECT g..., SUM/COUNT/MIN/MAX(c)
... GROUP BY g... ORDER BY g...` over a table named as a string, narrowed by a
`RowFilter`, in the target schema. Aggregates are `RowAggregate::sum`,
`count`, `count_all` (`COUNT(*)`), `minimum` and `maximum`. Each row's cells
are the group columns, then the aggregates, in order, typed from the model as
the typed query's `sum()` types them: an integer SUM is an int64 (the MySQL
family returns DECIMAL), a DECIMAL SUM reads as a DECIMAL column does (a
double; a total wider than about 15 significant digits is rounded), a FLOAT
or DOUBLE SUM a double, MIN and MAX the column's type, and a COUNT an int64. No matching row means no row back, grouped or not. A model not
holding the table, an unknown column, a group column named twice, SUM of a
non-numeric column, and an empty request are refused with
`query_build_error` before anything is sent. The documentation site has a new
page for the runtime row API, "Rows by name".

### Upgrading from rc.27

Nothing to change: `aggregate_rows`, `RowAggregate` and
`Context::aggregate_rows` are additions. `Context` gains a member function
only, so its layout is unchanged.

## v0.1.0-rc.27 -- 2026-11-05

### Renaming a key column that has a CHECK works on MySQL 8.4 (SCH-0061)

Renaming (`renamed_from`) a column that is in a foreign key, on either side (a
child's key column, or a column another table's key references), and that has
a CHECK failed on MySQL 8.4 with error 1846: the one ALTER that dropped the
CHECK, renamed the column and put the CHECK back needs ALGORITHM=COPY for the
CHECK, and renaming a key column cannot run as COPY. For such a column the
rename now runs as two statements: the CHECK comes off with the rename and the
index rename (which can run INPLACE), then the CHECK is added back under the
model's name on its own. The same on MariaDB, for one rule on both servers.
Every other rename stays one statement. If the second statement fails, the
column has no CHECK until the next run, which finds it missing against the
model and adds it again.

### Accept one changed migration by name (SCH-0062)

`MigrateOptions::accept_changed` is a list of migration ids whose changed
content is accepted. For a listed migration that has finished and whose
checksum differs, the new checksum is re-recorded and its progress kept; it
is not run again, and the next run is clean without the option. Every other
changed migration is refused as before, so one reviewed edit no longer needs
`allow_changed`, which opens the door for all of them.

A listed id is refused (`migration_history_error`, before anything runs, in a
dry run too) when it is not in the list, has never run or has not changed
(`MigrationRefusal::malformed`), or stopped partway and changed
(`MigrationRefusal::partial`; restarting partial work stays an
`allow_changed` decision). The acceptance is not recorded as such: the
history table has no place for it, and its schema is unchanged. It shows
only as the re-recorded checksum. The option is for one call: the next call
that still lists the id finds it unchanged and refuses it as stale.
`migrate_and_ensure()` passes it to the first pass only. A listed id that is
unfinished with no recorded progress is also refused (`malformed`): it runs as
its new version anyway.

After a crash: if a startup is killed after the first pass has re-recorded the
checksum, running it again with the same options is refused as stale. The
acceptance already happened; drop the id and run again.

The `MigrateOptions::allow_changed` documentation now says what it always
did: it applies to every changed migration; on a finished one it re-records
the checksum without re-running it, on a partial one it restarts from
statement 1.

### A quoted numeric default on a new column is probed (SCH-0063)

The probe of a CHECK on columns the same run adds (SCH-0058) now also accepts a
default written as a quoted plain numeric literal (`'0'`, `'1'`, `'-1'`,
`'0.0000'`) on an integer, decimal or double column, under the same fit rules
as the unquoted literal. So two new columns `min`/`max` with constant defaults
and `CHECK (min <= max)`, or `DECIMAL(5,4) NOT NULL DEFAULT '0'` with a range
CHECK, apply in one `ensure_schema()` without `allow_destructive`. Any other
quoted string, an exponent (`'1e0'`) and `float` columns stay unknowable. A
quoted literal may carry a leading `+` or `-`. An integer default of more than
18 digits, quoted or not, is unknowable too: a conservative bound, since past
INT64_MAX SQLite reads a literal as a REAL.

### Upgrading from rc.26

Behaviour change: such a rename now applies instead of failing on MySQL. A
rename's `SchemaOperation` carries two statements instead of one for a key
column with a CHECK.

New member `MigrateOptions::accept_changed` (`std::vector<std::string>`),
appended last; empty by default, so existing callers behave as before. Adding
a member changes `sizeof(MigrateOptions)` and so `sizeof(StartupOptions)`,
which holds one, so rebuild everything that constructs or passes either; designated-initialiser code needs no source change.
No enumerator, ledger or history-table change.

## v0.1.0-rc.26 -- 2026-11-03

### A numeric default on a new decimal or double column is probed (SCH-0058)

A CHECK on a column the same run adds is now asked of the existing rows at
the column's default when that is a plain numeric literal (optional sign,
digits, at most one decimal point) on a `DECIMAL(p,s)` column it fits, or on a
`double` column. Before, only NULL and integer/boolean literals were known,
so `DECIMAL(5,4) NOT NULL DEFAULT 1.0000` with `CHECK (c BETWEEN 0 AND 1)`
was refused as destructive although every row would hold. Now it applies in
one `ensure_schema()`. A default that breaks a row is still refused, naming
the rows. Expressions, `CURRENT_TIMESTAMP`, quoted strings, exponents and
decimals over their precision or scale stay unknowable, and integer and
boolean behaviour is unchanged. A decimal default is compared exactly, written
to the column's scale; a `double` default is compared as the double the column
holds (`(<literal> * 1E0)` on MySQL and MariaDB, which gives a double on every
supported version, so `0.1 * 3 = 0.3` is false, as it will be once the CHECK
is added). `float` columns stay unknowable. SQLite casts the literal to the
column's declared type.

### Upgrading from rc.25

Behaviour change, fewer refusals: a run that was refused for such a CHECK now
applies. An `after_columns` backfill written to get round the refusal still
runs and does no harm; it may be dropped. No API or ABI change.

## v0.1.0-rc.25 -- 2026-10-27

### Keys into a table another model owns (SCH-0054)

A model can now declare a foreign key into a table of the same database that
it does not map -- the shared `players.db` case, where Login's model owns
`accounts` and World's owns `characters`:

```cpp
e.references_unowned({"account_id"}, "accounts", {"id"})
    .on_delete(schemata::ReferentialAction::cascade);
```

It takes the same `on_delete`, `on_update` and `constraint_name` options as
`references()`, on SQLite, MySQL and MariaDB. Same database only; the schema
alias form of `references()` is unchanged and stays MySQL only.

- The referenced table is never created, altered, dropped or rebuilt, and is
  never an extra table, even under `drop_extra_tables`.
- `ensure_schema()` checks the live table: the referenced columns must be its
  primary key or a unique index over exactly them, or the run is refused with
  a `schema_error` naming the table and columns.
- While the table does not exist the key is deferred through the SCH-0039
  path: it is in `deferred_foreign_keys`, with the new
  `DeferredForeignKey::waits_for_table` set, and in `diff.notices`; the
  fingerprint is not recorded, and a later run adds the key once the table is
  there.
- SQLite matches the referenced columns to the primary key or a unique index
  in any order; MySQL and MariaDB need them in the index's own order.
- The two sides' types and collations are not compared: a mismatch surfaces as
  the engine's own error when the key is added.
- On a shared database, leave `drop_extra_tables` off in every program: the
  owner's model does not map the other program's tables, and would propose
  dropping them.
- New keys over orphaned rows are destructive, as any new key is.
- `validate()` refuses an unowned key into a table the model maps, one that
  names a schema, or one into a table the model retires. Plain `references()`
  into an unmapped table is still refused.

### Upgrading from rc.24

Nothing to change. Every existing signature and behaviour is unchanged.

- **ABI:** `ForeignKey` gained `bool unowned = false` and
  `DeferredForeignKey` gained `bool waits_for_table = false`, each as its last
  member, so aggregate initialisers written before keep their meaning. The new
  function is `EntityBuilder::references_unowned()`. Rebuild against the new
  headers.
- **Fingerprint:** unchanged for every existing model; only an unowned key adds
  to it.
- **Column order:** an unowned key's referenced columns are matched to the
  primary key or a unique index in any order on SQLite, and in the index's own
  order on MySQL and MariaDB. Table names are folded as each engine folds them.

## v0.1.0-rc.24 -- 2026-10-18

### Joins by table and column name, across schemas (SCH-0051)

Helbreath builds its models at run time, so it has no C++ entity types for
`JoinQuery<A, B>`, and its sessions stay on `information_schema` with every
table qualified (R49). The typed join of SCH-0049 serves neither case: it
resolves tables through `find<A>()` and names them unqualified.

- **`select_rows(connection, [model,] const JoinSpec&, filter = {},
  const JoinReadOptions& = {})`** (in `<schemata/query/rows.h>`) returns a
  `JoinRowSet`. That is a `RowSet` whose `columns` are the left side's and then
  the right side's, each named `"<alias>.<column>"`, plus `right_begin`,
  `left_alias`, `right_alias` and `column_index(JoinSide, column)`.
  **`for_each_row(connection, [model,] join, filter, options, fn)`** reads one
  row at a time, and `RowView::get_text()` returns views.
- **`JoinSpec`**: `left` and `right` (`JoinTable`: `target`, `table`,
  `columns`, `alias`), `kind` (`JoinKind::inner` or `left`), `on` (a list of
  `JoinOn{left, right}` equalities, ANDed) and `on_filter`
  (further `ON` terms, as a `RowFilter`).
- **Schema targets:** each side has its own `TableTarget`, so two schemas on
  one connection can be joined on MySQL and MariaDB with no `USE` sent. On
  SQLite a target schema is refused with `schema_error`, as in every other rows
  call.
- **Naming:** filters, orders and `on_filter` name `"<alias>.<column>"`. The
  alias is the side's table unless `JoinTable::alias` sets one, and it is
  compared without regard to ASCII case. A table name used on both sides (one
  table in two schemas) needs an alias on one side and is refused without one.
  A bare column is accepted only when a model holds both tables and exactly
  one of them maps the column. Otherwise it is refused as ambiguous. A
  qualifier naming neither side is refused too.
- **SQL:** `SELECT l.c AS l0, ..., r.c AS r0 ... FROM [s.]a AS l
  {INNER|LEFT} JOIN [s.]b AS r ON l.x = r.y [AND ...] [WHERE ...] [ORDER BY
  ...] [LIMIT ? [OFFSET ?]]`. The correlation names are always `l` and `r`, so
  one join shape is one statement text and the statement cache keeps and
  lends it. The select list and the `FROM ... JOIN ... ON` are built by the
  same helpers as `JoinPlan`'s (now shared, internally).
- **Left join:** unmatched left rows are kept, and their right cells read as
  NULL. A `filter` on a right column is a WHERE, which drops those rows. Put
  the condition in `on_filter` to keep them.
- **With a model:** names are validated against it and values are typed as it
  types them, side by side, as `select_rows()` does. An empty column list then
  means every mapped column, and an empty order means each modelled side's key.
  Without a model an empty column list is refused.
- **Order:** with neither side modelled and no `order_by`, there is no
  `ORDER BY`, so `LIMIT`/`OFFSET` pages have no fixed order.
- Also refused with `query_build_error`: an empty `on`, an alias holding a dot,
  and an unknown column against the model. A table the schema does not have
  surfaces as the engine's error.
- `JoinKind` moved to the new header `<schemata/query/join_kind.h>`, which
  `join.h` and `rows.h` both include. It is the same type in the same namespace.

### Upgrading from rc.23

Nothing to change. Every existing signature, type layout and behaviour is
unchanged. Rebuild against the new headers.

- **ABI:** additive only. The new types are `JoinTable`, `JoinOn`, `JoinSpec`,
  `JoinReadOptions`, `JoinSide` and `JoinRowSet`. The new functions are the
  `select_rows()` and `for_each_row()` overloads taking a `JoinSpec`,
  `JoinRowSet::column_index(JoinSide, ...)` and
  `detail::for_each_joined_row()`. No existing type gained or lost a member.
  `JoinPlan`'s layout is as it was, and only its implementation now calls the
  shared SQL helpers.
- **Source:** code that names `JoinKind` keeps compiling through
  `<schemata/query/join.h>` or `<schemata/query/rows.h>`.

## v0.1.0-rc.23 -- 2026-10-18

### A limited delete for batched purges (SCH-0048)

A purge of expired rows, such as Helbreath's week-old chat, wants bounded
statements of about 1,000 rows each so that none holds its locks for long.
`delete_rows()` took no limit, and `Query::remove()` refuses `take()`.

- **`DeleteLimit`** (in `<schemata/query/rows.h>`): `limit` and `order_by`,
  spelled `DeleteLimit{n}` or `DeleteLimit{n, {OrderBy::asc("sent_at"), ...}}`.
  Its constructor is explicit and it has no default one, so a bare `{}` passed
  as the old overloads' `target` still means a `TableTarget`.
- **`delete_rows(connection, [model,] table, filter, const DeleteLimit&,
  target = {})`** and `Context::delete_rows(table, filter, limit, target)`
  delete at most `limit` rows and return the number deleted, which is 0 once
  nothing matches. The rows deleted are the first in `order_by`'s order. Each
  column sorts ascending or descending, and any number of columns can be
  given. An empty `order_by` is the primary key ascending where the call takes
  a model holding the table, and otherwise no order.
  - **Without a model, name a unique order.** With no order, or one that
    ties, the engine picks the rows, and the pick can differ between runs. On
    MySQL and MariaDB under statement-based replication it can also differ
    between primary and replica: the server flags such a `DELETE ... LIMIT`
    as unsafe (warning 1592). End the order on the primary key.
  - MySQL and MariaDB: `DELETE FROM t WHERE ... ORDER BY ... LIMIT ?`.
  - SQLite, where `DELETE ... LIMIT` needs SQLITE_ENABLE_UPDATE_DELETE_LIMIT:
    `DELETE FROM t WHERE rowid IN (SELECT rowid FROM t WHERE ... ORDER BY ...
    LIMIT ?)`. The first of `rowid`, `_rowid_` and `oid` that no column takes
    is used. A WITHOUT ROWID table is keyed on its primary key, compared as a
    row value when the key has several columns. A table whose columns take
    all three rowid names and that has no primary key is refused. Each call
    checks the table with `PRAGMA table_info` and a probe that is prepared but
    never stepped. This works from the 3.34.1 floor up.
  - On SQLite, an `order_by` column the table does not have is refused with
    `query_build_error`, even without a model. SQLite would otherwise read
    `"nope"` as a string literal and delete in no order at all. On MySQL and
    MariaDB the server's error surfaces as `database_error`.
  - A limit of 0 and an empty filter are refused with `query_build_error`.
    `where::all()` with a limit deletes every row, `limit` at a time.
- `detail::delete_rows_sql()` gains an overload taking the order, the limit
  and SQLite's row key.
- `Query::remove()` still refuses `take()` and `skip()`, and its message now
  points to `delete_rows()` with a `DeleteLimit`.

### Two-table joins (SCH-0049)

A friend list with each friend's name (Helbreath R48) took one statement per
friend, or hand-written SQL through `from_sql()`: `include()` and
`where_any()` deliberately never join.

- **`JoinQuery<A, B, Kind>`** (new header `<schemata/query/join.h>`, also in
  `<schemata/schemata.h>`), started with `schemata::join<A, B>(conn, model, on)`
  or `Context::join<A, B>(on)`. One statement,
  `SELECT ... FROM a INNER JOIN b ON ...`, read as
  `std::vector<std::pair<A, B>>`.
  `where()`, `on()` (more `ON` terms, combined with AND -- a multi-column key),
  `order_by()`, `take()`, `skip()`, `first()`, `count()` and `to_sql()`.
  Filters, `ON` terms and orderings may name members of either entity; a
  member of any other entity is refused with `query_build_error`, and so is
  a join with no `ON` condition.
- **`left_join<A, B>()`** and `Context::left_join<A, B>(on)` return
  `std::pair<A, std::optional<B>>`, empty where nothing matched (read from a
  NULL in `B`'s key; a keyless `B` is refused). A `where()` on `B`'s columns
  has WHERE semantics: it runs after the join, so it drops the rows with no
  matching `B`. To keep them, put the condition in `on()` instead, which
  narrows which `B` matches: `.on(col(&B::level) >= 50)`.
- **Column-name collisions** are aliased: every select-list column is
  `AS "l<n>"` or `AS "r<n>"` by side and position.
- **Not supported:** self-joins (one entity on both sides; refused at compile
  time), more than two tables, projection or grouping over a join, and
  schema-qualified tables (as with `Query<T>`, tables are in the
  connection's default schema).
- **`materialise_at(table, row, first, entity)`** (in
  `<schemata/query/materialise.h>`) fills an entity from result columns
  starting at `first`; `materialise()` is now that at 0.

### Upgrading from rc.22

Nothing to change: every existing signature and its behaviour is unchanged,
and so is every existing call, `{}` targets passed to `delete_rows()`
included. Rebuild against the new headers, as with every rc.

- **ABI:** additive only. New types (`DeleteLimit`, `JoinKind`, `JoinPlan`,
  `JoinQuery`), new functions (the `delete_rows()` overloads taking a
  `DeleteLimit`, `materialise_at()`, `join()`, `left_join()`) and new
  `Context` members. No existing type's layout changed.
- **One message changed:** `Query::remove()` with `take()` or `skip()` still
  throws `query_build_error`, but its text now points to `delete_rows()` with
  a `DeleteLimit`. Code that matches on the old text needs updating.
- **Name lookup:** a program that defines its own `join` or `left_join` in a
  namespace it opens alongside `using namespace schemata;` may see an
  ambiguity.

## v0.1.0-rc.22 -- 2026-10-14

### A before_seed hook in migrate_and_ensure() (SCH-0046)

A startup whose seed depends on a row the program writes itself (Helbreath's
environment stamp, written through the model) had no place for that write in
`migrate_and_ensure()`, and had to run the phases by hand around it.

- **`StartupOptions`** (in `<schemata/schema/manage.h>`): `migrate`,
  `schema` and `before_seed`, and a `migrate_and_ensure()` overload taking it.
  The existing signature is unchanged and forwards to it.
- **`StartupOptions::before_seed`**, a
  `std::function<void(driver::Connection&, const EnsureResult&)>`, runs once
  per call whenever set: after every model table exists (the first
  `ensure_schema()`, the `after_columns` pass and the `ensure_schema()` after
  it) and before the first `after_schema` migration. It is given the first
  `EnsureResult` (fresh build or heal, notices, what was held back). It runs
  outside any transaction.
- An exception from it propagates as is and stops the startup like a failing
  step: earlier steps stay done, a key waiting for the seed stays deferred
  with no fingerprint recorded, the `after_schema` pass has not run, and the
  next call completes.
- **A startup that stopped before its seed now resumes.** With an
  `after_schema` migration pending, `migrate_and_ensure()` (both overloads)
  keeps waiting for the seed a new key into a table that already exists whose
  rows it orphans -- empty or partly written, say by a hook -- as on the
  startup that created that table; before, the next call refused it. This
  covers a throwing hook and a failing seed alike. A bare `ensure_schema()`
  is unchanged, and the post-seed pass still refuses a key whose rows
  reference nothing after the seed. The deferral notice now reads "is created
  by this run, or a seed is still to run, and rows reference nothing in it
  yet".
- **`before_seed` must not leave a transaction open:** `migrate_and_ensure()`
  throws `schema_error`, naming the hook, before the `after_schema` pass.

#### Upgrading from rc.21

The old five-argument `migrate_and_ensure()` keeps its signature and runs
as `StartupOptions` with no hook, but differs from rc.21 in three ways:

- A new key into an existing table whose rows it orphans, while any
  `after_schema` migration is pending (even an unrelated one), is no longer
  refused by the first `ensure_schema()`. It is deferred, and the post-seed
  `ensure_schema()` refuses it after the seed has run.
- So on that failing startup the `after_schema` migrations are applied and
  recorded before the refusal. The next startup, with no seed pending,
  refuses the key at the first `ensure_schema()`, as rc.21 did.
- Each startup reads the migration ledger once more, to ask whether an
  `after_schema` migration is pending (only when the list has one).

A startup that hand-runs the phases to make a write between the schema and
the seed can become one call:

```cpp
schemata::StartupOptions startup;
startup.migrate     = migrate_options;   // as passed before
startup.schema      = schema_options;
startup.before_seed = [](schemata::driver::Connection& db,
                         const schemata::EnsureResult& first) {
    write_environment_stamp(db, first);
};
schemata::migrate_and_ensure(*db, all, model, startup);
```

That also lets such a startup use `-- phase: after_columns` together with a
key waiting for the seed, which only `migrate_and_ensure()` runs correctly.

## v0.1.0-rc.21 -- 2026-10-14

### An after_columns migration phase (SCH-0044)

A new column whose default is not what the rows already there should hold
could not be introduced under a new CHECK those rows break at the default.
`ensure_schema()` added the column, its default and the CHECK in one pass;
a `before_schema` migration could not see the column, and an `after_schema`
one ran after the CHECK was refused (Helbreath R45, HB-0569:
`appearance_colors.blend_mode DEFAULT 0` under
`CHECK (usage NOT IN (1,2,3) OR blend_mode = 1)`).

- **`MigrationPhase::after_columns`**, and `-- phase: after_columns` in a
  migration file. It runs after `ensure_schema()` has added the model's new
  columns and before the CHECKs and keys on them it held back.
- **`DiffOptions::hold_back_for_backfill`** (off by default). With it on,
  `ensure_schema()` holds back a new CHECK, or a new foreign key, on a column
  the same run adds to a table with rows, where the rows would break it at the
  column's default (or cannot be asked). The column goes in, the constraint
  waits, and it is reported in the new
  `EnsureResult::deferred_checks` (struct `DeferredCheck`) or in
  `deferred_foreign_keys` with `DeferredForeignKey::new_columns`, and in
  `diff.notices`. As with SCH-0039 the fingerprint is not recorded and the
  library writes no log. The next `ensure_schema()` adds the constraint, put
  to the rows as any new one: refused, naming the rows, if any still break it.
  With the option off -- the default, and a bare `ensure_schema()` -- nothing
  changes from rc.20: such a constraint is refused on the first run with
  nothing applied.
- **`allow_destructive`.** With the option off it behaves as in rc.20. With it
  on, a constraint the rows break is held back under `allow_destructive` too,
  since that option never gets a CHECK or key past rows that break it; in the
  run after the backfill, `allow_destructive` takes it past the library's own
  refusal and the engine refuses it instead if a row still breaks it.
- **Never held back:** a CHECK on a column already there, one that replaces a
  live CHECK under its name, one the rows keep at the default (a nullable
  column arriving NULL, a default that satisfies it), a recreated key, and
  anything on a table this run creates. On SQLite, where the CHECK or key
  comes with a table rebuild, its own probe decides: a rebuild destructive for
  another reason (a dropped column under `allow_destructive`) does not hold
  back a CHECK the rows keep. The rebuild after the backfill adds what waited.
  The MySQL family adds the column by `ALTER` and the constraint by its own
  `ALTER` in the later run.
- **`migrate_and_ensure()` runs the new pass:** before_schema, `ensure_schema()`
  (with `hold_back_for_backfill` on only when an after_columns migration is
  pending in the ledger), after_columns, `ensure_schema()` only when something
  waited for the backfill, after_schema, and the post-seed `ensure_schema()`
  only when a key waits for a seed. A key the first pass deferred for a seed
  keeps waiting through the pass after the backfill; one that waits for both
  says so in its notice, which names the referenced schema where it is another
  (`DeferredForeignKey::referenced_schema`). If the pass after the backfill
  refuses a constraint, the column stays and the after_columns migration is
  recorded; fix the rows with a `before_schema` migration in the next release,
  since the column is no longer new and nothing is held back for it.
  `StartupResult::columns` and `StartupResult::post_columns` report the new
  steps. With nothing held back a startup costs what it did plus one `migrate()`
  pass.

### Upgrading from rc.20

- New: `MigrationPhase::after_columns` (declared last, so the earlier values
  keep theirs), `DiffOptions::hold_back_for_backfill`, `DeferredCheck`,
  `EnsureResult::deferred_checks`, `DeferredForeignKey::new_columns`,
  `DeferredForeignKey::waits_for_seed` (true by default, as every deferral
  before this release was) and `DeferredForeignKey::referenced_schema`,
  `ArrivingConstraint`, `SchemaOperation::arriving_checks`,
  `SchemaOperation::arriving_foreign_keys`,
  `StartupResult::columns` and `StartupResult::post_columns`. Each new member is
  the last of its struct, so source that names members, or initialises the
  earlier ones by position, compiles unchanged.
- **ABI break.** `DiffOptions`, `EnsureResult`, `DeferredForeignKey`,
  `SchemaOperation` and `StartupResult` change size and layout. Rebuild
  everything that links Schemata; mixing objects built against rc.20 headers
  with this library is undefined behaviour.
- **No behaviour change by default.** A bare `ensure_schema()`, and
  `migrate_and_ensure()` with no after_columns migration pending, refuse a CHECK
  or key the rows break at a new column's default on the first run, as in
  rc.20. A caller that sets `hold_back_for_backfill` must check
  `deferred_checks` as it checks `deferred_foreign_keys`. A switch on
  `MigrationPhase` without a default gains a case.
- To backfill, add the `UPDATE` as an `after_columns` migration (or file with
  `-- phase: after_columns`) and start with `migrate_and_ensure()`, or by hand:

  ```cpp
  schemata::DiffOptions hold;
  hold.hold_back_for_backfill = true;
  schemata::migrate(*db, all, {.phase = MigrationPhase::before_schema});
  schemata::ensure_schema(*db, model, hold);
  schemata::migrate(*db, all, {.phase = MigrationPhase::after_columns});
  // WARNING: refuses a key the first call deferred for the seed; a run that
  // holds back both needs migrate_and_ensure().
  schemata::ensure_schema(*db, model);  // adds what waited for the backfill
  schemata::migrate(*db, all, {.phase = MigrationPhase::after_schema});
  schemata::ensure_schema(*db, model);  // adds a key that waited for the seed
  ```

  A run that holds back both kinds at once needs `migrate_and_ensure()`.
- **Recovery limit.** If the pass after the backfill still refuses a
  constraint, the column stays and the after_columns migration is recorded as
  applied. Fix the remaining rows with a `before_schema` migration in the next
  release; the column is no longer new, so nothing is held back for it.

## v0.1.0-rc.20 -- 2026-10-13

### A column rename the model declares (SCH-0041)

A model could declare a renamed foreign key but not a renamed column. A
rename read as one column dropped and another added, which was refused as
destructive and would have lost the rows if allowed. The only way through was
a hand-written `before_schema` ALTER (Helbreath HB-0522).

- **`ColumnBuilder::renamed_from(old)`**, stored in `Column::renamed_from`.
  Where the live table has the old column and not the new one,
  `ensure_schema()` renames it in place with `ALTER TABLE ... RENAME COLUMN`
  on SQLite (3.25+, so every supported floor), MySQL 8.0 and MariaDB 10.5.2+
  (the floor is 10.6). There is no rebuild, every row keeps its value, and the
  new operation kind, `OperationKind::rename_column`, is additive.
- **What names the column follows it.** On MySQL and MariaDB the CHECKs naming
  it are dropped before the rename (MySQL refuses it otherwise, 3959) and
  added back naming the new column, all in one ALTER with the rename and any
  index rename, so no auto-commit separates them. A column's CHECK named after
  the old column takes the model's name for the new one. An index of the
  model's shape named after the old column is renamed with it. On SQLite the
  engine rewrites CHECKs, indexes, keys and triggers itself; such an index is
  dropped and created under the new name, and the library's `on_update_now`
  trigger is made again. A foreign key named after the column is renamed in
  place, as before. The next diff proposes nothing.
- **The rest of the diff is made against the renamed table.** A type change or
  a new CHECK on the same column in the same release is applied after the
  rename.
- **Idempotent.** Once the old column is gone and the new one is there, the
  declaration does nothing. A new database creates the column under its new
  name. Where the table has both columns nothing is renamed: the diff carries a
  notice, and the old column is one the model does not declare, so dropping it
  stays a destructive opt-in. A MariaDB CHECK held as the old column's own
  (written before rc.12) is refused with a message saying how to clear it.
- **`validate()` refuses a rename from a name the table still declares**, a
  chain of renames (declare only the last step), a rename by case alone, and
  two columns renamed from one name.
- A renamed primary key keeps the keys other tables hold onto it. On SQLite a
  view or a trigger of the user's over the column is rewritten by the engine
  and goes on working.
- `rename_column_sql()` in `<schemata/sql/ddl.h>`.
- The fingerprint does not hash `renamed_from`; the rename changes the
  column's name, which it does hash.

### Expand and contract, documented (SCH-0042)

`migrate.h` and the README now describe moving data out of columns the model
drops over two releases. Release N adds the new shape, keeps the old columns
and retires any CHECK in the way, and an `after_schema` migration backfills.
Release N+1 drops the old columns. The worked example is Helbreath's
`shop_item_costs`. The docs also say why there is no data hook in the middle
of the schema pass.

### Upgrading from rc.19

- New: `ColumnBuilder::renamed_from()`, `Column::renamed_from` (the last
  member of `Column`, so initialisers that name or position the earlier ones
  compile unchanged), `OperationKind::rename_column` (the last enumerator, so
  every other keeps its value), and `rename_column_sql()`. A `switch` over
  `OperationKind` that lists every kind without a `default` now warns about
  the new one.
- **ABI break.** `Column` grew a member and changes size and layout. Rebuild
  everything that links Schemata; mixing objects built against rc.19 headers
  with this library is undefined behaviour.
- `rename_column_sql()` is in `<schemata/sql/ddl.h>`.
- Behaviour: on MySQL and MariaDB a declared rename runs as a single
  `ALTER TABLE`, carrying the CHECK drop and re-add and any index rename with
  it. Nothing changes for a model that declares no rename.
- `validate()` now refuses a chain of renames (declare only the last step) and
  a rename that differs from the column's name only in case (drop
  `renamed_from()`), as well as a rename from a name the table still declares
  and two columns renamed from one name.
- Moving data out of columns the model drops is documented as expand and
  contract over two releases (SCH-0042): see `migrate.h` and the README. No
  API change.

## v0.1.0-rc.19 -- 2026-10-13

### A new key into a table the same run creates waits for its seed (SCH-0039)

A model that adds a table and, in the same release, a foreign key into it from
a table that already has rows could not be applied. `ensure_schema()` creates
the new table empty, and the `after_schema` migration that seeds it runs only
afterwards. The key's row probe therefore found every row with a value in the
key an orphan, and the run was refused as destructive. Under
`allow_destructive` the server refused it instead (MySQL 1452). A
`before_schema` migration could not seed a table that did not exist yet.
`items.mastery_id DEFAULT 0` with a key into a new `masteries` is the case in
point (Helbreath HB-0489).

- **Such a key is deferred.** When a new key references a table this run
  creates, and the referencing table has a row the empty table cannot satisfy,
  the run applies everything else (the new table, the new column) and leaves
  the key out. The deferred keys are listed in
  `EnsureResult::deferred_foreign_keys` (table, key, referenced table) and in
  `diff.notices`. A key that would go in at once still goes in at once.
- **The fingerprint is cleared while a key waits.** The database is not yet in
  line with the model, so the run records no fingerprint and clears the one
  (and the schema bindings) recorded before. A binary rolled back to the
  previous model therefore cannot take the fast path over a database that has
  moved on. The next `ensure_schema()` reads the live schema and adds the
  key. It puts the key to the rows then, like any new key:
  refused, naming the rows, if any still reference nothing, and refused by the
  engine with nothing changed under `allow_destructive`.
- **`migrate_and_ensure()` runs the whole phased startup in one call:** the
  `before_schema` pass, `ensure_schema()`, the `after_schema` pass, and a
  second `ensure_schema()` only when the first deferred a key. That last step
  is the post-seed pass. It returns `StartupResult` (`before`, `schema`,
  `after`, and `post_seed` when it ran). `migrate()` and `ensure_schema()` by
  hand still work: the post-seed pass is then a second `ensure_schema()` after
  the `after_schema` migrations.
- **A deferral is reported in the result only.** The library writes no log:
  each deferred key is in `EnsureResult::deferred_foreign_keys` and in
  `diff.notices`. A caller of a bare `ensure_schema()` must check
  `deferred_foreign_keys` and run the post-seed pass when it is not empty, or
  use `migrate_and_ensure()`, which does.
- **The operation says which keys are new.** `SchemaOperation::new_foreign_keys`
  names the keys an `add_foreign_key` or a `rebuild_table` adds that the live
  table did not have, so a rename or a recreate is never taken for one.
- **Every engine does the same.** On SQLite, where adding a key is a table
  rebuild, the first run rebuilds or alters without the key and the second run
  rebuilds with it. A key into another schema is never deferred.

### Upgrading from rc.18

- New: `migrate_and_ensure()` and `StartupResult` (in
  `<schemata/schema/manage.h>`, which now includes `migrate.h`),
  `EnsureResult::deferred_foreign_keys` with the struct `DeferredForeignKey`,
  and `SchemaOperation::new_foreign_keys`. Each new member is the last of its
  struct, so source that names members, or initialises the earlier ones by
  position, compiles unchanged.
- **ABI break.** `EnsureResult` and `SchemaOperation` change size and layout.
  Rebuild everything that links Schemata; mixing objects built against rc.18
  headers with this library is undefined behaviour.
- A model that adds a table and a key into it from a table with rows used to be
  refused. Its first run now succeeds without the key. Replace the phased
  startup with the one call:

  ```cpp
  schemata::migrate_and_ensure(*db, all, model);
  ```

  Or keep the calls by hand and add a second `ensure_schema()` after the
  `after_schema` pass:

  ```cpp
  schemata::migrate(*db, all, {.phase = MigrationPhase::before_schema});
  schemata::ensure_schema(*db, model);
  schemata::migrate(*db, all, {.phase = MigrationPhase::after_schema});
  schemata::ensure_schema(*db, model);  // adds a key the first run deferred
  ```

  Without either, the key is added by the next start's first
  `ensure_schema()`, or refused there if the seed did not cover the rows, and
  the deferral is reported only in `EnsureResult::deferred_foreign_keys` and
  `diff.notices` in the meantime.

## v0.1.0-rc.18 -- 2026-10-12

### Columns go where the model declares them (SCH-0034)

The model's declaration order is now the order wanted for a table's columns.
Until now a column added to a model was added at the end of the live table,
wherever the model declared it, so the two orders drifted apart.

- **A new column is added at its place in the model** on MySQL and MariaDB:
  `ALTER TABLE t ADD COLUMN c ... AFTER <the model column before it>`, or
  `FIRST`. No flag is needed. Both servers do this in place, without copying
  the table (`ALGORITHM=INSTANT`, probed on MySQL 8.4 and MariaDB 12.3 on
  tables with secondary indexes, foreign keys, CHECKs and generated columns).
  The statement names no algorithm, so where the server cannot add a column
  instantly -- the cases where adding one last could not either -- it does
  what it did before. There is one exception: on MariaDB, a table holding a
  generated column copies itself to take a column anywhere but last, so there
  the column still goes last.
- **SQLite cannot place a column.** A new column still goes last there.
- **Columns already there in another order are a notice, never drift.** That
  covers a column added last by an earlier release or by SQLite, and a column
  moved in the model. `SchemaDiff::notices` lists each such table, with the
  columns that would move. `verify_schema()` still passes, `empty()` and
  `has_destructive()` ignore notices, and `report()` lists them after the
  operations.
- **MariaDB moves such columns in place, unasked.** It runs one `MODIFY COLUMN
  ... AFTER` statement per table, at `ALGORITHM=INSTANT`, as the new operation
  kind `reorder_columns` (widening). Where the server refuses that (1845,
  1846) because it would have to copy the table, for example on an Aria or
  MyISAM table, `ensure_schema()` leaves the columns where they are and moves
  the operation into the result's notices with the server's reason. The run
  does not fail. Two cases are left as notices without asking the server: a
  table holding a generated column, where a move past a virtual column copies
  the table, and a system-versioned table.
- **MySQL rebuilds a table to move a column, and SQLite always does, so
  neither moves one unless asked.** The new `DiffOptions::reorder_columns`
  asks. On MySQL it emits the same `MODIFY ... AFTER` statement without an
  algorithm. On SQLite it adds the move to a table rebuild. A SQLite table
  rebuilt for another reason gets its columns in the model's order anyway. A
  move is never destructive in itself: every row keeps every value. A run with
  `reorder_columns` set reads the live schema even when the fingerprint
  matches, because the columns were out of order under that fingerprint too.
  So set the flag for the run that should move them, not for every start.
- **A move changes a column's place and nothing else.** On the MySQL family,
  `ensure_schema()` rewrites each moved column from the live table's own
  clause in `SHOW CREATE TABLE` before it runs, asking only the tables that
  have a move. The clause keeps everything the differ does not compare or the
  model cannot say: a default, a COMMENT, INVISIBLE, ON UPDATE, a generated
  expression, a MariaDB column-level CHECK. The exception is a column that the
  same run also adds or redefines; it moves as that redefinition leaves it.
  If a column's clause cannot be read, that column is left where it is, with
  a notice. SHOW CREATE TABLE writes strings with backslash escapes in every
  `sql_mode`, so a session under NO_BACKSLASH_ESCAPES runs that one statement
  with the mode taken out and then put back. Names quoted under ANSI_QUOTES
  are read too. `SchemaOperation::column_moves` lists the moves, and
  `diff_schema()` alone still writes them from the model. On SQLite, a rebuild
  made only to move columns keeps each column's live default. Any other
  rebuild writes the model's, as before. SQLite has no COMMENT or INVISIBLE to
  lose.
- **`SchemaOperation::notice_if_refused`** marks an operation that a server's
  refusal leaves undone instead of failing the run. Only the MariaDB move
  above sets it.
- The new `ddl.h` functions are `add_column_sql(..., after)` and
  `reorder_columns_sql()`.

### Upgrading from rc.17

- **Nothing is re-read on upgrade.** The fingerprint already hashed the
  columns in declaration order, so it is unchanged, and a database aligned by
  rc.17 is still skipped by the fast path.
- **A database rc.17 grew has later columns at the end.** `verify_schema()`
  now reports these as notices and still passes. Handle a deploy gate that
  prints `report()` when `!empty()` as before; to see the notices, read
  `notices` as well.
- **On MariaDB, those columns are moved on the first run that reads the
  schema, not at the next start.** A run reads the schema when the model
  changes or when `ignore_fingerprint` is set. The move is an instant metadata change; no
  table is copied, and a table the server cannot change instantly is left as
  a notice. On MySQL and SQLite nothing moves unless you set
  `reorder_columns` for a run, which rebuilds each table that needs it.
- **Statements that add a column now end in `AFTER <column>` or `FIRST` on the
  MySQL family.** Update any test that compares that text exactly.
- **`OperationKind` has a new enumerator, `reorder_columns`.** A `switch` over
  it without a `default` now warns, or fails under `-Werror` /
  `/we4062`. Add the case.
- **If you run `diff_schema().statements()` yourself on MariaDB, a move can be
  refused with 1845 or 1846** where the server would have to copy the table.
  `ensure_schema()` absorbs that through `notice_if_refused`; your own applier
  has to do the same, or skip operations of that kind. Those statements also
  write moved columns from the model, not from the live table: see
  `SchemaOperation::column_moves`.
- **`add_column_sql()` has a new trailing parameter, `after`, and
  `SchemaOperation` and `SchemaDiff` have new members.** Source that calls
  these still compiles, but the ABI changed: rebuild everything that links
  Schemata.
- **A session under `NO_BACKSLASH_ESCAPES` sees its `sql_mode` change for one
  statement.** To read a live column's clause from `SHOW CREATE TABLE`,
  `ensure_schema()` takes that mode out of the session, runs the one
  statement, and puts the mode back, only when it has a column to move. Code
  that watches `sql_mode` on the connection it hands Schemata should expect
  the pair of `SET` statements.

## v0.1.0-rc.17 -- 2026-10-11

What the pilot reported on rc.16 (SCH-0032): the Debug `sch_cored.lib` it
vendors into git was 94 MB, up from 56 MB earlier in the series, close to the
100 MB a host such as GitHub refuses. It took the bulk for debug information
embedded in the objects. It was not: the archives were already built `/Zi`,
with that information in a PDB, and measured with the debug information
removed altogether the archive was still 70 MB. The bulk was the inline
functions of the standard library -- `std::string`, `std::vector`,
`std::format`, `std::variant` -- which a Debug build (`/Ob0`) emits out of line
into every object that calls them, each with a section, its symbols and its
debug record. The linker keeps one copy of each; an archive keeps all 29.

### The Debug archives are smaller, and their PDBs install beside them

- **The Debug archives inline what the source declares inline (`/Ob1`)**,
  still with no optimisation (`/Od`).
- **`std::format` is compiled once.** The library's 715 calls to it go
  through `detail::format` (`src/core/format.h`), which checks the format
  string against the arguments at compile time as `std::format` does and
  hands them to one `std::vformat` compiled in `core/format.cpp`. Before, the
  body of `std::format` -- the parser, a formatter for each argument type, the
  output buffer -- was compiled into 24 of the 29 objects of `sch_core`, and
  in Debug and Release alike an archive kept every copy. The text formatted is
  the same, and nothing public changes.

  Measured on MSVC 19.51, built clean, in bytes:

  | archive | rc.16 | with `/Ob1` | now |
  |---|---|---|---|
  | `sch_cored.lib` | 99,052,530 | 62,796,154 | 52,425,348 |
  | `sch_mysqld.lib` | 3,605,712 | 2,372,916 | 1,549,062 |
  | `sch_mariadbd.lib` | 3,580,966 | 2,342,800 | 1,518,908 |
  | `sch_sqlited.lib` | 2,338,686 | 1,496,174 | 655,852 |
  | `sch_core.lib` (Release) | 44,284,708 | 44,284,708 | 33,830,368 |

  `sch_cored.pdb` is 6,983,680 bytes (7,131,136 in rc.16), and the Release
  `sch_core.pdb` 6,737,920 (6,885,376). `sqlite3_amalgamationd.lib` is C and
  unchanged.
- **What `/Ob1` costs in the debugger.** A function that is not inlined --
  every function a `.cpp` defines out of class, and whatever the compiler
  declines to inline -- keeps its frame, locals, lines and breakpoints as
  before. One that is inlined loses its line records altogether, because MSVC
  writes no inline-site records at `/Od`: a breakpoint inside a small lambda
  or an in-class member function of the library does not bind, and stepping
  does not enter it. **`SCHEMATA_DEBUG_INLINE=OFF`** (default `ON`) builds the
  Debug archives `/Ob0` again, at the rc.16 size, for when that is needed.
- **Not under 25 MB, the bound first asked for.** What is left is mostly the
  rest of the standard library's instantiations, one copy per object, and
  most of that is their names. Compiling the archive's sources as one unit
  would keep one copy -- measured at 34 MB as three units, before the
  `std::format` change -- but it needs a dozen file-local helpers that share
  a name across files renamed first, and is not done here.
- **Each archive's compiler PDB is named after it and written beside it**:
  `sch_cored.pdb` beside `sch_cored.lib`, `sch_core.pdb` beside `sch_core.lib`,
  and so for every engine and for the SQLite amalgamation's archive. A
  generator chose the name and place before; Visual Studio happened to choose
  these.
- **`cmake --install` installs them**, beside the archives in `lib/`. It
  installed none before.
- **Built on its own, Schemata pins the format to a PDB** (`/Zi`) for Debug,
  Release and RelWithDebInfo, by the `MSVC_DEBUG_INFORMATION_FORMAT` property
  under policy CMP0141, so neither the flags nor
  `-DCMAKE_MSVC_DEBUG_INFORMATION_FORMAT` embed it in the objects (`/Z7` makes
  `sch_cored.lib` 76.8 MB rather than 52.4; it made it 124 MB at rc.16's
  `/Ob0`). **Added to a parent project** (`add_subdirectory`, `FetchContent`)
  **the parent decides**, because CMP0141 is fixed at the parent's
  `project()`. Under NEW -- a parent at `cmake_minimum_required` 3.25 or later
  -- its `CMAKE_MSVC_DEBUG_INFORMATION_FORMAT` decides every configuration
  where it sets one: a configuration it names no format for, Release
  included, gets none. A PDB is pinned where it sets none. Under OLD -- below
  3.25 -- its `CMAKE_CXX_FLAGS_DEBUG` decides Debug, and Release gets `/Zi`
  from Schemata, as in rc.16. A parent that asks for `/Z7` gets `/Z7` and the
  larger archive. CMake before 3.25 reads the format from the flags, as it
  did.
- **Two tests hold it there**, MSVC and Debug only: registered for Debug in a
  Visual Studio build, and in a Ninja build only when it is a Debug build, where
  a plain `ctest` runs them. `debug_archive_size` fails
  when `sch_cored.lib` passes 60,000,000 bytes, and reports itself skipped
  with `SCHEMATA_DEBUG_INLINE` off. `debug_archive_relocated`
  builds and installs `sch_core` on its own, copies the installed archive and
  PDB into a directory the build never wrote to, removes the PDB the build
  wrote, and links a program against the copy with `/DEBUG`: the link must not
  warn LNK4099, and the program must find `schemata::quote_identifier` in its
  own PDB with its file, line and parameters. Against the copy without its
  PDB, the same link has to warn LNK4099, which is what shows the PDB is found
  beside the copy and nowhere else. It runs alone (`RUN_SERIAL`), takes 30 to
  100 seconds, and deletes the 300 MB it builds when it passes.
- **`no_direct_std_format`**, on every platform and configuration, fails
  when code in `src/` calls `std::format` rather than `detail::format`,
  naming the file and line; comments and string literals do not count.

### A CHECK redefined under its own name is replaced (SCH-0033)

What blocked the pilot's dev boot on rc.16 (its HB-0451): a model CHECK kept
its name and took a new expression, `CK_appearance_colors_usage` going from
`usage BETWEEN 1 AND 5` to `BETWEEN 1 AND 6`, and the upgrade sent only the
`ADD CONSTRAINT`. MySQL refused the duplicate name (3822), MariaDB the same
(1826), after the statements before it had committed.

- **The live CHECK is replaced in one statement.** The differ left a live
  CHECK the model does not declare where it was, as it leaves one an adopted
  database has, and matched the model's by what it says, never by its name;
  so the new rule was a CHECK to add, and the old one under the same name was
  nobody's to drop. A live CHECK the model declares under its name, without
  regard to case, and that says something else term by term, is now replaced:
  `ALTER TABLE t DROP CHECK name, ADD CONSTRAINT name CHECK (...)` on MySQL,
  `DROP CONSTRAINT name, ADD ...` on MariaDB. Both servers make the statement
  whole or not at all, so a row the new rule refuses fails it (3819, 4025)
  with the old CHECK still in place. A column's own CHECK is matched under
  the name `CREATE TABLE` gives it (`CK_<table>_<column>`).
- **In two statements where the run changes a column either rule names** --
  drops it, adds it, retypes it, moves its collation, or moves it into or
  out of the primary key. The old CHECK goes in the teardown, ahead of the
  column work it would hold up (both servers refuse to drop a column a CHECK
  over two columns names, MySQL 3959, MariaDB 1054) or be held to, and the
  model's is added after it.
  A failed ADD then leaves the table without that CHECK until the run is
  made again.
- **Classed as before.** The drop is widening. The add is asked of the rows
  (R35): with none breaking the new rule it is additive, so a CHECK only
  loosened needs no `allow_destructive`; tightened past a row, it is refused
  before anything is sent, naming how many and the first.
- **A rule the server prints in another shape is not a redefinition.** A
  CHECK is compared as the server prints it, and the servers rewrite it:
  MySQL prints `NOT (a > 5)` as `a <= 5`, `MOD(a, 2)` as `a % 2`, `&&` as
  `and`, `s REGEXP 'x'` as `regexp_like(s, 'x')`, `s NOT LIKE 'x'` as
  `not(s like 'x')`, `DATE '2020-01-01'` without the space; MariaDB prints
  `upper` as `ucase`, `LENGTH` as `octet_length`, `%` as `MOD`, TRUE and
  FALSE as 1 and 0. Before, a model spelling one of these and its print read
  as two rules, which was reported as drift and refused as a duplicate name
  on every run; with replacement it would have been a silent table copy on
  every run instead. The normaliser now reads CASE and each of these shapes
  -- `MOD`, `regexp_like` and `ucase`/`lcase` on the MySQL family alone,
  since SQLite's `mod()` is another function -- except two it cannot know:
  MariaDB's `LENGTH` printed `octet_length`, and MySQL's `CAST` printed with
  a character set (`cast(a as char charset utf8mb4)`).
- **For those, the server is asked how it prints the rule.** Where a model
  CHECK under a live one's name still reads as another rule, the rule is
  built on a temporary table (`__schemata_check_print`, InnoDB -- or the
  server's own engine where MariaDB's `enforce_storage_engine` refuses that
  (1290) -- led by a key column of its own, named apart from the table's
  columns, so that MySQL's `sql_require_primary_key` takes it) and read back
  with `SHOW CREATE TABLE`, and that print is compared. Such a
  CHECK costs four statements -- about a millisecond on a local server -- on
  every `ensure_schema()` that diffs in full and every `verify_schema()`, for
  as long as the model spells it so; one that reads as itself costs nothing.
  Where the server cannot be asked, the rule is compared as the model writes
  it, and the operation proposed for it says so and why.
- **SQLite rebuilds the table, as for any CHECK change**, and no longer
  counts the old rule as something the rebuild loses: a loosened CHECK was
  destructive there. A column's CHECK, which SQLite keeps unnamed beside the
  column, is matched by its column where it is the only unnamed CHECK there.
- **MariaDB: a column's CHECK written beside it**, which the server names
  after the column -- how Schemata wrote one before rc.12 -- is the column's
  CHECK. Where the model gives the column another rule it is replaced, the
  MODIFY that alone drops it and the model's ADD in one statement, where it
  was kept beside the model's and went on holding the rows to the old rule.
- **Once replaced**, `verify_schema()` is empty and a second run sends
  nothing.
- Pinned on MySQL and MariaDB by
  `a_check_changed_under_its_own_name_is_replaced` (the statement, the rows
  kept, a tightened rule refused, and told to go ahead, refused by the server
  with the old CHECK standing),
  `a_check_the_server_prints_another_way_is_not_replaced` (thirteen
  spellings), `a_rule_is_printed_by_the_server_whatever_the_session_says`
  (a MEMORY `default_tmp_storage_engine`, MySQL's `sql_require_primary_key`,
  MariaDB's `enforce_storage_engine`, a model column named as the key is, and
  a transaction started `READ ONLY` on either server, reported as such),
  `a_check_split_or_joined_under_its_name_is_replaced_once`,
  `a_check_redefined_under_its_name_in_another_case_is_replaced`,
  `a_check_redefined_as_its_column_goes_is_dropped_first` and
  `a_check_redefined_as_its_column_moves_is_dropped_first`; on MariaDB by
  `a_column_level_check_from_before_rc12_is_replaced`; on SQLite by
  `a_check_changed_under_its_own_name_is_an_additive_rebuild` and
  `a_second_unnamed_check_beside_a_column_is_the_databases_own`.

### Upgrading from rc.16

- **If you copy the Debug archives somewhere -- vendor them into your tree --
  copy each one's `.pdb` with it, into the same directory.** `sch_cored.lib`
  needs `sch_cored.pdb` beside it, `sch_mysqld.lib` needs `sch_mysqld.pdb`,
  and so on. The linker looks for it first where the archive was built and
  then beside the archive, so a copy without its PDB links with warning
  LNK4099 and the program cannot be stepped into Schemata; that was true of
  rc.16 as well. The PDB is about 7 MB for `sch_core` and 1 to 1.5 MB for
  each engine. The Release archives have PDBs too, wanted the same way where
  a Release build is to be debugged. HOW_TO_VENDOR.md lists the files for
  each configuration and generator.
- **Vendored with `add_subdirectory` or `FetchContent`, your project chooses
  the Debug format**, as above: set `CMAKE_MSVC_DEBUG_INFORMATION_FORMAT` (or,
  below 3.25, `CMAKE_CXX_FLAGS_DEBUG`) to `/Zi` -- `ProgramDatabase` -- to
  get the archives this section describes.
- **To break inside the library's lambdas and in-class members in Debug,
  configure with `SCHEMATA_DEBUG_INLINE=OFF`.**
- **An install holds the PDBs in `lib/`.** A script that lists what it takes
  from an install, or checks an install's contents, sees `.pdb` files it did
  not see before. A GCC or Clang build on Linux or macOS installs none.
- **A live CHECK under the name of one the model declares is the model's.**
  Where it says something else, the next run replaces it, though another
  CHECK on the table already enforced the model's rule and the run sent
  nothing before. A CHECK under any other name is left alone, as it was.
  Splitting a compound CHECK in two, one keeping the name, or joining two
  into the one under the name, is a replacement once; the CHECK the model
  stops naming when two are joined stays, until it is retired.
- **On MariaDB, a column's CHECK written beside it is the model's column
  CHECK.** Where the model gives the column a rule of its own and it is
  another, the next run replaces the live one, which was kept beside the
  model's before. A column the model gives no CHECK keeps its live one.
- **On SQLite, a column holding two unnamed CHECKs is left as it is.** Neither
  is taken for the model's column CHECK redefined; where the model's rule is
  another, it is added in the rebuild, which names the old ones it would lose
  and is destructive.
- **`verify_schema()` and `ensure_schema()` may make a temporary table** on
  the MySQL family, `__schemata_check_print`, and drop it in the same call,
  where a model CHECK under a live one's name reads as another rule. It
  needs the CREATE TEMPORARY TABLES privilege, and a transaction started
  `READ ONLY` (1792) refuses it on both servers. Without it, a CHECK the
  model spells in a shape only the server knows -- MariaDB's `LENGTH`,
  MySQL's `CAST` -- is reported as drift that is not there, and
  `ensure_schema()` replaces it on every run that diffs in full; the report
  says the server could not print the rule, and why. Nothing is refused for
  it. Where it can be asked, each such CHECK costs four statements -- drop,
  create, `SHOW CREATE TABLE`, drop -- on every `ensure_schema()` that diffs
  in full and every `verify_schema()`, for as long as the model spells it so;
  spell it as the server prints it to pay nothing.
- **`diff_schema()` called on a `read_schema()` snapshot asks no server.** A
  caller doing its own diff gets no server print, and such a CHECK reads as
  redefined there; `ensure_schema()` and `verify_schema()` are the calls
  that ask.
- **Nothing to rebuild beyond the usual.** The runtime library the archives
  ask for is as it was. `sch_core` defines one more internal function,
  `schemata::detail::vformat`, which the other archives call. It and
  `detail::format` (`src/core/format.h`, which is not installed) are internal:
  nothing in the public headers uses them, and a program has no reason to
  call them. The Debug archives are compiled `/Ob1` where they were `/Ob0`
  (with `SCHEMATA_DEBUG_INLINE` on), which a program linking them neither
  sees nor needs to match.
- **New public API (SCH-0033):** `SnapshotTable::canonical_checks`, a vector
  of the new `SnapshotCheckPrint` (`expression`, `printed`, `unprinted`), last
  among `SnapshotTable`'s members, so an initialiser written before it still
  means what it meant; and `replace_check_sql()` in `schemata/sql/ddl.h`.
  `SnapshotTable` grows, so code built against rc.16's headers is rebuilt
  against these.

## v0.1.0-rc.16 -- 2026-10-01

What the pilot measured on rc.15 (SCH-0028): its saves send a multi-row write
at every row count from 2 to 100, and a connection kept at most 16 of those
statements prepared, so five calls in six prepared and closed one. The 16 is
now an option of the statement cache, and stays its default.

And what it asked for next (SCH-0030): a write of "the rows that changed"
has a different row count on nearly every call, and no bound on statements
kept by row count answers that. A row count the cache does not keep is now
sent as chunks of a few fixed sizes that every row count shares, so such a
caller prepares about twenty statements and then none.

### Upgrading from rc.15

- **A connection whose row counts fit the bound sends what it sent, in a
  statement cache of any size.**
  `StatementCacheOptions::max_partial_bulk_statements` is 16 by default,
  which is rc.15's number under a name, and half the cache still bounds it
  where that is fewer: that many row counts are kept as they were, each
  prepared on its first call and one Execute after.
- **A connection with more distinct row counts than that sends something
  else for the ones past it**, on MySQL and MariaDB in a statement cache
  with 24 places beyond the bound -- `max_statements` of 40 or more at the
  default of 16 (SCH-0030). rc.15 prepared a
  statement for the new count and closed the least recently sent of the
  sixteen. Now the sixteen kept stay, and the new count's rows go as
  chunks: statements of 16 rows times a power of two, largest first, then
  one of what is left under 16. What that changes for such a call:
  - no Prepare and no Close, once the chunk sizes are prepared; and two or
    three Executes where there was one;
  - **it is a call of several statements.** With no transaction open it
    sends `START TRANSACTION` and `COMMIT` around its chunks, where rc.15
    sent one statement alone; inside the caller's transaction, or one the
    server has open, it takes a savepoint. It is all or nothing either
    way, as before. Under `LOCK TABLES` that `START TRANSACTION` releases
    the locks, as it does for any call of several statements: set
    `autocommit = 0` before taking them to keep them. On a table that
    keeps no transactions (MyISAM, MEMORY) the rows of the chunks before a
    failure stay, where one statement left the rows ahead of the failing
    one;
  - the sixteen row counts kept are the first sixteen sent and then the
    ones sent most, not the last sixteen. A row count that is 16 of the
    connection's last 64 partial statements, and twice what the least sent
    of the kept ones is besides, takes that one's place; one whose count
    has stopped coming also gives up its place when the cache closes it
    for being idle (`max_idle`, 300 s by default);
  - **a row count that repeats, arrives after the sixteen places are
    taken, and is under a quarter of the connection's partial statements
    stays chunks**: about five commands a call, where rc.15 kept it at one
    by closing the least recently sent (and prepared on some four calls in
    ten doing it; the connection now prepares on none). Raise
    `max_partial_bulk_statements` to cover the row counts that repeat;
  - **the cache holds the chunk statements besides, and wants sizing for
    them**: 20 for a shape of eleven columns, 24 at the most, kept like any
    statement and not counted against the 16. Allow 24 places for each
    table written at varying row counts, on top of the row counts kept and
    your own queries. A connection composes one shape for every 24 places
    its cache has past the row counts it may keep -- one shape in a cache
    of 40, two in 64, four in 128, ten in 256, at the default bound -- and
    a shape past those is prepared and closed as in rc.15.

  To keep a row count one Execute, raise `max_partial_bulk_statements` to
  cover it. To have rc.15's commands back, use a statement cache under 40,
  or none.
- **`max_partial_bulk_statements = 0` means every partial statement is sent
  as chunks**, where chunks are sent; elsewhere it is prepared and closed on
  its own, as zero meant before.
- **A first sending in a statement cache that is already full, and a
  partial statement of more than 4,096 parameters, are sent as chunks too**
  where rc.15 prepared and closed them. The chunk statements take cache
  places as full statements do: the least recently used go for them.
- **SQLite, a statement cache without 24 places past the bound (under 40
  at the default), and the statement cache off are unchanged.**
- **`StatementCacheOptions` gains a member, at the end.** What initialises
  it by position or by name compiles and means what it did. Code that
  depends on its size or on its number of members -- a structured binding
  -- does not.

### The partial statements kept are an option (SCH-0028)

- **`StatementCacheOptions::max_partial_bulk_statements`** is the most
  statements short of a full one that `insert_many()`, `upsert_many()`,
  `insert_rows()` and `upsert_rows()` keep prepared on a connection at once.
  Each row count is a statement of its own, so it is the number of row counts
  a connection can repeat at one Execute each: past it a new row count is
  sent as chunks (SCH-0030, below) or, where chunks are not sent, takes the
  place of the least recently sent of the others. Set it where the rest
  of the cache's options are set: `Connection::set_statement_cache()` for one
  connection, `PoolOptions::statement_cache` for every connection a pool
  opens.
- **Still bounded by half the cache.** Whatever is asked, no more than half
  of `max_statements` are kept, so 128 asks for a cache of 256; and one
  binding more than 4,096 parameters is not kept, as before. Each one kept is
  a prepared statement on the server, counted against its
  `max_prepared_stmt_count` like any the cache holds.
- **Zero keeps none under its own row count.** Every partial statement is
  then sent as chunks or, where chunks are not sent, prepared and closed on
  its own as in rc.14; full statements are still kept.
- **Changed on a live connection, it holds from the next multi-row write.**
  `set_statement_cache()` closes nothing for it: at the connection's next
  write with a partial statement, a lowered number closes the least recently
  sent beyond it, and a raised one lets more be kept from then on.
- **What is remembered grows with it.** In a full cache a partial statement
  is kept the second time it is sent, which takes the connection remembering
  it between. It remembered the last 64 not kept; it now remembers twice as
  many as it may keep where that is more, so that ninety-nine row counts sent
  in turn through a full cache are each still remembered when they come back.
  A hash each, eight bytes.
- **Measured** (Release, MSVC, MySQL 8.4.8 on loopback; 1,000 calls of
  begin, `upsert_rows` of N rows, commit, N uniform in 2 to 100 in a fixed
  sequence that takes all ninety-nine values, a table of eleven BIGINT
  columns, statement cache of 256; least, median and most of nine runs after
  a first one, two series of each; nearly all of a call here is the commit;
  taken before the chunks of SCH-0030, which replace the Prepare and the
  Close of the row at 16 with Executes -- see the table below for that):

  | `max_partial_bulk_statements` | ms for 1,000 calls | commands a call |
  |---|---|---|
  | 16, the default | 2623 / 2699 / 2806 and 2743 / 2773 / 2878 | 4.66 (begin, Execute, commit; a Prepare and a Close on 830 calls of 1,000) |
  | 128 | 2128 / 2223 / 2345 and 2206 / 2283 / 2404 | 3.00 (begin, Execute, commit) |
  | statements prepared by hand, one a row count | 2122 / 2215 / 2314 | 3.00 |

  Commands were counted in `performance_schema` from a second connection. In
  the tests, on the wire: ninety-nine row counts a round at 128 are 99
  Prepares in the first round and none after; in a cache already full of 256
  other statements, none from the third round. At 16 they were 99 Prepares
  and 99 Closes every round, and with the chunks are 19 Prepares in the
  first round and none after.
- **Not covered:** every statement here was run on MySQL 8.4 and SQLite.
  MariaDB shares the code and the tests, and none was run against one.

### A row count that is not kept is sent as chunks (SCH-0030)

- **What is sent.** On MySQL and MariaDB, with a statement cache of 40
  statements or more at the default bound (24 places past the row counts
  it may keep), a statement short of a full one that the cache will
  not keep under its own row count is sent as statements of fixed sizes,
  largest first: 16 rows times a power of two, none binding more than 4,096
  parameters, then the rows left under 16 as one statement. 200 rows of
  eleven columns are 128, 64 and 8; 139 are 128 and 11. Each size has one
  SQL text whatever the call, kept in the cache as a full statement is and
  not counted against `max_partial_bulk_statements`.
- **When.** Where rc.15 prepared a statement and closed it: the bound on
  row counts kept reached, or set to zero; a first sending in a cache
  already full; more than 4,096 parameters. A row count already kept, or
  one the bound has room for, is its own statement and one Execute, as
  before -- so a caller whose row count repeats is unchanged from its first
  call. The rows left over from a call past the cut are composed by the
  same rule, inside the transaction the call already has.
- **Each part fits what cut the statement.** A part is never larger than
  the statement it stands for, so `max_rows_per_statement`, the parameter
  limit and the packet hold for each. One past 4,096 parameters, under a
  `max_rows_per_statement` set above the default, repeats the largest size.
- **All or nothing, as a call of several statements is.** A transaction of
  the call's own, or a savepoint in the caller's or in one the server has
  open, by the same code as before; a row the server refuses in a late
  chunk leaves none of the earlier ones. The count returned is the sum of
  the statements', which is what one statement returned. A row count of 1
  to 15, or exactly a chunk size, is one statement and is sent alone.
- **A small cache is left alone.** The sizes come to 24 statements at the
  most for a shape, so in a statement cache without 24 places past the row
  counts it may keep -- `min(max_statements / 2,
  max_partial_bulk_statements) + 24 > max_statements`, which is under 40 at
  the default bound -- nothing is composed and the rule is rc.15's, the
  number of row counts kept included. Twelve and sixteen row counts in
  turn, in caches of 32 and 36, are one Execute a call (in the tests).
- **As many shapes as the cache has room for.** A connection composes one
  shape -- a table, its columns and a kind of write -- for every 24 places
  its cache has beside the row counts it may keep. A shape past those is
  left rc.15's rule, and takes a composed shape's place once that one has
  gone 256 partial statements without being composed. Four tables written
  at 1 to 200 rows in turn, in the tests: in a cache of 40 the one composed
  prepares nothing and the four together no more than in a cache of 39; in
  a cache of 64, two prepare nothing; in one of 128, all four.
- **The kept places go to the row counts sent most.** A row count that
  arrives after the bound is full is sent as chunks, and the connection
  counts it among its last 64 partial statements: at 16 of them, and twice
  what the least sent of the kept ones is besides, it takes that one's
  place and is one Execute from then on. Fifteen row counts sent once and
  then a hundred rows every call: chunks for 17 calls, kept on the 18th
  (in the tests, on the wire). Row counts that take turns do not reach
  the 16 -- 21 drawn at random at the default bound, and 200, were no
  Prepare and no Close in a thousand calls each.
- **Why not keep a statement a row count:** a prepared multi-row statement
  costs MySQL 8.4 about 8 KiB a row of eleven columns -- 0.9 MiB for a
  hundred rows, 3.1 MiB for 372 -- and one for every count from 1 to 200
  came to 157 MiB a connection. The 19 chunk sizes those row counts use are
  about 3 MiB, and the 20 the shape has to the cut about 5 (measured,
  `performance_schema` memory by thread; the last two figures derived from
  the per-row one).
- **Measured** (Release, MSVC, MySQL 8.4.8 on loopback; 1,000 `upsert_rows`
  calls of a table of eleven BIGINT columns, the row count uniform in a
  fixed sequence; statement cache of 256, default bound; least, median and
  most of five runs after a first, two series; against raw libmysql with
  one statement a row count prepared and kept by hand):

  | row counts | around each call | raw libmysql, ms | now, ms | commands a call, raw / now |
  |---|---|---|---|---|
  | 1 to 200 | begin, commit | 2665 / 2972 / 3669 and 2807 / 2840 / 3138 | 3259 / 3391 / 3485 and 3287 / 3389 / 3446 | 3.00 / 6.07 |
  | 1 to 200 | nothing | 2630 / 2718 / 2757 and 2637 / 2740 / 2797 | 3203 / 3261 / 3304 and 3117 / 3158 / 3269 | 1.00 / 4.07 |
  | 1 to 200 | one transaction for all 1,000 | 1731 / 1788 / 1855 and 1814 / 1845 / 1915 | 2126 / 2276 / 2395 and 2098 / 2199 / 2376 | 1.00 / 4.07 |
  | 30 to 50 | begin, commit | 1785 / 1893 / 1915 and 1891 / 1902 / 1982 | 1986 / 2031 / 2092 and 2151 / 2182 / 2324 | 3.00 / 3.62 |
  | 30 to 50 | nothing | 1749 / 1785 / 1936 and 1817 / 1918 / 1963 | 1955 / 2070 / 2116 and 1901 / 2065 / 2098 | 1.00 / 1.62 |
  | 30 to 50 | one transaction for all 1,000 | 764 / 789 / 875 and 789 / 844 / 858 | 899 / 937 / 970 and 907 / 924 / 1092 | 1.00 / 1.62 |
  | 100 every call | begin, commit | 2790 / 2820 / 2863 | 2855 / 2947 / 3248 | 3.00 / 3.00 |

  No Prepare after the first run in any row; in the first, 35 statements
  for 1 to 200 (16 row counts and 19 chunk sizes) where raw prepared 198,
  and 21 for 30 to 50. For 1 to 200 a call is 2.45 Executes and, on four
  calls in five, a savepoint pair or a `START TRANSACTION` and `COMMIT`;
  for 30 to 50, 1.21 Executes and the pair on one call in five. The gap to
  raw is those commands -- a round trip is 0.084 ms here, so about 0.26 ms
  of the 0.4 ms a call -- and the rest is the server's own cost of running
  two or three statements for one (0.10 to 0.15 ms a call more statement
  time by its own count). rc.15 at the same settings was 0.92 Prepares a
  call and 4.83 commands for 1 to 200. Times on this machine moved by up
  to 30% between sessions; the two series here were taken in one.

  And two mixes, taken later and on a noisier machine, so read the
  commands and not the times (same settings; min / median / max ms of five
  runs, two series):

  | rows a call | around each call | raw libmysql, ms | now, ms | commands a call, raw / now |
  |---|---|---|---|---|
  | 16 row counts once, then 100 every call | begin, commit | 3480 / 3794 / 4266 and 4068 / 4123 / 4215 | 3997 / 4175 / 4378 and 3771 / 3837 / 4044 | 3.00 / 3.00 |
  | the same | nothing | 3282 / 3490 / 3610 and 3126 / 3306 / 3576 | 3203 / 3622 / 3819 and 3271 / 3528 / 3573 | 1.00 / 1.00 |
  | 30 to 50 and 100 by turns | begin, commit | 2804 / 2887 / 2976 and 2339 / 2558 / 3013 | 2892 / 3135 / 3520 and 2576 / 2706 / 3076 | 3.00 / 3.39 |
  | the same | nothing | 2280 / 2311 / 2588 and 2281 / 2526 / 2837 | 2341 / 2675 / 2716 and 2498 / 2648 / 2770 | 1.00 / 1.39 |

  In the first the hundred rows were chunks for 17 calls of the first run
  and one Execute for every call after; before the kept places went to the
  row counts sent most, that mix was 5 commands a call for ever. In the
  second the hundred rows are kept from the start and the 21 other counts
  share the other fifteen places and the chunks: 1.14 Executes a call, no
  Prepare.

  In the tests, on the wire: every row count from 1 to 200 once a round, in
  a shuffled order, is no Prepare and no Close from the second round on,
  with and without the caller's transaction; and likewise 30 to 50.
- **Not done:** padding an upsert to a fixed size with repeats of its last
  row (one command, but it fires the table's triggers for each repeat and
  cannot be done to an insert); a single statement over `JSON_TABLE(?)`
  (silently NULL for a value of the wrong type unless every column says
  `ERROR ON ERROR`, and no faster); the values written into the SQL text.
- **Not covered:** MariaDB shares the code and the tests, and none was run
  against one.

## v0.1.0-rc.15 -- 2026-09-30

What the pilot asked for after rc.14 (SCH-0011): a migration file deleted
after a database ran it is noticed. An edit to an applied migration has always
been refused; a delete was not, because a recorded migration the list leaves
out is exactly what a baseline looks like, and `migrate()` accepts that by
design. The check is opt-in, and tells the two apart by the one thing that
does: whether a file still names the id.

And two faults the pilot met in one model change, on the MySQL family
(SCH-0014, SCH-0013): declaring an index over a foreign key's columns while
renaming the key failed the first `ensure_schema()` with the server's 1176,
and on a schema restored from a dump left a second index over the same
columns that nothing reported. Both come from the index standing under the
key's name, and one rule ends both: once the model covers a key, that index
is neither renamed nor kept.

And what the pilot measured on its write paths (SCH-0020, SCH-0021): a
multi-row write repeated in the same shape -- a row at a time in one place,
exactly a hundred rows a call in another -- prepared and closed its statement
on every call, and asked the server for `max_allowed_packet` each time besides.
With the statement cache on, a statement is now kept prepared by its shape;
with it on or off, the packet is asked for once. And a call of several
statements no longer begins a transaction on top of one the server already
has open.

### Upgrading from rc.14

- **Nothing changes for a caller who sets nothing.** `MigrateOptions::
  refuse_missing` is off by default, and off, `migrate()` is rc.14's: a
  recorded id the list leaves out is not looked at, `known_ids` is not read,
  no query is added and nothing new is refused. `migrations_from_directory()`
  keeps its signature and returns what it did.
- **`MigrationRefusal` gains an enumerator, `missing`.** It is raised only
  under `refuse_missing`, so no existing call can meet it; but a `switch` over
  `migration_history_error::kind()` that lists every enumerator and has no
  `default` is now one short, and warns (or, with warnings as errors, stops)
  where the compiler checks that. Add the case or a `default`.
- **`MigrateOptions` gains two members at its end,** `refuse_missing` and
  `known_ids`. Designated initializers and member assignment are unaffected.
- **`verify_schema()` can report an index it used to pass over** (MySQL
  family). An index named after a foreign key, not unique and over exactly the
  key's columns, was hidden from every comparison. Where the model's primary
  key or a declared index leads with those columns it is now reported, as a
  widening `drop_index`, until it is gone -- so a deploy gate on
  `verify_schema()` can fail on a schema rc.14 attested, until
  `ensure_schema()` has run. A schema the server built from the start, never
  dumped and restored, has no such index and sees no difference. A key nothing
  declared covers keeps its index, unreported, as before.
- **Every MySQL and MariaDB schema takes one full read on its first rc.15
  run.** The fingerprint's rules number moved from 3 to 4 on the MySQL family,
  because an index is compared now that was hidden, so no fingerprint rc.14
  recorded there matches and the first `ensure_schema()` reads the live schema
  instead of trusting the record. That read applies the drop where such an
  index exists, without `allow_destructive`; where none does it applies
  nothing, and either way it records the new fingerprint and every run after
  takes the fast path. It is a full read like any other: a schema changed out
  of band since its last one is found and handled as on any read.
- **SQLite fingerprints do not move.** SQLite keeps no index for a foreign
  key, is read and compared as it was, and stays at rules 3: no SQLite
  database is read again for this release.
- **A `create_index` operation's statement can be an `ALTER TABLE`** (MySQL
  family): `ALTER TABLE t ADD INDEX i (...), DROP INDEX <key's name>` where
  the index covers a foreign key that has one under its own name. The
  operation's kind, object and severity are what they were. Code that reads
  `SchemaOperation::statements` and expects `CREATE INDEX` there meets the
  other spelling.
- **A `drop_index` operation can be missing from a diff that drops an index,
  and a `create_index` can be destructive for a reason other than
  uniqueness** (MySQL family). Where the model drops the index a foreign key
  rests on and declares another over the key's columns, the two are one
  statement and one operation: the `create_index`, which takes the drop's
  severity -- destructive, for an index nobody declares -- and says both
  reasons in its description. Code that filters drift by kind, or counts
  drops, sees one operation where rc.14 gave two.

- **Nothing changes in what a multi-row write sends for a caller who sets
  nothing and opens its transactions through the connection**, but for one
  statement fewer (SCH-0020, SCH-0021). The statement
  cache is off by default, and with it off `insert_many()`, `upsert_many()`,
  `insert_rows()` and `upsert_rows()` cut a call into the same statements as
  rc.14 and prepare and close each as rc.14 did. The one difference:
  `SELECT @@max_allowed_packet` is sent once per session, not once per call,
  so every call after a session's first is a Prepare, an Execute and a Close
  fewer. Code that counts a connection's statements sees that. A caller who
  opens transactions as raw SQL, or runs at `autocommit = 0`, should read the
  last entry of this list.
- **With the statement cache on, a multi-row write on MySQL or MariaDB with
  no `max_rows_per_statement` is cut to 4,096 parameters a statement**
  (SCH-0021), where rc.14 sent as many rows as 65,535 parameters and the
  packet allowed. A call between the two -- 373 to 5,957 rows of eleven
  columns, say -- was one statement and is now several, in a transaction of
  the call's own or under its savepoint in the caller's: what a call past the
  parameter limit always was. The rows written and the count returned are the
  same, the call is all or nothing on a table that keeps transactions, and on
  one that keeps none (MyISAM, MEMORY) the rows ahead of the one that failed
  stay, all as before. What differs: the server sees more, smaller statements
  -- thirteen for 4,684 rows of eleven columns -- and a call of that size made
  with no transaction open now sends `START TRANSACTION` and `COMMIT` around
  them, as any call of several statements does. Under `LOCK TABLES` that
  releases the locks; see the last entry of this list. Set
  `max_rows_per_statement` to 65535 for rc.14's cut; any value is honoured up
  to the parameter limit. SQLite is cut as it was, cache on or off.
- **With the statement cache on, a multi-row write can leave statements in it
  that rc.14 did not** (SCH-0020, SCH-0021): the ones short of a full
  statement. Each is a server-side prepared statement, counted against the
  server's `max_prepared_stmt_count` like any the cache holds. There are at
  most 16 a connection and at most half of
  `StatementCacheOptions::max_statements`, and in a cache already full one
  takes another statement's place only when it is sent a second time.
  `SELECT @@max_allowed_packet` no longer takes a place in the cache.
- **A multi-row write of several statements joins a transaction the server
  has open, where rc.14 began one on top of it** (found in review of
  SCH-0021). This is for a caller who opens transactions behind the
  connection's count: `START TRANSACTION` sent through `execute()`, or a
  session at `autocommit = 0`. rc.14's `START TRANSACTION` committed that
  caller's pending work, and its `COMMIT` the call's rows, whatever the caller
  did next; now neither is sent, and the rows wait for the caller's own
  COMMIT or ROLLBACK. A caller who relied on the call committing must commit.
  On SQLite the same call was refused (`cannot start a transaction within a
  transaction`) and now runs. Not changed, because the server does not report
  them: under `LOCK TABLES` the call's `START TRANSACTION` still releases the
  locks (set `autocommit = 0` before taking them to keep them), and in a
  session at `autocommit = 0` with nothing pending the call still commits its
  own rows.

### A deleted migration file is noticed (SCH-0011)

- **`MigrateOptions::refuse_missing`** refuses a database that has recorded a
  migration nothing given names. Every row of `__schemata_migrations` must
  then be named by a migration in the list or by an id in
  **`MigrateOptions::known_ids`**; one that is neither raises
  `migration_history_error` of kind **`MigrationRefusal::missing`**, before
  anything runs. Without it, deleting `0004_x.sql` after it ran leaves a
  database holding what the file did and a source tree that no longer builds
  it, and every run reports nothing pending.
- **A superseded file has to stay on disk for the check to pass.** A baseline
  takes the files before it out of the list, so the database that ran them has
  recorded ids the list does not hold -- the same shape as a delete. What
  tells them apart is the file still being there.
  **`list_migration_directory()`** (`<schemata/schema/migration_files.h>`)
  returns a `DirectoryListing { migrations, superseded }`: `migrations` is
  what `migrations_from_directory()` returns, and `superseded` is the ids of
  the files before the newest baseline, in order, which that call already
  listed and checked and then dropped. Pass `superseded` as `known_ids`:

      const auto listing =
          schemata::list_migration_directory(dir, db->dialect());
      schemata::MigrateOptions options;
      options.refuse_missing = true;
      options.known_ids      = listing.superseded;
      schemata::migrate(*db, listing.migrations, options);

  A recorded `0004_x` whose file is deleted is refused, naming it; with a
  newer baseline `0005_y.sql` and `0004_x.sql` still beside it nothing is
  refused; with `0004_x.sql` deleted beside the baseline it is refused again.
  So under the check a directory is append-only, a baseline included: delete a
  superseded file and every database that ran it is refused. A list squashed
  by hand passes the ids it replaced as `known_ids` itself.
- **`missing_migrations(connection, migrations, known_ids = {}, schema = {})`**
  is the same test as a read, beside `pending_migrations()`: the recorded
  migrations neither the list nor `known_ids` names, in id order, with nothing
  refused -- for a caller that would rather warn at start than stop. It
  returns `AppliedMigration` records rather than ids, because a missing
  migration is in nothing the caller holds: its row is all there is to say
  when it ran, whether it finished and who ran it. It takes a list, not a
  directory, so it serves a list built in code too. A read of the history
  alone: no lock, nothing created, `load_statements` never called.
- **Which id the refusal names.** The lowest recorded id nothing names; the
  message says how many more there are, and `missing_migrations()` returns
  them all.
- **A database ahead of the code is refused too.** One migrated by a newer
  build and started by an older has recorded ids above the older build's last,
  which nothing it has names. That is the rule and not a side effect: "missing"
  is a recorded id no known file names, wherever it sorts.
- **A dry run refuses, and so does every pass.** `dry_run` reports the same
  refusal a real run raises. Each pass of a phased startup is given the whole
  list, and the check is of the list, so `before_schema` and `after_schema`
  refuse alike. An empty list -- a directory emptied of its files -- is
  checked as well, where it otherwise returns at once; it still takes no lock
  and creates no history table.
- **Ids are compared byte for byte,** as the history is keyed. A `known_ids`
  entry that differs from a recorded id only in case does not name it -- on a
  filesystem that tells them apart they are two files -- and the message says
  that is what it found. A *listed* migration that never ran and differs from
  a recorded id only in case is still refused first, as `case_twin`.
- **A migration that stopped partway and is named by nothing is missing like
  any other,** and the message says it never finished: with no migration left
  to resume it, the statements it had left will never run.
- **Where it sits among the refusals.** After `case_twin`, before
  `out_of_order`: a file renumbered lower after it ran was reported as a new
  migration out of order and never as an old one gone; under the check it is
  `missing`, naming the id the database recorded.
- **No added round trip for a list that is not empty.** The check reads the
  history rows `migrate()` has already read. An empty list reads the history,
  which it otherwise would not.

### The index under a covered key's name goes (SCH-0014, SCH-0013)

MySQL family. InnoDB makes an index for a foreign key whose columns nothing
else leads with, and names it after the constraint. The reader takes any index
named as a key on its table for that one, and the differ hid it from every
comparison.

- **A key covered and renamed in one change failed the first run
  (SCH-0014).** The plan created the declared index, then renamed the key with
  `RENAME INDEX <old key name> TO <new key name>` to carry InnoDB's index
  along (R36, the rename in place). But InnoDB takes its own index away the
  moment another leads with the key's columns, so the rename named an index
  the statement before it had removed: `Key '...' doesn't exist in table`
  (MySQL 1176), the schema refused, the boot failed. A second run passed. Any
  schema the server had built itself met it.
- **On a dump-restored schema the same change left two indexes (SCH-0013).**
  `mysqldump` writes InnoDB's index out as an ordinary `KEY`, and restored it
  is one: it survives the `CREATE INDEX`, is renamed with the key, and stands
  beside the declared index for ever, hidden. An upgraded schema then carried
  an index a fresh build never has, and `verify_schema()` said they matched.
- **Nothing the server reports tells the two apart.** `SHOW CREATE TABLE`,
  `information_schema.STATISTICS` and `INNODB_INDEXES` give the same rows for
  both (measured on 8.4.8), so a plan made from one read cannot know which it
  has. It does not need to: **once the model covers a key -- its primary key
  or a declared index leads with the key's columns -- the index under the
  key's name is neither renamed nor kept.**
- **Where this run creates the covering index, the other goes in the same
  statement:** `ALTER TABLE t ADD INDEX <declared> (...), DROP INDEX <key's
  name>`, in place of the `CREATE INDEX`. The index is there when the
  statement starts, whichever kind it is, and the key is covered when it
  ends. The operation is still the `create_index`, at its own severity, and
  its description names the index that goes with it. The key's rename, later
  in the plan, then carries no `RENAME INDEX`.
- **Where the covering index is already live, a plain `DROP INDEX`,** as a
  `drop_index` operation of severity **widening**. No row, constraint or query
  result rests on the index: the key stays enforced on the declared one, which
  serves every lookup the other did. So `ensure_schema()` applies it without
  `allow_destructive`, and `verify_schema()` reports it until it is gone. This
  is the state rc.14 left a dump-restored schema in.
- **Where the run moves the primary key to lead with the key's columns, the
  index goes in that statement:** `ALTER TABLE t DROP PRIMARY KEY, ADD PRIMARY
  KEY (...), DROP INDEX <key's name>`. Moving the primary key there makes
  InnoDB take its own index away exactly as a `CREATE INDEX` does, so a key
  renamed in the same change met the same 1176, with the primary key already
  moved. It rides the `alter_primary_key` operation, which is destructive as
  it always was.
- **A query that names the index stops working.** `FORCE INDEX (<key's name>)`
  or `USE INDEX` naming an index that is gone is an error (MySQL 1176). The
  optimizer needs no telling -- the declared index serves the same lookups --
  but a hint written against the old name has to name the declared index
  instead. On a schema the server built, InnoDB removes that index by itself
  when the declared one is created, with or without this library.
- **An index the model drops from under a key, while declaring another over
  the key's columns, no longer leaves a third.** Dropping an index a key rests
  on is one statement that also adds an index under the key's name, so the key
  is never uncovered. With a declared index arriving for the same key,
  that left the replacement beside it -- the same redundant index, made by the
  plan. Now the key goes straight across, `ALTER TABLE t ADD INDEX <declared>
  (...), DROP INDEX <dropped>`, as the one `create_index` operation, which
  takes the drop's severity and says both reasons. Where the same run changes
  or drops a column the dropped index names, moves the primary key, or creates
  another index under the dropped one's name, or another schema holds a key
  onto the table, the replacement is still made first, and goes in the
  creating statement in its turn. Where what arrives to cover the key is the
  primary key, moved to lead with its columns, the replacement goes in the
  statement that moves it.
- **A replacement index is named for the key as the model has it
  (SCH-0025).** Where the model drops the index a key rests on and renames the
  key in the same run, and nothing arrives to cover it, the replacement was
  made under the key's old name. The rename names no index -- none stood under
  the old name when the plan was made -- so the replacement was left under a
  name no key carried: `verify_schema()` reported a destructive drop straight
  after a successful run, the server refused that drop (MySQL 1553), and the
  next changed model was refused until a run with `allow_destructive`
  replaced it. It is made under the model's name for the key, and is the
  key's own from the moment the rename runs; a run stopped between the two
  statements has only the rename left to do.
- **A prefix index is not a cover.** An index over the first characters of a
  column, under a declared index's name, matches it and backs no key; the
  key's own index beside it is left alone.
- **Only an index of the shape InnoDB makes:** not unique, over exactly the
  key's columns, and one the model declares no index under the name of.
  Anything else under a key's name stays hidden, as it was.
- **Unchanged:** a key nothing declared covers keeps its index, unreported; a
  key renamed with no covering index is still renamed with InnoDB's index in
  one statement; SQLite, which keeps no index for a key, is untouched.
- **Not covered:** every statement here was run on MySQL 8.4 alone. MariaDB
  is planned the same statements, and none was run against one.

### A repeated multi-row write is one Execute (SCH-0020, SCH-0021)

- **A statement is kept prepared by its shape.** With the connection's
  statement cache on, a statement of `insert_many()`, `upsert_many()`,
  `insert_rows()` or `upsert_rows()` is kept in it whatever its row count, on
  every engine. A statement's SQL is its shape -- the table and its schema,
  the columns, the kind of write and the number of rows -- so a call repeated
  in one shape is one Execute a statement: after its first call where the
  cache has a place free, after its second where the cache is full. rc.14 kept
  only a statement that was full (`max_rows_per_statement` rows, or as many
  as the parameter limit allowed), so a one-row call, a hundred-row call and
  any call that fit in one statement were a Prepare, an Execute and a Close
  every time.
- **A statement cut short takes another statement's place only by coming
  back.** A full statement has one text whatever the call; a statement cut
  short -- the last of a call, or the only one of a call that fits in a
  statement -- has a text for each row count, and a caller whose count varies
  would fill an LRU cache with statements nobody runs twice. So:
  - with a place free in the cache, one is kept at once;
  - with the cache full, one the connection has not sent before is prepared
    and closed on its own, as in rc.14, and remembered. Sent a second time it
    is kept as any statement is, and the cache's least recently used
    statement goes for it. The connection remembers the last 64 it sent and
    did not keep, by a hash each;
  - a connection keeps at most 16 of them at once, and at most half of
    `max_statements`: one in a cache of two or three, none in a cache of one.
    Past that, one that is kept takes the place of the least recently sent
    of the others, so a shape in use is never the one closed;
  - one binding more than 4,096 parameters is not kept.

  A caller whose row count never repeats therefore takes no statement's place
  in a full cache, and pays the Prepare and the Close it paid in rc.14. A
  shape that repeats costs a full cache one Prepare more than an empty one,
  then one Execute a call: one, two, three and four shapes repeating in a
  full cache of eight were each no Prepare from their third call on
  (measured). One the cache has since let go of, in a cache too small for
  what runs through it, earns its place again the same way.
- **`max_allowed_packet` is read once per session** and kept on the
  connection, whether the statement cache is on or not. rc.14 read it on every
  call: a round trip, through the cache where that was on and a Prepare, an
  Execute and a Close where it was off. What makes once enough: the session's
  value is read only. The server refuses `SET SESSION max_allowed_packet`
  (1621), and `SET GLOBAL max_allowed_packet` reaches only sessions started
  after it, so nothing sent through a connection changes what it read. It is
  kept across a `USE`, DDL and `clear_statement_cache()`, which cannot move
  it, and read again after `Connection::reset_session()` -- a pool's return,
  by default -- since the server's reset starts the session's variables from
  the globals as they are by then. A connection opened to replace a dead one
  reads its own. So a `SET GLOBAL` takes effect for this library where it
  takes effect for the server: at the next session.
- **With the statement cache on, a call with no `max_rows_per_statement` is
  cut to 4,096 parameters a statement on the MySQL family**: 372 rows of
  eleven columns, 2,048 of two, and always at least a row. One statement for
  the whole call was the fewest round trips, but its text belonged to that
  row count alone and the server's cost of preparing it grew with its
  parameters. Cut, every call shares its full statements whatever its size,
  and prepares at most its last. With the cache off nothing is kept, so
  nothing is gained by cutting, and the call is cut as in rc.14. SQLite,
  which prepares in the process, is left at its parameter limit.
- **A full statement is prepared once a call**, held across the statements
  that run it. With the statement cache off and a `max_rows_per_statement`
  that cuts a call into several full statements, rc.14 prepared and closed
  the same text for each.
- **Unchanged:** the SQL of each statement; the rows written and the count
  returned; what is refused before anything is sent; that a call of one
  statement sends it alone. A statement the engine refuses raises what it
  raised, and is closed rather than kept, as any cached statement is.
  `max_rows_per_statement`, where set, cuts as it did. Nothing is added to or
  removed from the public API.
- **Measured** (Release, MSVC, MySQL 8.4.8 on loopback, a table of eleven INT
  columns holding 4,684 rows, statement cache of 64; the range is the best of
  each of six rounds over two runs, rc.14 and this build alternating; the
  machine was not quiet, and differences under about 15% are noise):

  | cache on | rc.14 | now |
  |---|---|---|
  | 1,000 one-row `upsert_rows` calls in one transaction | 538-622 ms | 145-233 ms |
  | the same through one raw prepared statement | 201-241 ms | 154-221 ms |
  | 47 `upsert_rows` calls of 100 rows | 259-303 ms | 145-184 ms |
  | 4,684 rows in one `upsert_rows` call, default options | 228-248 ms | 114-145 ms |
  | the same with `max_rows_per_statement = 500` | 144-162 ms | 111-144 ms |

  Commands a call, counted in `performance_schema` from a second connection,
  from the second call on:

  | | rc.14 | now |
  |---|---|---|
  | one row, cache on, with room in it | 4 (Execute for the packet; Prepare, Execute, Close) | 1 (Execute) |
  | 100 rows, cache on | 4 | 1 |
  | 4,684 rows, default options, cache on | 4 | 15 (`START TRANSACTION`, 13 Executes, `COMMIT`; no Prepare) |
  | one row, cache off | 6 (Prepare, Execute, Close for the packet and again for the statement) | 3 (Prepare, Execute, Close) |
  | 100 rows, cache off | 6 | 3 |
  | 4,684 rows, default options, cache off | 6 | 3: one statement, as in rc.14 |
- **Not covered:** every statement here was run on MySQL 8.4 and SQLite.
  MariaDB shares the code and the tests, and none was run against one.

### A multi-row write joins a transaction the server has open (SCH-0021)

Found in review, and older than this release: it held for any call of several
statements in rc.14.

- **A call of several statements made while the server has a transaction
  open that the connection did not begin joins it, under a savepoint.** The
  connection's count of its transactions knows `begin()` and a `Context`
  scope. It does not know `START TRANSACTION` sent as raw SQL through
  `execute()`, nor the standing transaction of a session at `autocommit = 0`.
  rc.14 went by the count alone and sent `START TRANSACTION`, which on MySQL
  and MariaDB commits whatever is pending, and then `COMMIT`: the caller's
  earlier rows and the call's own were committed, and a `ROLLBACK` from the
  caller afterwards undid nothing. On SQLite the BEGIN was refused. The call
  now asks what the server last reported -- the status flags of the last
  packet, or SQLite's autocommit flag; no round trip, but for one straight
  after an error -- and where a transaction is open it runs under its
  `schemata_bulk_` savepoint, as it does inside the caller's own: released
  at the end with nothing committed, rolled back to on a failure, which
  takes the call's rows and leaves the caller's.
- **`LOCK TABLES` is not seen.** A lock is not a transaction and no status
  flag shows it, so under `LOCK TABLES` with no transaction open a call of
  several statements still sends `START TRANSACTION`, and the server releases
  the locks, as it does for any -- and as a `START TRANSACTION` of the
  caller's own would, or `Connection::begin()`. What keeps them, measured on
  MySQL 8.4: `SET autocommit = 0` before `LOCK TABLES`. A call of three
  statements then leaves the locks held, with a row pending or with none.
  Or keep such a call to one statement. Documented on `BulkOptions`, and
  both pinned by a test.
- **Nor is `autocommit = 0` with nothing pending.** The server opens that
  session's transaction with the first statement that needs one, and reports
  none before it. A call of several statements made there begins and commits
  its own, and its rows are committed whatever the caller sends next. With
  a row written and pending, the transaction is reported, and joined.
- **A call of one statement is as it was:** sent alone, in whatever the
  session has open.

## v0.1.0-rc.14 -- 2026-09-30

What the pilot asked for after rc.13, R44, and what its review found: the model
properties that only some engines emit -- a STRICT table, a collation mapping
and the tables' default collation, and on SQLite a column's integer width,
`real32`, a date's type, a timestamp's digits and a blob's length and padding
-- are hashed into the fingerprint only on the engines that are given them, so
changing one no longer costs the others a read of their live schema. rc.13
joins the upgrade baselines.

### Upgrading from rc.13

- **A recorded fingerprint moves where the model uses what is now left out.**
  That is a database whose model marks a table `strict()` (on the MySQL
  family), maps a collation alias for another engine than its own, or (on
  SQLite) sets a `default_collation()`. A MariaDB mapping is another engine's
  on MySQL and a MySQL one is on MariaDB, so a model that maps an alias for
  both servers -- as one that runs on both has to, and as every model that
  sets a `default_collation()` does -- moves on both. On SQLite alone, it is
  also a database whose model has a column typed `int8`, `int16`, `int32`,
  `uint8`, `uint16`, `uint32`, `real32` or `date`, a timestamp with a
  `precision()`, or a blob with a `max_length()` or `fixed_length()`: those
  types now hash as the one SQLite cannot tell them from (`int64`, `uint64`,
  `real`, `timestamp`), and the precision, length and padding not at all.
  Such a database takes one full live-schema read and one `__schemata_meta`
  rewrite on the first rc.14 run -- about 0.3 s per schema on the pilot's
  server -- and the fast path every run after. Every other database keeps its
  fingerprint and its fast path from the first run. The rules the schema is
  read and compared by did not change, so the rules number stays at 3.
- **That one read is a full one.** It runs the differ like any other read:
  a database still in line with the model has nothing applied, but one
  changed out of band since its last read is found and handled as it would be
  on any read -- healed where `ensure_schema()` heals, and refused where the
  change it needs is destructive and `allow_destructive` is not set.
- **`Model::fingerprint()` takes a `Dialect`,** and the no-argument form is
  gone: `model.fingerprint(connection.dialect())`, or an explicit
  `Dialect::mysql` where there is no connection to ask. A property can be
  left out where it is not emitted only if the hash is told which engine it
  is for, and the one call inside `ensure_schema()` already had it.
  The two spellings are not carried side by side, because before 1.0 the one
  right spelling is cheaper than the second one forever.
- **One model can now hash differently on two engines.** That costs nothing:
  a fingerprint is recorded in the database it was computed for and only ever
  compared with that database's own record. A model bound into two
  environments of the same engine still hashes alike in both.

### Properties hashed only where they are emitted (R44)

- **`Table::strict` is hashed on SQLite alone.** `) STRICT` is emitted nowhere
  else, the rebuild that makes a table STRICT is SQLite's, and the guard that
  refuses one returns at once on the MySQL family. Marking a table `strict()`
  therefore leaves a MySQL database's fingerprint where it was.
- **A `collation()` mapping is hashed on the dialect it names alone.**
  `Collations::find` matches the dialect as well as the alias, so an entry for
  another engine can never become a `COLLATE` clause here. Declaring what "ci"
  means on SQLite is not a change a MySQL database has any way of seeing.
- **`default_collation()` is hashed on the MySQL family alone.** SQLite has no
  table default and ignores it, so naming one moves nothing there.
- **On SQLite, a column is hashed as SQLite is given it.** Every signed
  integer width is `INTEGER` there, STRICT or not, and so is every unsigned
  one, with a `CHECK (col >= 0)` that depends on the signedness and never the
  width: a type hashes as its signedness, not its width. `real32` and `real`
  are both `REAL`, and a date and a timestamp are both `TEXT`, so each pair
  hashes as one. A timestamp's precision (`TEXT` has none, and the on-update
  trigger writes all six digits) and a blob's `max_length()` and
  `fixed_length()` (a bare `BLOB`) are not hashed there at all. The differ
  already folded or skipped every one of these on SQLite, so widening an
  `int32` to an `int64` never had anything to apply there, and now costs no
  read either.
- **Everything else stays hashed on every engine,** including the ones that
  look dialect-specific and are not: `on_update_now()` reaches MySQL as `ON
  UPDATE CURRENT_TIMESTAMP` and SQLite as a trigger, `one_of()` as an `ENUM`
  and as a `CHECK ... IN`, a text column's `max_length()` and
  `fixed_length()` as `VARCHAR(n)` or `CHAR(n)` on both, `precision`/`scale`
  as `DECIMAL(p,s)` on both, and a `boolean`, `INTEGER` on SQLite, is not an
  integer to the emitter there. A gate that is wrong in the other direction
  silently skips a migration, which is a worse bargain than the read this
  change is about.

## v0.1.0-rc.13 -- 2026-09-30

What the pilot asked for after rc.12: R32 and its addendum, R33 and R34 --
Schemata owning the reads and writes the pilot's facade built as text, by
table and column name, into a named schema, with every name quoted, every
value bound and every statement through the statement cache. The new calls are
in `<schemata/query/rows.h>`, included by `<schemata/schemata.h>`. And R38, a
copy of the schema before a destructive change, made inside `ensure_schema()`'s
lock; R40, a deadlock's own type; R41, two validation rules to opt into; R39,
migrations loaded from a directory of `.sql` files; R42, a table the model
retires; M1 and M2, from review, the hash Schemata records named for what it
is, and what of Schemata's own tables a reader outside it may rely on. rc.12
joins the upgrade baselines.

### Upgrading from rc.12

- **`BulkOptions` is a `TableTarget`.** Its `schema` and `schema_bindings`
  moved into the new base `TableTarget` (`<schemata/query/table_target.h>`),
  which `ReadOptions` and the writes by name share. `options.schema = ...`
  compiles and means what it did. A brace initializer of `BulkOptions` that
  gave its members by position now starts with the base. One designating them
  (`{.max_rows_per_statement = 4}`) still compiles, and GCC's
  `-Wmissing-field-initializers` warns of the base it leaves out -- but **one
  naming `.schema` or `.schema_bindings` no longer compiles**: a designator
  names a member of the class itself, and those two are the base's now. Assign
  them after construction (`BulkOptions o; o.schema = "world";`), as every
  example in the README and the documentation already does.
- **A driver or caller built outside this tree needs a rebuild** (no ABI
  promise before 1.0). `driver::Statement` gains three virtuals with defaults
  -- `get_text_view()`, `get_blob_view()` and `cell_kind()` -- and two private
  members the defaults keep their copies in; `driver::Connection` gains the
  virtual `matched_rows()`, `affected_rows()` by default, and the virtual
  `warning_count()`, nothing by default. A driver of one's own compiles as it
  is, and is best given its own `get_text_view()`: the default copies. **A
  driver built as a binary against the rc.12 headers must be rebuilt**, not
  only relinked: the virtuals added to `Statement` and `Connection` change
  their vtables, and a driver compiled before them would be called through
  the wrong slots.
- **`DiffOptions` gains `backup_schema` and `backup`, and `EnsureResult`
  `backup_schema`**, each last and initialised, so an initializer written
  before them means what it did. Both default to no copy.
- **`verify_schema()` gains a trailing `ValidateOptions` argument**, and
  `Context::verify_schema()` with it, defaulted; `DiffOptions` gains
  `validation`, last and initialised; `Model::validate()` gains an overload
  taking `ValidateOptions`. A call written before means what it did.
- **No recorded fingerprint or content hash moves.** `Model` gains
  `retire_table()` and a member to hold it, hashed only where a model retires
  something: the first retirement a model adds has the next run read the
  database once, and the drop it makes is destructive, taken under
  `allow_destructive`. `detail::Fnv1a` is unchanged (M1), and is not the
  standard FNV-1a 64: a project moving from a loader of its own to
  `migrations_from_directory()` keeps the content hashes it recorded only by
  hashing as that loader did -- `DirectoryOptions::hash = FileHash::fnv1a64`
  for the standard FNV-1a 64, or `DirectoryOptions::hash_function` -- and
  otherwise has every migration it ran refused as edited.
- **`<schemata/schemata.h>` declares more names in `schemata`**, and now
  includes `<filesystem>`: the reads and writes by name (`select_rows()`,
  `for_each_row()`, `count_rows()`, `max_of()`, `insert_row()`,
  `update_rows()`, `delete_rows()`), `RowFilter` and the namespace `where`,
  `RowSet`, `RowView`, `ReadOptions`, `OrderBy`, `ColumnValues` and
  `TableTarget`; `migrations_from_directory()`, `DirectoryOptions` and
  `FileHash`; `copy_schema()` and `CopySchemaResult`; `ValidateOptions`;
  `deadlock`. Code that says `using namespace schemata;` beside a name of its
  own among them -- a `where` of its own, say -- names it qualified now.
- **A backup is strict, and some schemas cannot have one.**
  `DiffOptions::backup_schema` and `backup`, and `copy_schema()`, refuse before
  creating anything a table of an engine outside InnoDB, MyISAM, Aria, MEMORY
  and ARCHIVE, and a MariaDB system-versioned table; and write under
  `STRICT_ALL_TABLES`, so a value the copy cannot hold as it was fails it
  rather than be truncated. A row holding an ENUM's error value is copied only
  through a driver that counts its warnings: one of one's own that keeps
  `Connection::warning_count()`'s default fails the copy of such a schema,
  saying so -- give it one. A backup that fails stops the run with nothing
  applied.
- **A deadlock is a `deadlock`** (R40), where it was a plain `query_error`.
  It derives from `query_error`, so code catching that still catches it;
  `native_code()` is still 1213 and `sqlstate()` 40001, so code testing those
  still works. Code that means to treat a deadlock apart can catch `deadlock`
  ahead of `query_error` now. `database_error` gains the virtual
  `retryable()`.

### Reads by name (R32)

- **`select_rows(connection, [model,] table, columns, filter, ReadOptions)`**
  reads the columns named of the rows a `RowFilter` matches, into a `RowSet`:
  the column names and a row of `Value`s per row. `ReadOptions` is a
  `TableTarget` -- `schema` and `schema_bindings`, resolved, checked and
  remembered as a bulk write's are -- with `order_by` (a list of `OrderBy`,
  `OrderBy::asc("c")` and `OrderBy::desc("c")`), `limit` and `offset`, each
  bound. With a model that holds the table, empty `columns` is every mapped
  column in model order, the default order is the primary key ascending, a
  column the model does not map is refused, and values are typed as the model
  types them. Without one, `columns` must be named -- no `SELECT *` -- no
  `ORDER BY` is sent unless asked, and each value is what the engine hands
  back (`driver::CellKind`): an integer as `int64_t`, an unsigned one above
  that range as `uint64_t`, a double, text, a blob for a binary string or a
  BLOB; on the servers a DECIMAL, a date, a JSON document as their text.
- **`where::`** builds a `RowFilter` by column name, separate from the entity
  builder's `Predicate`: `eq`, `ne`, `lt`, `le`, `gt`, `ge` against a value;
  `in` over a list, where no values match no row (`1 = 0`, never `IN ()`);
  `is_null`, `is_not_null`; `starts_with`; `all()`; and `&&`, `||`, `!` (`NOT
  (...)`, always parenthesised, so `HIGH_NOT_PRECEDENCE` cannot misread it). A
  comparison with NULL or NaN, and a NULL in an `in` list, is refused with
  `query_build_error` as the filter is built.
- **`where::starts_with(column, prefix)`** sends `column LIKE ? ESCAPE '!'`,
  bound to the prefix with `!`, `%` and `_` escaped and a `%` after, so the
  prefix is taken literally on every engine and under `NO_BACKSLASH_ESCAPES`.
  On MySQL a prefix on an indexed column is read as a range of the index
  (checked with `EXPLAIN`, on both servers). It compares as each engine's
  `LIKE` does: under the column's collation on the servers, and on SQLite
  ASCII letters without regard to case, every other character exactly. The
  escaping is byte by byte, exact in UTF-8 -- the library connects in
  `utf8mb4` unless `MySqlOptions::charset` names another set -- and in any
  single-byte set; under sjis, cp932, gbk or big5, where a character's second
  byte can be `_`, a prefix holding such a character is split by its escape.
- **A filter built in a loop is one node.** `&&` over two filters that are
  already `&&` -- and `||` over two `||` -- merges their operands into one
  n-ary node, appending in place where nothing has appended to the left one
  since, so `f = f || where::eq(...)` two hundred thousand times is one node of
  two hundred thousand operands, built in linear time; writing it as SQL,
  checking its columns and freeing it recurse no deeper than the operators
  alternate. A binary tree, as first written, overflowed the stack on all
  three. `RowFilterNode`'s `lhs` and `rhs` are replaced by `operands` and
  `operand_count` (it is in `detail`). An operator node from which the left
  filter's list is reached -- `a || !a`, `a || (a && z)` -- would make the list
  it joins hold itself, a `shared_ptr` cycle never freed, so adding one copies.
  A node keeps alive what later builds appended past its
  count; one built over a node whose list is more than twice its count holds a
  copy of that node with only its own operands.
- **A read or write binding more parameters than the connection takes is
  refused as it is built** -- `query_build_error` naming the count and the
  connection's `max_parameters()` (32766 on SQLite from 3.32, 65,535 on the
  servers) -- rather than by the engine once sent. Each value of an `in()` list
  is a parameter, and each length of list is a statement text of its own in
  the statement cache.
- **`count_rows()`** counts the rows a filter matches; **`max_of()`** returns
  the largest value of a column among them, typed as `select_rows()` types it,
  and a null `Value` where no row matched or every one held NULL.

### Cheap text and streaming reads (R33)

- **`for_each_row(connection, [model,] table, columns, filter, ReadOptions,
  fn)`** reads as `select_rows()` does, one row at a time, into `fn(const
  RowView&)`, returning the rows handed over. `fn` returns `bool` -- false
  stops, and no row after is read -- or nothing. A `RowView` reads the
  statement's current row in place by position (`column_index()` finds one by
  name, once): `is_null()`, `get_int64()`, `get_double()`, `get_text()` and
  `get_blob()` as views, and `get_value()` for a `Value`; nothing is copied
  that is not asked for. On MySQL 8.4, 6,600 cells (275 rows, 12 integer and
  12 short text columns) read in about 0.90 ms with `select_rows()` and 0.55
  ms with `for_each_row()` reading views, in a Release build; 9.1 ms and
  0.95 ms in a Debug build. `fn` may be a function named as itself --
  `for_each_row(db, "t", cols, {}, {}, on_row)` -- which is decayed to a
  pointer first; a function type has no object to take the address of, and
  GCC refused it.
- **`driver::Statement::get_text_view(i)`** and **`get_blob_view(i)`** return a
  column's text and bytes without a copy, valid until the next `step()`,
  `reset()` or the statement's destruction -- for a statement lent by the
  cache, until it is given back. SQLite's is the engine's own text;
  the MySQL family's the buffer the row was fetched into, and for a number
  column a buffer of the statement's own it is formatted into -- once per row,
  so a second read of the column leaves the first view as it was (formatted
  again, a 20-digit BIGINT or `0.30000000000000004` freed the buffer the first
  view pointed into). On SQLite a BLOB's view is terminated before it is lent,
  so a text view or `get_string()` of the same column after it no longer moves
  the bytes from under it; and `is_null()` and `cell_kind()` answer for the
  value as the row held it, where a BLOB read as text had reported TEXT. The
  defaults, for a driver without its own, are sized to every column at once,
  keep a column's copy while it reads the same, and refuse an index outside
  the columns with `std::out_of_range` rather than reading past the end.
  **`Statement::cell_kind(i)`** says what the current row holds in a column.
- **`Value::take() &&`, `take_text() &&` and `take_blob() &&`** move what a
  value holds out -- a string's or a blob's buffer as it is -- and leave it
  null: `std::move(row[1]).take_text()`.

### Writes by name (R34)

- **`update_rows(connection, [model,] table, set, filter, TableTarget)`**
  assigns ordered column-value pairs (`ColumnValues`) to the rows a filter
  matches and returns the rows **matched**, a row already holding the values
  included, on every engine and with or without `MySqlOptions::found_rows`:
  SQLite's `sqlite3_changes()` counts that way, and on the servers the new
  **`Connection::matched_rows()`** reads the UPDATE's info line (`Rows matched:
  N  Changed: M  Warnings: W`) with `mysql_info()`, for a prepared statement
  as for `execute()`. `affected_rows()` is unchanged.
- **`delete_rows(connection, [model,] table, filter, TableTarget)`** returns
  the rows deleted from its own table; rows `ON DELETE CASCADE` deletes
  elsewhere are not counted, on either family.
- **An update or delete given an empty filter is refused** with
  `query_build_error`, nothing sent, so a filter built up to nothing does not
  reach every row; `where::all()` is how to mean every row.
- **`insert_row(connection, [model,] table, columns, values, TableTarget)`**
  inserts one row -- with no columns, a row of defaults -- and returns the
  generated key where the table has a column the engine fills: an
  AUTO_INCREMENT column on the servers (`mysql_insert_id()`), an INTEGER
  PRIMARY KEY rowid alias on SQLite (not `BIGINT`, `DESC`, a composite key or
  a `WITHOUT ROWID` table); the value written where the caller wrote the key;
  nothing for a table without one. The column comes from the model where it
  holds the table, and otherwise from `SHOW COLUMNS` or `PRAGMA table_info` and
  `index_list`, asked once per connection, table and target schema, and
  forgotten with the unique keys `upsert_rows()` reads.
- Every read and write by name takes the same `TableTarget` as a bulk write:
  from a session defaulted to `information_schema` (the pilot's), each reaches
  the schema named with no `USE`, `DATABASE()` answers the same afterwards,
  and the statement cache keeps what it held -- the pilot's acceptance, pinned
  on both servers. A schema on SQLite is refused as for a bulk write.
- `Context` forwards each: `select_rows()`, `for_each_row()`, `count_rows()`,
  `max_of()`, `insert_row()`, `update_rows()` and `delete_rows()`, with its
  model.
- Every table and column name these take -- the table, the columns read,
  written or assigned, `max_of()`'s column, every column a filter or an order
  names -- is on the list of caller-supplied identifiers
  (`<schemata/core/identifier.h>`, D8): quoted by `quote_identifier()`, and an
  empty one or one holding a NUL refused with `query_build_error` before
  anything is sent.

### A copy before a destructive change (R38)

- **`DiffOptions::backup_schema`** names a schema for `ensure_schema()` to copy
  the target into before a destructive change; **`DiffOptions::backup`** has it
  named `<schema>__bk_<yyyymmdd>_<hhmmss>`, after the target and the UTC time
  the call began (`hb_world__bk_20260930_141503`: letters, digits and
  underscores, valid unquoted, sorting by time). The copy is made only when the
  diff about to be applied -- settled, after R35's row probes -- holds a
  destructive operation, which `allow_destructive` let through: inside the
  schema lock the run holds, after everything was read and immediately before
  its first statement. Nothing destructive, nothing copied.
  **`EnsureResult::backup_schema`** names the copy made, and is empty
  otherwise. MySQL and MariaDB only.
- Refused with `schema_error` before anything is read: on SQLite, a name that
  cannot be a schema's, and a stamped name past 64 characters (a target past
  43). A name the server already has is refused as the copy is about to be made,
  still before the run's first statement. A copy that fails stops the run
  there, with nothing applied, and drops what it had made.
- **How it is taken.** Every base table's shell first, `CREATE TABLE copy.t LIKE
  schema.t` -- each commits implicitly -- then one transaction at REPEATABLE
  READ, whatever the session's level, whose snapshot is opened at once and from
  which every table is read with plain SELECTs: consistent reads, which take no
  lock. The live server's writers are not blocked, and what they write after
  the snapshot opened is not in the copy -- a row inserted, updated or deleted
  on another connection mid-copy, in a table already copied and in one not yet
  read, pinned on both servers. The rows go into the copy through the client
  with the bulk writer of `insert_rows()`, at most 2,000 at a time, read in
  primary-key order a page after the last, a DECIMAL key compared as a DECIMAL,
  and MariaDB's UUID, INET4 and INET6 keys by their own order. A table with no
  key, or one keyed on an ENUM or a SET, or on a prefix of any column (a TEXT or
  BLOB key always is one), is read in one go. The session's `sql_mode`
  (`STRICT_ALL_TABLES,ALLOW_INVALID_DATES,NO_AUTO_VALUE_ON_ZERO,
  NO_ENGINE_SUBSTITUTION`: a value the copy cannot hold as it was fails it
  rather than be truncated, a zero date is copied as it is, a key of 0 stays 0)
  and `time_zone` (UTC, so a TIMESTAMP in a repeated hour stays itself) are set
  for the copy and put back after.
  **Not `INSERT ... SELECT`**, the pilot's way, which under InnoDB's REPEATABLE
  READ is a locking read of the live table -- shared next-key locks on every
  row, the latest committed rather than a snapshot -- so the live server's
  writers waited, and no two tables agreed on a moment.
- **What the copy holds**: each table's columns (a generated one as its
  expression), indexes, CHECK constraints (MySQL renames them `t_chk_1`, ...;
  MariaDB keeps their names), engine, character set, collation and comment, and
  its rows. **Not** foreign keys, which `LIKE` leaves out -- the index each stood
  on is copied -- nor triggers, nor the AUTO_INCREMENT counter: the copy's is
  the next after its highest key. Views, MariaDB sequences, routines and events
  are not copied; a MariaDB system-versioned table is refused. So, by name and
  before anything is created, is a table of an engine other than InnoDB,
  MyISAM, Aria, MEMORY and ARCHIVE: `LIKE` of a MERGE table keeps its union of
  the live tables, and the copy's rows were written into them (MySQL 8.4);
  FEDERATED, CONNECT and SPIDER keep their rows elsewhere, BLACKHOLE none. The
  schema is created with the target's default character set and collation.
- **What it does not promise.** A MyISAM, Aria, MEMORY or ARCHIVE table has no
  snapshot, and is copied as it is when read. Under `ensure_schema()` a row
  written between the copy's snapshot and the destructive statement is in
  neither the copy nor, where that statement drops what it went into, the
  altered table: the lock keeps out other runs, not writers. The copy is one
  transaction: a large one can pass `max_binlog_cache_size`, and reaches a
  replica as one. A connection lost mid-copy leaves the part made -- the DROP
  cannot run -- and a later run naming it is refused "already has a schema":
  drop it by hand.
- **Cost**, against the pilot's `CREATE TABLE ... LIKE` and `INSERT ... SELECT`
  per table, on 30 tables of five columns holding 91,394 rows, 50,794 in the
  largest, over TCP on one machine, in a Release build: MySQL 8.4, about 2.1 s
  (2.0-2.8 s) against 1.5 s; MariaDB 12.3, about 0.85 s against 0.4 s. The rows
  make a round trip through the client, which the server-side copy does not;
  what that buys is a copy that is one moment, and a live server that goes on
  writing.
- **`copy_schema(connection, from, to)`** makes the same copy on its own,
  returning the tables and rows copied (`CopySchemaResult`). `to` must not
  exist; `from` must; both are held to `identifier_problem()`. Refused inside a
  transaction the caller opened, and on SQLite, pointing at SQLite's online
  backup API and `VACUUM INTO`, each a consistent copy of the whole file.
- The schema names both take are on the D8 list of caller-supplied identifiers.

### A deadlock of its own (R40)

- **`class deadlock : public query_error`** (`<schemata/core/error.h>`) is what
  MySQL and MariaDB's error 1213 raises: InnoDB's deadlock victim. Its whole
  transaction was rolled back -- `Connection::transaction_loss()` says
  `rolled_back`, as it did for the `query_error` 1213 raised before, and each
  statement is refused until the connection is rolled back. Pinned on both
  servers with two connections crossing their updates: the victim raises
  `deadlock` with 1213, the other goes on and commits.
- **`database_error::retryable()`** is true for a `deadlock` and a
  `lock_timeout`, and false for every other failure. A deadlock is retried as
  the whole transaction; a lock-wait timeout (1205) failed only its statement
  under the default `innodb_rollback_on_timeout=0`, with the transaction still
  open, and the whole transaction under `=1`; on SQLite (`SQLITE_BUSY` and its
  extended forms, `SQLITE_LOCKED_SHAREDCACHE`) the statement did not run, and
  inside a transaction whose snapshot went stale (`SQLITE_BUSY_SNAPSHOT`) only
  the transaction can be retried. SQLite's plain `SQLITE_LOCKED` is still a
  `lock_timeout` but says **false**: it is the connection's own conflict -- a
  `DROP TABLE` while a read of the table is open on it -- which no wait ends,
  and a retry loop would spin on it for ever. SQLite reports no deadlock: two
  transactions that both read and then write get `SQLITE_BUSY` at once for the
  second writer, a `lock_timeout`. MariaDB's 1020, a write lost under
  `innodb_snapshot_isolation`, stays a `query_error`, and says false.

### Rules a model opts into (R41)

- **`ValidateOptions`** (`<schemata/model/model.h>`) holds a model to design
  rules `Model::validate()` does not apply unless asked, both off by default:
  - **`unique_columns_not_null`** refuses a nullable column in a unique key --
    one `unique()` makes, or any column of a unique index, of one column or
    several. Every engine takes NULL as distinct from NULL, so a UNIQUE column
    holds any number of NULLs, and a unique index over `(a, b)` any number of
    rows sharing an `a` beside a NULL `b`. The primary key is never nullable.
  - **`foreign_keys_indexed`** refuses a foreign key whose columns are not the
    leading columns, in order, of an index the model declares (`indexed()`,
    `index()`), of its primary key, or of a `unique()` column. InnoDB makes an
    index of its own for such a key, which the model never names; SQLite makes
    none, and scans the child table for every parent row deleted.
  Each problem names the table, the column or columns, and the key or index.
- **`Model::validate(dialect, options)`** applies them with the rest;
  **`DiffOptions::validation`** has `ensure_schema()` refuse a model breaking
  one before anything is read, as it refuses an invalid model; and
  **`verify_schema(connection, model, bindings, schema, validation)`** gives a
  gate the same rules. Pinned on every engine: each rule on refuses its case,
  and the same model passes with it off.

### From review, before release

- **Filters**: a filter combined with an operator node built from itself (`a ||
  !a`, `recent || (!recent && c)`) leaked every node of it and a mutex; each is
  now freed with the last filter naming it, pinned with `weak_ptr`s. A node
  built over an early filter of a long loop no longer keeps the loop's
  operands alive. The README says a loop *of one operator* is one node.
- **SQLite's plain `SQLITE_LOCKED` says `retryable()` false** (R40): it is the
  connection's own conflict -- a `DROP TABLE` with a read of the table open --
  and the documented retry loop spun on it for ever.
- **The schema copy** (R38): refuses a table of an engine outside InnoDB,
  MyISAM, Aria, MEMORY and ARCHIVE before it creates anything (a MERGE table's
  copy wrote into the live source tables); runs under `STRICT_ALL_TABLES` with
  `ALLOW_INVALID_DATES`, so a value it cannot hold fails it rather than be
  truncated, and zero dates still copy; reads a table keyed on a prefix whole;
  pages MariaDB's UUID, INET4 and INET6 keys; counts a stamped name's 64 in
  characters, not bytes, so a schema named in two-byte characters takes its
  stamp. Its caveats are documented: no snapshot for a non-transactional
  table, rows written between the snapshot and the destructive statement, one
  transaction for the binary log, and a partial copy a lost connection leaves.
  Pinned: a failure part-way drops the copy and puts `sql_mode` and
  `time_zone` back, and an ensure whose copy fails applies and records nothing.
- **The copy takes an ENUM's error value** (R38): the '' with index 0 that a
  non-strict insert stores for a value the ENUM does not list, which old data
  holds. Strict mode refused it -- as '', as 0 and as `CAST(0 AS UNSIGNED)`,
  bound or not, on both servers; MySQL alone takes the text '0', which is a
  member where the ENUM lists one -- so every copy and every backup of such a
  schema failed with 1265. A row holding one, known by reading each ENUM
  column again as `e + 0 = 0`, is now written on its own with strict mode off
  for that statement alone (MySQL's `SET_VAR` hint, MariaDB's `SET STATEMENT`),
  with the integer 0 bound for each error value -- as '' it would be a member
  where the ENUM lists one, `ENUM('', 'q')` storing index 1 without a warning --
  and the copy fails unless it drew exactly one warning for each error value in
  it; the rows around it are written strictly, in order. The warnings are
  counted with the new **`Connection::warning_count()`**, the C API's
  `mysql_warning_count()`: MySQL prepares neither `SHOW WARNINGS` nor `SELECT
  @@warning_count`, and the count is whole past `max_error_count`; a driver
  that reports no count fails the copy, saying so. A SET's '' is its empty
  set, and copies strictly. Pinned on both servers, rows past a page with the
  error value in one column and in several -- an `ENUM('', 'q')` among them,
  other rows holding its member '' -- a column whose name holds a quote,
  checksums and each column's index equal row by row; and a row drawing a
  warning besides fails the copy, which leaves nothing.
- **The copy's engine refusal** says "an unknown engine" where the catalog
  names none, and the documentation says every engine outside the five is
  refused -- RocksDB, TokuDB, S3 and ColumnStore included -- not only the
  examples it names. The UUID test is named for the pages it reads, and
  counts them.
- **A filter loop adding an operator node** -- `f = f || (eq(a) && eq(b))`,
  `f = f && !eq(x)` -- appends in place again, and is linear: copying for every
  operator node made it quadratic. What is appended is searched, before the
  list's lock is taken, for a path to the list it would join, to a bound of 64
  lists and 512 items past which it copies; `a || !a` and its kind are still
  copied, and freed. The search walks each list it reaches whole, tail included
  -- a list owns what was appended past its node's count, and `r = n1 || p`
  then `q = p && !n1` (or the reverse) leaked every node of both when it
  followed only the counts -- and a search and the append it allows hold one
  process-wide mutex, so two appends in two threads cannot each miss the edge
  the other adds; appending leaves alone takes only the list's lock. A filter
  whose list already holds more than it counts is copied at once, with neither
  the search nor the mutex: lists only grow, so it never takes an append. The
  mutex is never destroyed, so a filter combined in a static destructor at exit
  still finds it. Pinned structurally: 50,000 turns of each loop build one node
  over the list the first turn began, and free it; both orders of the two
  appends are freed, and so are 2,000 rounds of them raced from two threads.

### Migrations from a directory (R39)

- **`migrations_from_directory(directory, dialect, DirectoryOptions)`**
  (`<schemata/schema/migration_files.h>`, in `<schemata/schemata.h>`) lists a
  directory's `.sql` files as migrations for `migrate()`, doing what the
  pilot's own loader did in some 240 lines. A file named
  `^[0-9]+_[^.]+\.sql$` is a migration whose id is its name without `.sql`,
  ordered by its number; any other file is ignored, and a `.sql` file named
  otherwise is refused, naming it. Two files of one number are refused
  (`MigrationRefusal::duplicate`), naming both, and so are numbers that order
  the files otherwise than `migrate()`'s text order of their ids (`999_x`,
  `1000_y`).
- **The header**, a leading block of `--` lines read as `key: value` (keys
  ignoring case): `-- phase: any|before_schema|after_schema` (anything else
  refused, naming the file and the three; none takes
  `DirectoryOptions::default_phase`), `-- baseline`, and the directive
  `DirectoryOptions::note_directive` names, whose value is `Migration::note`
  (`"release"` reads `-- release: 1.4.0`). Every other line is a comment. A
  directive given twice, or `baseline` given a value, is refused.
- **Baselines.** Only the newest `-- baseline` file and those after it are
  returned; the older ones are checked but not read or returned. `migrate()`
  already takes a list that leaves out what a database ran -- pinned now on
  every engine: a database that ran the replaced files runs the baseline and
  what follows and refuses nothing, and a new one runs the baseline onward. The
  baseline is new to both, and runs on both: it is written to be harmless where
  its content is there.
- **Hashes and loading.** `origin` is the file's path; `content_hash` is the
  hash of its bytes: Schemata's own by default, `FileHash::fnv1a64` for the
  standard FNV-1a 64 as sixteen lowercase hex digits -- the pilot's recorded
  hashes, matched on every engine without an edit being reported -- or
  `DirectoryOptions::hash_function`. `load_statements` reads the file again
  when it has to run, refuses it with `migration_error` if its bytes no longer
  hash to what they did when listed ("changed on disk since it was listed"),
  and splits it with `split_script()`, a byte order mark left out.
- **Names in UTF-8.** The id, the description, `origin` and every path a
  message names are the file names' UTF-8 on every platform. On Windows they
  were the ANSI code page's: a directory holding a character outside it (`Ł`)
  threw `std::system_error`, and `0001_café.sql` had an id in cp1252 bytes,
  unlike a Linux listing of the same directory, and one a `utf8mb4` history
  refused. A name with no UTF-8 -- half a surrogate pair on Windows, bytes that
  are none on POSIX, shown escaped as `\xHH` -- and any other filesystem
  failure, a `.sql` entry whose kind cannot be read among them, is a
  `migration_error` naming the path; a failure of the caller's `hash_function`
  reaches the caller as it was thrown. A name is its bytes, not normalized: NFD
  and NFC spellings are two ids. Pinned on every engine: a directory named
  `Łódź` and a file `0001_café.sql` run, recorded as `0001_café`.
- **A header's `--` is followed by a space**, a tab or the end of the line, on
  every dialect: MySQL and MariaDB read no other `--` as a comment, and
  `--phase: any` stayed in the first statement for the server to refuse with
  1064. A header line spelling a directive with no space (`--phase`,
  `--baseline`, `--release`) is refused on every dialect, naming the file and
  quoting the line; any other (`-------`, `--note`) is a comment on SQLite and
  refused on the MySQL family. Both refuse only a file from the newest
  baseline onward, one that is handed over and could run: a file a baseline
  replaced is not refused for a line it never sends. Pinned: a header in CRLF
  lines is read on every dialect.
- **A baseline is a new file**, numbered after every file any database has
  run -- now said in the header, the README, DESIGN and the documentation
  site: one numbered lower is refused as out of order, the recorded ids
  anchoring the order rule, and an existing file turned into a baseline is
  refused as changed.
- Refused, naming the file: a `.sql` file that begins with a UTF-16 byte order
  mark, and a `.sql` entry that is a symbolic link to nothing, which was
  skipped. `DirectoryOptions::note_directive` naming `phase` or `baseline`, in
  any case, is a `migration_error` as the directory is listed.

### Retiring a table (R42)

- **`Model::retire_table(name)`** declares a table the model no longer has:
  `ensure_schema()` drops it wherever it is still there, and never proposes it
  where it is not. The drop is `destructive`, as every drop of a table is, so
  a run takes it under `allow_destructive` -- after the backup, where one is
  asked -- and refuses it otherwise; `verify_schema()` reports it while the
  table is there ("drop table 'x' (retired by the model)").
  `Model::retired_tables()` lists them.
- **In order.** A key a kept table holds onto the retired one is not in the
  model, and the kept table's own diff drops it first -- on SQLite by a
  rebuild, which the drop is ranked after. A key from a table the model does
  not declare, which the run would leave standing, refuses the run before
  anything changes, naming the key -- on SQLite, which reports no key's name,
  by its columns (`the foreign key (label_id)`) rather than the name its
  snapshot makes up; one from another schema is refused as for any table
  dropped. Retired tables among themselves and with extra tables drop children
  first, as extra tables do -- but on SQLite a retired table a kept table
  references is dropped after the rebuild that removes the key, and so after
  the other drops. On SQLite a virtual table is retired by its own name, its
  shadow tables going with it; retiring a shadow table by name has no effect.
- **Fingerprinted** when there are any, sorted: a model retiring nothing
  hashes as before, and adding a retirement has the next run read the
  database once. `validate()` refuses retiring a table the model declares,
  one table twice (compared as table names are), a name that cannot be a
  table's, and one of the reserved prefixes `sqlite_` and `__schemata_`.
- The table name is on the D8 list of caller-supplied identifiers, and so, now
  written there, are `copy_schema()`'s and the backup's schema names.

### The hash Schemata records, named (M1)

- **`detail::Fnv1a` is not the standard FNV-1a 64**, and now says so: its
  offset basis is 1469598103934665603, a digit short of the standard
  14695981039346656037, and each piece ends with a separator byte. It is kept
  -- every fingerprint and content hash recorded depends on it -- and
  **`detail::fnv1a64_standard()`** is the standard one, pinned against its
  published vectors (`""` is `cbf29ce484222325`, `"a"` `af63dc4c8601ec8c`).

### Schemata's own tables, read from outside (M2)

- **Five columns of `__schemata_migrations` are stable for a reader outside
  the library**: `id`, `applied_at` (text, `YYYY-MM-DD HH:MM:SS.ffffff`, UTC),
  `complete` (1 or 0), `note` and `applied_by` (NULL where none was given) --
  their names and meanings stay, their types may widen. `checksum` and `steps`
  are internal, as is `__schemata_meta` whole, and the name of the MySQL-family
  lock. `applied_migrations()` and `recorded_fingerprint()` read the rest.
  Documented in the README, the documentation site and the headers, and pinned
  on every engine by a plain SQL read of the five.
- **Clearing `__schemata_meta` is not a supported way to force a live read.**
  It does force one today, but the table may come to hold more than the
  fingerprint, and a delete races with another process's run.
  `DiffOptions::ignore_fingerprint` is the way. Nothing outside the library
  should write to either table.

## v0.1.0-rc.12 -- 2026-09-30

What the pilot reported from rc.11: R29, R30, R31, R35, R36, R37 and R43, and
from its friction list K1, K2, K4 and K5; and M3 and M4, from review.

### Upgrading from rc.11

- **A model that sets `Model::default_collation()` has a new fingerprint**
  (tag "D3"), now that the columns follow the default too. The first
  `ensure_schema()` after upgrading reads the schema once and moves every text
  column that declares no collation onto the model's default -- and any column
  whose declared collation differs -- with `MODIFY COLUMN ... COLLATE`. That
  rewrites those columns and rebuilds every index over them, so on large
  tables schedule it. It completes rc.11's table-level heal, which gave each
  table the model's default and left the columns created under the old one
  where they were. The move is additive where it keeps the character set, so a
  default `ensure_schema()` -- all a TEST or PROD world runs -- makes it,
  unless the table's rows say otherwise or cannot be asked (see the next
  item): then it is refused, naming why, until the rows are put right or the
  run is allowed `DiffOptions::allow_destructive`. `verify_schema()` lists the
  columns first. A model that sets no default keeps its fingerprint, and its
  columns are not compared. rc.11 joins the upgrade baselines.
- **A collation change is no longer destructive by itself.** A column moving
  to another collation of the same character set, whether its declared
  collation changed or it follows the model's default, is additive unless the
  table's rows would refuse it under the new one: two rows a primary key or
  unique index over the column finds equal, a row a CHECK over it breaks, a
  child row that no longer finds its parent under a foreign key lifted around
  the move. Each is asked with a `SELECT` before the run sends anything, a
  full scan of the table, by `verify_schema()` as well. A column moving to
  another character set is destructive, as before, and so is a move that
  cannot be asked beforehand: two or more columns of one primary key or unique
  index moving in one run, any move on a table that has a generated column,
  and one under a CHECK comparing the column with a text column under another
  collation. Code that expected `allow_destructive` to be needed for a
  collation move now sees it applied by a default run.
- **A new CHECK or foreign key is classed by the table's rows** (R35). Both
  were destructive; each is now additive when no row breaks it and
  destructive, naming how many rows and the first, when one does.
  `verify_schema()` and `ensure_schema()` ask the table with one `SELECT` per
  new rule, a full scan of it (and, for a key, one of the referenced table,
  whose key is materialized once), before the run sends anything;
  `diff_schema()` alone, which reads no rows, still reports them destructive.
  A run that was allowed `allow_destructive` for these alone no longer needs
  it. A question the server will not answer -- a table the user may not SELECT
  from, MySQL's `max_execution_time` or MariaDB's `max_statement_time` (1969)
  -- leaves the operation destructive, its description ending `(the table
  could not be asked: <why>)`, and `verify_schema()` reports it rather than
  throwing.
- **`CREATE TABLE` names a column's CHECK on MySQL and MariaDB** (M4), as
  `CK_<table>_<column>`, the name the differ already gave one it added to a
  table already there; the server named one written beside its column
  (`<table>_chk_<n>` on MySQL, the column's own name on MariaDB). Tables
  already built keep their names: CHECKs are matched by what they say, so
  nothing is renamed and nothing is reported. Code that looked a column's
  CHECK up by the server's name on a table built from now on finds it under
  `CK_<table>_<column>`. And an `ADD COLUMN` or `MODIFY COLUMN` no longer
  writes the CHECK in the column's definition: the differ adds it as its own
  `ADD CONSTRAINT CK_<table>_<column>`, asked of the rows, so MySQL no longer
  gains another copy (`t_chk_2`, `t_chk_3`, ...) on every `MODIFY`. On MariaDB
  a `MODIFY` carries the CHECK the live column holds as its own, as the server
  printed it, since redefining the column without it would drop it.
- **`Model::validate()` refuses two CHECKs of one name** where the server
  would: across the schema on MySQL (3822), within a table on MariaDB (1826)
  and SQLite. A column's own CHECK is named `CK_<table>_<column>` on MySQL and
  MariaDB, so `a_b.c` and `a.b_c` collide on MySQL, and so does a table's
  `check()` given that name on both; SQLite keeps a column's own CHECK
  unnamed, so there only two of a table's `check()`s can collide. The server
  refused the second partway through a run; rename a table, a column or the
  table's CHECK.
- **`Model::validate()` refuses a hex, bit or national literal in a CHECK on
  MySQL and MariaDB** -- `x'61'`, `0x61`, `b'1100001'`, `0b1100001`, `N'a'`.
  MySQL stores them as `0x61` or `_utf8mb3'a'` and MariaDB as `'a'`, so the
  CHECK read back never matched the model's and was proposed again on every
  run, to be refused as a duplicate name. Write the value as a plain string or
  number. Read as the servers read them: `x'..'`, `b'..'` and `N'..'` in
  either case, `0x` and `0b` in lower case only and followed by digits of
  their base alone -- `0X61`, `0B1` and `0xg` are column names there, and not
  refused. SQLite, which keeps the text it is given, is unchanged.
- **`Model::validate()` refuses a foreign key whose text columns the model
  collates differently** on MySQL and MariaDB -- a column's own collation, or
  the model's default where it names none -- naming both columns and both
  collations. The server refused such a key at `CREATE TABLE` (MySQL 3780,
  MariaDB 1005), or partway through a run that moved one end. A key into
  another schema is held to the model bound to it (`SchemaBinding::model`). A
  run that would move one end of a text key into or out of another schema is
  refused before anything is sent, naming the order that works, where it
  failed re-adding the key with the key dropped.
- **A foreign key differing from the model's only by name is renamed in
  place** (R36) on MySQL and MariaDB, by one additive `ALTER TABLE ... DROP
  FOREIGN KEY old, ADD CONSTRAINT new ...`, where it was dropped and added
  again as a destructive change that read every row. That statement runs with
  the session's `foreign_key_checks` at 0 for it alone, put back to what it
  was afterwards whether it succeeded or not, and the rows are not read again.
  `SchemaOperation::suspends_foreign_keys`, which was only ever set on SQLite,
  is set on such an operation: a caller applying a diff's statements itself
  does the same for it. A run that was allowed `allow_destructive` for such a
  rename alone no longer needs it; two live keys of the shape are not guessed
  between, and are dropped and added as before.
- **A statement refused a privilege is a `query_error`, not a
  `connection_error`** (R31). MySQL and MariaDB errors 1044, 1045 and 1049
  raised by a statement -- a prepare, an execute, a fetch, `execute()` -- now
  throw `query_error`, carrying the same `native_code()` and `sqlstate()`,
  where they threw `connection_error`. Code that caught `connection_error` for
  them on a statement no longer sees them there; catch `query_error`, or
  `database_error` and look at the code. Connecting is unchanged: a wrong
  password, or a `MySqlOptions::database` the server does not have, is still a
  `connection_error`. On SQLite the same holds for `SQLITE_CANTOPEN`,
  `SQLITE_NOTADB`, `SQLITE_PERM` and `SQLITE_AUTH`: a `connection_error` while
  the file is opened, a `query_error` on a statement -- an `ATTACH` of a file
  that cannot be opened, say. Opening now reads the file's header in every
  mode, so a file that is no database is a `connection_error` from `sqlite()`
  read-only or with `wal = false` too, where it was a `query_error` from the
  first statement. And where Schemata moves a session into a named schema --
  `DiffOptions::schema`, `read_schema(connection, schema)` -- a `USE` the
  server refuses with 1049 once the schema was found is the `schema_error` a
  schema not there is refused with.
- **An upsert whose key check cannot find the table is a `query_build_error`**
  (K1) in three more cases: 1109, from a session defaulted to
  `information_schema`, and 1046, from one with no default schema, which went
  on as the server's `query_error`; and 1049, the connection's default schema
  no longer there, which went on as a `connection_error`. 1146 already was
  one. A `BulkOptions::schema` dropped since the connection found it is a
  `schema_error` naming it, as the up-front check raises.
- **`upsert_rows()` reads a table's unique keys once per connection** (K4). A
  unique key another connection or process adds or drops is seen after the
  connection's statement cache is next emptied, not at the next call: follow
  such DDL with `clear_statement_cache()` or
  `ConnectionPool::clear_statement_caches()`, as for the statement cache. A
  pool at the default `reset_session_on_return = true` reads them once per
  lease.
- **A driver or caller built outside this tree needs a rebuild** (there is no
  ABI promise before 1.0). `driver::Connection` gains a private member, the
  facts the multi-row writes keep per connection (`SessionFacts`), beside
  rc.11's virtual `max_parameters()`. `BulkOptions` gains `schema` and
  `schema_bindings`, and `SchemaSnapshot` gains `backslash_escapes` (true in a
  snapshot built by hand), each after every member before it, so a brace
  initializer written for rc.11 means what it meant; `bulk_sql()` takes a
  defaulted `schema` last.

### Schemas

- **`read_schema()` costs a fixed number of statements on MySQL and MariaDB**
  (the pilot's R43). It read each table's columns, indexes, foreign keys and
  CHECKs with statements of their own: 117 statements for a 28-table schema
  with 114 CHECKs, 85 to 91 ms in a Release build on MySQL 8.4 where the
  catalogs answer in about 13, and 1.3 s on MariaDB 12.3. Each catalog is now
  read once for the whole schema and its rows grouped by table in the
  client -- nine statements on MySQL and eight on MariaDB, whatever the
  number of tables, measured by the server's own count -- and the same schema
  reads in 10 to 11 ms on MySQL and about 45 ms on MariaDB, most of it
  MariaDB's scan of every schema for the keys others hold onto this one. No
  two catalogs are joined on the server: MySQL's CHECKs are read from
  `TABLE_CONSTRAINTS` and `CHECK_CONSTRAINTS` apart and matched by name, as
  their join took 90 to 120 ms at a schema's scope, and a foreign key's
  columns and rules apart likewise, as MariaDB took 40 to 80 ms to join
  those. The snapshot is the same, field for field, compared against the
  old reader on rich fixtures on both servers and on seven real MariaDB
  schemas, with one exception, a fix: on MySQL a table with a unique index
  named as another table's CHECK was read as holding that CHECK too, which
  the old join matched by name alone.
- **`list_tables(connection, schema = {})`** names the tables `read_schema()`
  would read, in its order and nothing else about them, in one statement:
  base tables, a MariaDB system-versioned one included, and never a view, a
  sequence or the library's `__schemata_*` bookkeeping; on SQLite, out of
  `sqlite_master`, a virtual table and its shadow tables as `read_schema()`
  lists them. A named schema is MySQL and MariaDB only, bound as a value
  rather than spliced into the statement, and refused as `read_schema()`
  refuses it when it cannot be an identifier or the server has no schema by
  it; the session stays where it is, so a connection with no default schema
  may name one. The name is found as the server finds a database: byte for
  byte where it keeps names as written, and where it folds them, folded by its
  own character set, so `x_Ö` finds `x_ö` as `read_schema()` does. And a
  schema `read_schema()` or a `DiffOptions::schema` run found in
  `information_schema` but the server's `USE` then refused (1049) -- dropped
  between the two, or matched by the catalog's accent-insensitive collation
  on MariaDB -- is the same `schema_error`, where the server's error came as
  it was.
- **A column that names no collation follows the model's default** (the
  pilot's R30). After rc.11 healed rc.10-built MySQL 8.4 schemas with
  `alter_table_collation`, 13 text columns stayed `utf8mb4_0900_ai_ci` under
  tables now `utf8mb4_0900_bin`: the server records a collation on every text
  column, and those were created under the old default. A fresh build of the
  same model gave `utf8mb4_0900_bin`, `verify_schema()` reported nothing, and
  both recorded the same fingerprint. Where the model sets
  `default_collation()`, on MySQL and MariaDB, a `CHAR`, `VARCHAR`, `TEXT` or
  `ENUM` column that declares no collation is now expected to have the
  default, and one that does not is drift: reported by `verify_schema()` as
  `alter column 't.c': collation <old> -> <new>, rebuilding every index over
  it` and moved by `ensure_schema()` with the `MODIFY COLUMN ... COLLATE` a
  declared collation change is moved by, at its severity (see the next
  entry), a foreign key over it lifted and put back as for any retyped
  column. The
  table default and the columns move in one run, the default first. A column
  that declares a collation is held to that one, as before; a new table's
  columns and a new column still name none and take the table's default; a
  model without a default, SQLite and the `__schemata_*` tables are
  unchanged. Pinned on both servers: a schema left as rc.11 left it ends with
  every column's collation equal to a fresh build's, and a second run changes
  nothing. A move out of another character set says so too: `collation
  latin1_swedish_ci -> utf8mb4_0900_bin and character set latin1 -> utf8mb4`.
- **A collation move within one character set is additive.** Moving a column
  from one collation to another of the same character set rewrites no value;
  what can go wrong is a unique index finding two rows equal that were not
  (`'a'` and `'A'` moving from `utf8mb4_bin` to a case-insensitive collation),
  which the `MODIFY` would refuse (1062), or a child row no longer finding its
  parent, which the key's re-add would refuse (1452). The move is now
  additive, and before a run sends anything the table is asked: for each
  primary key and unique index over the column, how many rows share a value
  under the new collation; for each key lifted around the move, how many rows
  find no parent under it; for each CHECK over the column, how many rows break
  it read under the new collation -- `code IN ('a', 'b')` holds for `'A'`
  case-insensitively and not under `utf8mb4_bin`, where MySQL refuses the
  `MODIFY` (3819) and MariaDB makes it, leaving the row breaking the rule.
  None, and a default `ensure_schema()` moves it; any, and it is destructive,
  reported as `... -- 2 row(s) hold a value another row holds under
  utf8mb4_0900_ai_ci, in unique index 'UX_cm_codes_code'` or `... -- 1 row(s)
  break CHECK 'CK_cm_codes_known' (...) under utf8mb4_bin` and refused as any
  destructive change is. A unique index over part of a column is not asked
  about and keeps the move destructive, as does a CHECK naming the column
  other than as a quoted identifier, and one naming it beside a text column
  under another collation once the run is done -- `CHECK (a <> b)`, `a` moving
  to `utf8mb4_unicode_ci` and `b` staying `utf8mb4_general_ci`: the question's
  explicit `COLLATE` won the comparison and found nothing, while after the
  `MODIFY` both collations are the columns' own and the server refuses to
  compare them (1267, unless one is a `_bin` collation), refusing the `MODIFY`
  itself, on an empty table too. The description says so: `... -- CHECK
  'CK_cp_pairs_apart' (...) compares 'a' with 'b', which is under
  utf8mb4_general_ci once the run is done: ...`. Each move is a `MODIFY` of
  its own, so the other column is held to the collation it has as the table
  stands as well: `a` and `b` both moving to `utf8mb4_unicode_ci` settle under
  one collation, but the `MODIFY` of `a` finds `b` still under
  `utf8mb4_general_ci` and is refused (1267), the run half made -- `... which
  is under utf8mb4_general_ci until its own move: ...`. A CHECK the model adds
  in the same run is asked under the new collation as well, since it is added
  after the `MODIFY`: asked as the column stood, `'A'` met `code IN ('a',
  'b')` case-insensitively, the rule was additive, and its `ADD` failed (MySQL
  3819, MariaDB 4025) once `code` was `utf8mb4_bin`, the `MODIFY` committed.
  It is now refused before anything is sent, `-- 1 row(s) break CHECK (code IN
  ('a', 'b')) with 'code' under utf8mb4_bin`, on MariaDB beside a CHECK the
  column holds as its own as well, and where the table already holds the rule
  in a compound CHECK the run retires -- held under the old collation, it was
  additive without being asked. A move to another character set stays
  destructive, and so does a CHECK the model adds on such a column, which the
  server cannot be asked under the new collation while the column holds the
  old set (1253): `-- it names 'code', which this run moves to another
  character set (utf8mb3 -> utf8mb4), ...`, where it read `(the table could
  not be asked: ...)`; a column retyped to text from a type that has no
  character set is not moving between two, and is asked. Two kinds of move are
  not asked at all, and stay destructive. Two or more columns of one unique
  index or primary key moving in the same run: each moves in an `ALTER` of its
  own, so between them the index compares its rows under old and new
  collations at once, which no one question describes -- `UNIQUE (a, b)`
  holding `('A', 'x')` and `('a', 'X')`, `a` and `b` swapping `utf8mb4_bin`
  and `utf8mb4_general_ci`, was asked, found apart, and had the `MODIFY` of
  `a` refused (1062), the run half made; now `... -- unique index
  'UX_cu_pairs_ab' holds 'a', 'b', which this run moves each in an ALTER of
  its own: ...`. A single moving column per index is asked as before. And any
  move on a table that has a generated column, whose expression the snapshot
  does not read, and which can have the `MODIFY` refused (1267, for `g AS (a
  <> b)`) or keep a stored value computed under the old collation: `... -- the
  table has generated column(s) 'g', whose expressions are not read: ...`. A
  CHECK comparing a moving column with one the run retypes away from text says
  `until it is retyped` rather than `until its own move`. Pinned on both
  servers: `'a'`/`'A'` under a unique index is refused moving from
  `utf8mb4_bin` to a case-insensitive collation, table untouched, and moves
  once the duplicate is gone; the other way it is additive and made; `'A'`
  under `code IN ('a', 'b')` is refused moving to `utf8mb4_bin`, whether the
  table holds the CHECK or the run adds it, and moves once it is `'a'`, the
  retired compound case included; `CHECK (a <> b)` keeps a move of `a` alone,
  and of both, destructive and sends nothing, and the server refuses it when
  allowed; the swap under `UNIQUE (a, b)` and a move beside `g AS (a <> b)`
  are destructive and send nothing; the rc.11 heal of R30 runs with a default
  `ensure_schema()`.
- **A new CHECK or foreign key the rows already meet is additive** (the
  pilot's R35). Both were destructive, as rows already there might break
  them, which refused them on a TEST or PROD world for ever. Each is now
  asked of the table: `SELECT COUNT(*) FROM t WHERE NOT (<expr>)` for a CHECK
  -- a row where it is unknown passes, as the server has it -- and, for a
  key, the child rows whose columns are all non-NULL and match no parent row
  (MATCH SIMPLE): on MariaDB `(<child columns>) NOT IN (SELECT <parent
  columns> ...)`, which the server materializes once, and elsewhere a `NOT
  EXISTS`, which MySQL runs as an anti-join over the parent materialized once.
  MariaDB's subquery cache answered a correlated `NOT EXISTS` for `'q1'` from
  what it had cached for `'Q1'` when the question compared the two under a
  collation the column was moving to, so an orphan went uncounted and the
  key's re-add failed with the key dropped. A pair of text columns the run
  moves either end of is compared under the collation it moves to, for a key
  the run adds as for one it lifts: a key added in the run that heals the
  model's default collation was asked as the columns stood, and its `ADD`
  failed (1452) once they had moved. None, and the rule is additive; any,
  and it is destructive, reported with the count and the first offending row:
  `add CHECK (level >= 1) to 'pc_child' -- 1 row(s) break CHECK (level >=
  1), the first keyed (id) = ('3')`, `... 2 row(s) reference no row of
  'pc_parent' (foreign key 'FK_pc_child_parent'), the first (parent_id) =
  ('98')`. A key on a column the same run adds nullable, with no default or
  `DEFAULT NULL`, breaks no row and is additive without asking; one on a
  column it adds
  otherwise is asked whether the table has rows, saying why -- `add foreign
  key 'FK_pc_child_owner' on 'pc_child', on column 'owner_id' this run adds,
  which the rows already there take a value in that cannot be asked about
  beforehand -- 2 row(s) are already there to take one` -- where the key
  question was sent and failed on the server's own "Unknown column".
  `verify_schema()` asks the
  same questions, so it reports what `ensure_schema()` would do, and settles
  a change that needs an empty table the same way. The question and the
  `ALTER` are not one step: a row written between them that breaks the rule
  fails the `ALTER` instead (MySQL 3819 for a CHECK, MariaDB 4025 while
  `check_constraint_checks` is on, its default, 1452 for a key on both), and
  both servers leave the table as it was. Each question is a full scan of the
  table, and a key's one scan of each table, the parent's key materialized
  once and each child row looked up in it, once per run that has something
  to add. A CHECK naming a column the same run adds cannot be put to the
  rows as they stand, but every row takes one value in it, so the CHECK is
  asked with that value in the column's place: NULL for a nullable column
  with no default or `DEFAULT NULL`, which `extra > 0` lets through on every
  row, or a default that is a plain integer, `TRUE` or `FALSE` on a column
  holding numbers -- `lvl NOT NULL DEFAULT 0` with `lvl > 0` reads `-- 2
  row(s) break CHECK (lvl > 0) with 'lvl' = 0`. The servers read such a
  number in the rule as they read the column; SQLite gives a bare number no
  affinity, so `(0) <> '0'` held where `lvl <> '0'` does not, and there the
  value is read `CAST(0 AS INTEGER)`, as the column's declared type has it.
  For any other default -- an expression, a
  time, a string the column's collation or affinity would read otherwise --
  the question is whether the table has any rows: on an empty one the CHECK
  is additive, and with rows destructive, saying how many. It was
  destructive always, and on SQLite, asked anyway, a double-quoted name of
  the new column read as a string and the rebuild failed copying the rows.
  On SQLite the same questions settle the
  rebuild that adds a CHECK or a key, asked inside the run's
  `BEGIN IMMEDIATE`; a changed key stays destructive everywhere.
- **A foreign key differing from the model's only by name is renamed in
  place** (the pilot's R36). A key another tool built under another name, or
  one the model renamed, was a destructive drop and an add that read every row
  again, so a TEST or PROD world could not converge. On MySQL and MariaDB a
  declared key found under no name of its own is now matched to the one live
  key of exactly its shape -- columns, target, actions -- that no declared key
  names, and renamed by one additive operation, `rename foreign key 'old' on
  't' to 'new'`: `ALTER TABLE t DROP FOREIGN KEY old, ADD CONSTRAINT new
  FOREIGN KEY ... <actions>, RENAME INDEX old TO new`, the last clause where
  InnoDB made the key's index under its old name, so the next run finds
  nothing. It runs with the session's `foreign_key_checks` at 0 for that
  statement alone, put back to what it was afterwards whether it succeeded or
  not; the rows are not read again, as the key given up enforced the same
  rule on them. Two live keys of the shape, or two declared keys missing theirs
  with it, are not guessed between: the key is added and the others dropped as
  before, the add saying why. A key renamed while a column under it is
  retyped is lifted under its old name and goes back under the new one.
  `SchemaOperation::suspends_foreign_keys` now applies on the MySQL family too,
  and new `rename_foreign_key_sql()` spells the statement. Pinned on both
  servers, a composite cascading key included, and on MySQL for a key into
  another schema.
- **A column's own CHECK has one name however it arrives** (M4). On MySQL
  and MariaDB `CREATE TABLE` wrote it beside the column and the server named
  it, while one added later was `CK_<table>_<column>`: the same model read
  back under two names depending on how the schema had grown. `CREATE TABLE`
  now writes it as `CONSTRAINT CK_<table>_<column> CHECK (...)`, through new
  `column_check_name()`, which the differ uses too. And the column's
  definition in an `ADD COLUMN` or a `MODIFY COLUMN` no longer carries it:
  MySQL added another copy of the CHECK on every `MODIFY` (`t_chk_2`,
  `t_chk_3`, ...), and an added column got the server's constraint beside the
  differ's named one. On MariaDB a `MODIFY` carries a CHECK the live column
  holds as its own (written beside it, and named after it), since redefining
  the column without it drops it -- the live clause as the server printed it,
  whatever the model says about the column: it carried the model's CHECK
  instead, so widening a column whose model declares none dropped the live
  rule, and one declaring another replaced it without a word. The model's
  rule, where it is another, is added beside it as `CK_<table>_<column>`,
  asked of the rows as any new CHECK is; a live CHECK the model retires goes
  with a `MODIFY` carrying none, the model's own added the same way. A table
  built under the server's names verifies clean and is not renamed.
  An added column's CHECK is asked of the rows with the value the column
  gives them in its place, or the table whether it has any (see the entry on
  R35).
  SQLite is unchanged. Pinned on both servers, and on MariaDB a column's own
  CHECK kept through a widening `MODIFY`, with and without a model rule of
  its own. `Model::validate()` refuses two CHECKs of one name -- a table's
  `check()` named `CK_items_qty` beside `qty`'s own, or the `CK_a_b_c` both
  `a_b.c` and `a.b_c` generate -- across the schema on MySQL, which refuses the
  second (3822), within a table on MariaDB (1826) and SQLite, naming both; on
  SQLite, which keeps a column's own CHECK unnamed, only a table's `check()`s.
- **How a live foreign key is matched is documented** (M3), on
  `ForeignKey::name`: by name, failing that by exact shape as a rename.
- **The two ends of a text key are held to one collation.**
  `Model::validate()` refuses, on MySQL and MariaDB, a foreign key whose paired
  text columns the model collates differently -- a column's own collation, or
  the model's default where it names none, resolved as the differ resolves it
  -- naming both columns and both collations; the server refuses such a key
  at `CREATE TABLE` (MySQL 3780, MariaDB 1005 with errno 150, as the message
  says), or partway through a run that moves one end. A key
  into another schema is held to the same rule against the model bound to it
  (`SchemaBinding::model`). A column the model leaves to its table's default
  is not judged.
- **A text key into another schema is not left dropped by a collation move.**
  MySQL moves neither end of such a key alone, and a run moves the columns of
  its own schema only. Ensuring the referencing schema used to lift the key,
  move its column and fail re-adding it (3780) with the key dropped; now
  either schema's run is refused before anything is sent, naming the key,
  both columns, both collations and the order that works -- `ALTER TABLE
  <schema>.<table> DROP FOREIGN KEY ...` by hand, the table named with its
  schema whichever run says it, ensure the referenced schema, then the
  referencing one, which moves its column and adds the key back. The index
  InnoDB made for the key, which the `DROP FOREIGN KEY` leaves under the key's
  name, is not reported as undeclared meanwhile -- unless an index the model
  declares leads with the key's columns: a fresh build rests the key on that
  one and has no such index, so one standing there is redundant and reported,
  whatever it is called. A new key into another schema whose text columns
  collate differently is refused the same way, where the server's 3780 came
  mid-run.
- **A CHECK holding a string literal reads back as itself on MySQL** (the
  pilot's R37). MySQL 8.4 catalogs `CHECK (display_id IS NULL OR display_id
  <> '')` as `` ((`display_id` is null) or (`display_id` <> _utf8mb4\'\')) ``:
  the printed expression with every quote and backslash escaped once more.
  Read raw, the rule never matched the model's, so `verify_schema()` reported
  it on every run and `ensure_schema()` proposed the `ADD CONSTRAINT` again,
  which the server refused as a duplicate name (3822) after the statements
  before it had committed. The reader now takes that layer off MySQL's
  `CHECK_CLAUSE` (the escapes an ENUM's `COLUMN_TYPE` carries, shared with
  that reader) where every quote in it is escaped; MariaDB's clause has no
  such layer and is read as it is. And on MySQL and MariaDB a CHECK's string
  literals are compared as the server reads them -- a backslash escapes the
  character after it -- on the model's side and the server's alike, so the
  model's `'it''s'` is the server's `'it\'s'` and a backslash written `'a\\b'`
  is the one printed back. SQLite is unchanged. Pinned on both servers for `x
  IS NULL OR x <> ''`, `x <> ''`, `x IN ('a', 'b')`, `x <> 'it''s'` and `x <>
  'a\\b'`, on a column and over the row, created with the table and added to
  one: no drift, and a second run sends nothing. The model's side is read as
  the session the run sends it through reads it: each run reads
  `@@SESSION.sql_mode` once, with the schema (new
  `SchemaSnapshot::backslash_escapes`), and under `NO_BACKSLASH_ESCAPES` the
  model's `'a\b'` is the three characters the server stores and prints back as
  `'a\\b'`, where it was read as a backspace and drifted for ever; pinned on
  both servers the same way. (MySQL 8.4 itself reads that print back under the
  mode of whichever session opens the table, so what it enforces for such a
  literal depends on who opened it first; MariaDB holds the value given.)
  `validate()` knows no session and assumes the default mode. The `_binary`
  introducer is no longer dropped: it makes the comparison a byte comparison,
  another rule, and both servers keep it as written.

### Bulk writes

- **A multi-row write can target a schema** (R29): new `BulkOptions::schema`
  and `BulkOptions::schema_bindings` (a `SchemaBindings`, the same map
  `DiffOptions::schema_bindings` takes). `schema` is a physical name, or an
  alias the bindings bind, resolved as `DiffOptions::schema` resolves one --
  both now share `detail::resolve_schema()`. No `USE` is sent: every
  statement names the table as `` `schema`.`table` ``, the key check as `SHOW
  INDEX FROM` the same, so from a session defaulted to `information_schema`
  (the pilot's, read-only for writes) an insert or an upsert lands in the
  schema named, `SELECT DATABASE()` answers the same afterwards, and the
  statement cache keeps every statement it held; a full statement is cached
  under its text, which names the schema, so two schemas never share one.
  Unlike the schema calls' target, it needs no default schema on the
  connection. A name that cannot be an identifier, and any target on SQLite
  (`main` included), is refused with `schema_error` before anything is sent;
  a schema the server does not have is refused with `schema_error` by name,
  asked once per connection, a session reset included -- the schemas found
  are the server's, not the session's -- and forgotten on a `USE` or DDL
  through the connection, a pool's catch-up, or `clear_statement_cache()`.
  One dropped since it was found is refused the same way, and forgotten, when
  the `INSERT` or the key check finds it gone: on 1049 from MySQL or 1146 from
  MariaDB the catalog is asked once more, and a schema still there leaves the
  server's error as it came. An upsert of 4,700 rows into
  another schema from a session defaulted elsewhere is pinned by a test on
  both servers. Every refusal of a call's arguments names the table as
  `schema.table`.
- **The key check names what it could not find** (K1): a table not there
  (1146, or 1109 in a schema such as `information_schema`), the connection's
  default schema no longer there (1049), or no default schema and none named
  (1046) is a `query_build_error` naming `schema.table`, not the server's
  `query_error`.
- **The key check is kept per connection** (K4). `upsert_rows()` on a table
  the model does not hold sent `SHOW INDEX` on every call; the pilot upserts
  every 20 ms. The unique keys the server reports are now kept on the
  connection, by target schema and table, and forgotten wherever its
  statement cache is emptied -- a `USE` or DDL through the connection,
  `reset_session()`, a pool's catch-up after DDL another lease sent,
  `ConnectionPool::clear_statement_caches()`, `clear_statement_cache()`. Kept
  whether the statement cache is on or not. A call on a table the model holds
  still costs no round trip for its key; one on a table it does not, one
  `SHOW INDEX` per connection and table until that is forgotten -- per lease,
  from a pool that resets the session on return, while the target schema is
  asked for once per connection.

### Connections

- **A privilege or unknown-database error on a statement is not a lost
  connection** (R31): 1044, 1045 and 1049 map to `connection_error` only
  while connecting, where `mysql_real_connect()` failing already raised one
  whatever the code, and to `query_error` on a statement, so a caller that
  reconnects on `connection_error` no longer reconnects, and is refused again,
  for ever. `CR_SERVER_LOST_EXTENDED` (2055), MySQL's
  `ER_CLIENT_INTERACTION_TIMEOUT` (4031, a session past `wait_timeout`) and
  MariaDB's `ER_CONNECTION_KILLED` (1927) join 2002, 2003, 2006 and 2013 as a
  lost connection -- each only from its own server: 4031 is MariaDB's
  `ER_REFERENCED_TRG_DOES_NOT_EXIST`, a `CREATE TRIGGER ... FOLLOWS` naming a
  trigger that is not there, and stays a `query_error` there. SQLite's
  open-time codes are split the same way, and opening reads the header in
  every mode (from `sqlite_master`, which a SQLite before 3.33 knows by no
  other name), so a file that is no database is refused at open read-only or
  without WAL as well. `connection_error`'s
  documentation says which is which.

### Documentation

- **`StatementCacheOptions` is `schemata::driver::StatementCacheOptions`**
  (K2), said where it is introduced -- `<schemata/driver/driver.h>`,
  `PoolOptions::statement_cache`, the README's connecting section -- with
  examples that spell the namespace:

  ```cpp
  schemata::driver::StatementCacheOptions cache;
  cache.max_statements = 64;
  connection->set_statement_cache(cache);
  pool_options.statement_cache = cache;
  ```

- **How long a `CachedStatement` may be held** (K5), on it and on
  `prepare_cached()`: for the call that uses it. Destroyed after the
  connection that lent it is undefined behaviour, as for any statement --
  giving it back reaches into the connection; from a pool it must not outlive
  the lease either. While lent the cache does not have it, and it is kept only
  if given back before the cache is next emptied; held across
  `reset_session()` on the MySQL family it is dead. One whose `step()` threw,
  even if the caller caught that, or given back while an exception unwinds,
  is closed rather than returned to the cache.

## v0.1.0-rc.11 -- 2026-09-29

What the pilot reported from rc.10: R25-R28, and from its friction list N1,
N2, N4-N10 and F1-F10.

### Upgrading from rc.10

- **A model that sets `Model::default_collation()` has a new fingerprint**,
  now that the default is diffed. The first `ensure_schema()` after the
  upgrade reads the schema once and gives every table under another default
  the model's, with `ALTER TABLE ... COLLATE=`: the table's default changes,
  and no column or row does. A model that sets none keeps its fingerprint,
  and its database is not read again. rc.10 joins the upgrade baselines.
- **A schema binding rc.10 recorded with upper case in it is read once.**
  Under `lower_case_table_names` = 1 or 2 the bindings a model's keys into
  other schemas used are now recorded in `__schemata_meta` lower-cased, so
  the first `ensure_schema()` of such a model after the upgrade reads the
  schema once, as for a moved binding, and rewrites the record. Under
  `lower_case_table_names` = 0, or with no key into another schema, nothing
  is read again.
- **A savepoint name no identifier can be throws `query_build_error`.**
  `savepoint()`, `release_savepoint()` and `rollback_to()`, on the driver's
  `Connection` and on `Context`, given an empty name or one holding a NUL, now
  throw `query_build_error` where they threw `std::invalid_argument`. A catch
  of the old type no longer sees it.
- **A `SchemaBinding::name` no schema can have raises `schema_error`** from
  `ensure_schema()` and `verify_schema()`, where it raised
  `std::invalid_argument` from the DDL that quoted it.
- **A driver built outside this tree needs a rebuild.** `driver::Connection`
  gains the virtual `max_parameters()`, which answers 999 unless the driver
  says otherwise, and both it and `driver::Statement` gain members (there is
  no ABI promise before 1.0). For the statement cache to close a statement
  whose `step()` threw and was caught, the driver's `step()` calls the new
  protected `Statement::set_failed()` as the two in this tree do.
- **Every new option is off, and every old default unchanged.** The
  statement cache is off until `max_statements` is set, on a connection or
  through `PoolOptions::statement_cache`; `validate_after` and
  `connect_backoff` are zero and `reset_session_on_return` stays true, so a
  pool checks out, retries and returns as in rc.10. Re-running a prepared
  statement on MySQL and MariaDB no longer sends COM_STMT_RESET.

### Schemas

- **`Model::default_collation()` reaches every table** (the pilot's R25). A
  model with a key into another schema lost it when its schema aliases were
  bound, so every table was created under utf8mb4's own default. It is now
  also diffed: a table under another default is reported by
  `verify_schema()` and given the model's by `ensure_schema()` with `ALTER
  TABLE ... COLLATE=`, which changes no column or row (new
  `OperationKind::alter_table_collation`). The fingerprint of a model with a
  default moves, so a database an earlier release built is read once and
  healed. The `__schemata_*` tables stay under utf8mb4's own default; their
  keys are binary or fixed ASCII.
- **A schema binding is recorded as the server compares its name** (the
  pilot's N5). Under `lower_case_table_names` = 1 or 2 the binding a model's
  keys used is recorded in `__schemata_meta` lower-cased, so binding `world`
  to `World_X` on one run and `world_x` on the next no longer reads as a
  move and a reason to read the whole schema again. A record an earlier release
  wrote with upper case in it is read once and rewritten.
- **A schema binding's name is checked before it is used.** A
  `SchemaBinding::name` that cannot be an identifier -- one holding a NUL, say
  -- is refused with `schema_error` along with the other binding problems,
  rather than as `std::invalid_argument` from the DDL that quotes it.

### Migrations

- **A content-hashed migration that changed says its content changed** (the
  pilot's N1). The refusal named its statements, which were never looked at;
  it now says the content changed and quotes the `content_hash` it has now.

### Documentation

- **What the pilot had to find out by trying** (N2, N4, F1-F10), now said
  where it is looked for. `migrate()`: a failed data-only migration leaves a
  history row with no step on MySQL and MariaDB and none on SQLite, and
  either may be corrected and run again without `allow_changed`; the
  data-only test reads past leading comments; the name of the schema lock,
  for `IS_USED_LOCK`. `Migration`: what a throwing loader leaves, that no
  statements is recorded as run, that a `content_hash` is hashed and never
  stored. `pending_migrations()` never loads. `recorded_fingerprint()` is
  `Model::fingerprint()` with keys into other schemas too, and
  `Model::add_table()` takes such keys. Every call aimed at another schema
  needs a default schema to go back to, and `information_schema` does.
  `Connection::last_insert_id()` after an explicit key or on a table without
  one, per engine, pinned by new tests. README: drop the schemas that hold
  keys before the ones they reference, and the model's default collation
  reaches tables already there.
- **Every API that takes an identifier from the caller is listed** in D8 and
  `<schemata/core/identifier.h>`: the bulk writes, the savepoints,
  `ensure_database()`, the target schema of the schema and migration calls,
  `SchemaBinding::name`, and the name-taking DDL builders of
  `<schemata/sql/ddl.h>`. Each is quoted by the same `quote_identifier()`.

### Bulk writes

- **Multi-row inserts and upserts** (the pilot's R28), in new
  `<schemata/query/bulk.h>`: `insert_many()` and `upsert_many()` for
  entities, `insert_rows()` and `upsert_rows()` for a table named with its
  columns and rows of `Value`s (an overload taking a `Model` checks a table it
  holds), and the same four on `Context`. `BulkOptions` carries
  `max_rows_per_statement`, and for an upsert `key_columns` (the primary key by
  default) and `update_columns` (every column written that is not a key, by
  default; empty leaves rows that are there alone). SQLite upserts with `ON
  CONFLICT (k) DO UPDATE SET c = excluded.c` or `DO NOTHING`; MySQL 8.0.19 and
  later with `... AS schemata_row ON DUPLICATE KEY UPDATE c = schemata_row.c`,
  older MySQL with `VALUES(c)`, MariaDB with `VALUE(c)`, and nothing to
  overwrite as `k = k` on the first key column rather than `INSERT IGNORE`. On
  those two the key must be the primary key or a unique index -- the server
  fires on any unique key -- and anything else is refused before it is sent;
  for a table the model does not hold, the server's are read with `SHOW
  INDEX`, which sees a `TEMPORARY` table, and a table not found in the
  connection's default schema is refused as such (`table` is a bare name; a
  schema-qualified `db.t` is not supported). An upsert keyed on a generated
  key sends NULL for a new entity (key 0), so each is inserted with a key the
  engine generates, whatever the `sql_mode`; a key of 0 always means a new
  entity, so a stored row keyed 0 cannot be reached by `upsert_many()`.
  Rows go as many to a statement as `max_rows_per_statement`, the parameters a
  statement may bind (new `Connection::max_parameters()`: SQLite's
  `SQLITE_LIMIT_VARIABLE_NUMBER`, 65,535 on the MySQL family) and, on the
  servers, nine tenths of `max_allowed_packet` allow; a row too large for any
  statement is refused, named. Full statements share one text and are prepared
  once through the statement cache. A call is all or nothing on a table that
  keeps transactions (InnoDB, SQLite): in a transaction of its own, or under a
  savepoint of its own (`schemata_bulk_` and a number, so a caller's savepoint
  is never replaced) in one already open. On MyISAM, MEMORY and the other
  non-transactional MySQL engines, rows written before a failure stay, and
  `BEGIN`, `ROLLBACK` and savepoints undo nothing. The change tracker is
  bypassed, and generated keys are not read back into the entities. Each
  engine's affected-row count is documented on `upsert_many()`.
  `insert_rows()` and `upsert_rows()` take table and column names from the
  caller: they are quoted as the model's are, and an empty one or one holding
  a NUL is a `query_build_error`. `driver::Connection::max_parameters()` is a
  new virtual, so a driver built outside this tree needs a rebuild (there is
  no ABI promise before 1.0).

### Connections

- **A savepoint name no identifier can be is refused up front.**
  `Connection::savepoint()`, `release_savepoint()` and `rollback_to()`, and
  the `Context` calls of the same names, refuse an empty name or one holding a
  NUL with `query_build_error` before anything is sent, where they raised
  `std::invalid_argument` from quoting it. New `detail::require_quotable()`
  is the check, for a driver built outside this tree to call too.
- **Re-running a prepared statement is one round trip on MySQL and MariaDB**
  (the pilot's R26). `Statement::reset()` no longer sends COM_STMT_RESET,
  which waited for a reply: results are stored client-side at execute and the
  driver sends no long data, so there is nothing on the server to reset.
- **A statement cache** (the pilot's R27), off by default:
  `Connection::set_statement_cache({.max_statements = N, .max_idle = ...})`.
  `prepare_cached(sql)` lends a statement kept by SQL text -- one Prepare,
  then only Executes -- and every statement Schemata runs for a query, a save
  or `execute_sql()` goes through it. Bounded by count (least recently used
  closed first) and by idle time, emptied on `reset_session()`, gone with the
  connection. A statement still lent out is not shared: the same SQL asked
  for inside the loop over its rows gets a second one. One whose run threw
  (new `Statement::failed()`), one given back while an exception unwinds,
  and one lent before the cache was emptied are closed rather than kept. A
  MySQL-family statement keeps the schema it was prepared under, so a `USE`
  sent through `execute()` (new `driver::switches_schema()`) and every call
  aimed at another schema empty the cache; a switch the library cannot see
  -- a `USE` inside a procedure, `mysql_select_db()` on a raw handle --
  needs `clear_statement_cache()` after it. A statement run again reads its
  result as the server describes it that run, so a column retyped since it
  was prepared reads as it is now, and a `SELECT *` over a table that gained
  a column is prepared again, under the session's schema as it is now, and
  returns it. The server has run the statement once by the time the client
  library refuses its result (CR_NEW_STMT_METADATA, 2057), and only a
  SELECT, TABLE or VALUES (new `driver::is_select()`) is sent again -- so it
  runs twice, and one that assigns a user variable, calls a function that
  writes, or takes `GET_LOCK()` does that twice. Anything else fails with an
  error saying the server ran it -- a MariaDB `INSERT ... RETURNING *` has
  inserted, and under autocommit committed -- rather than only the client's
  advice to execute it again; the statement, prepared again, runs the next
  time, and the connection is left free for its next statement. A column
  renamed under a kept `SELECT *`, with the number of columns unchanged,
  keeps its old name in `column_name()` on both clients, and `from_sql()`,
  which maps by name, would read two columns that swapped names into each
  other's fields. So DDL sent through the connection -- an ALTER, CREATE,
  DROP, RENAME or TRUNCATE (new `driver::changes_schema()`), through
  `execute()` or a prepared statement, on every engine, `ensure_schema()`'s
  and `migrate()`'s among it -- empties the cache as a `USE` does. CREATE
  and DROP TEMPORARY TABLE are DDL too, so code making a temporary table per
  request empties the whole cache each time (on SQLite as well, which would
  not need it). Only the first keyword is read, so DDL inside a `CALL` or a
  compound statement (`BEGIN NOT ATOMIC ... END`), run by `EXECUTE` or
  MariaDB's `EXECUTE IMMEDIATE`, or in a later statement of a
  multi-statement string is not seen; nor is DDL from another connection: a
  statement cached before it keeps its old column names (a changed number of
  columns or type is caught by the driver as above). Follow any of these
  with `clear_statement_cache()`, or `ConnectionPool::clear_statement_caches()`
  below. With the pool's default `reset_session_on_return = true` the cache
  is emptied on every return, so this lasts one lease at most. A kept result
  buffer grown past 64 KiB is released at the next run.
- **Pool options for what a checkout and a return cost** (N6-N10):
  `PoolOptions::validate_after` skips the ping for a connection returned
  recently; `connect_backoff` stops `acquire()` retrying a failed factory
  inside a window, rethrowing the factory's exception at once, type and error
  code as they were -- the same failure, rethrown to every caller inside the
  window; `reset_session_on_return = false` keeps the session, and with it
  prepared statements, across a return, rolling back only an open transaction;
  and `statement_cache` is given to every connection the pool opens. With the
  session kept, DDL one lease sent (counted by new
  `Connection::schema_changes_seen()`) empties every other connection's cache
  at its first checkout after that lease is returned, as does DDL the factory
  runs as it opens a connection; new
  `ConnectionPool::clear_statement_caches()` does the same for code that keeps
  a lease or a `Context` after DDL and wants the others current sooner, and
  for DDL the pool cannot see -- from another process, a migration tool or a
  connection opened without the pool, or hidden as above. The defaults are
  unchanged. `pool.h` now says what each costs in round trips, and that a held
  lease is not checked again.

## v0.1.0-rc.10 -- 2026-09-29

The rest of the pilot's second list: R15, R18, R20, R21, R22, R24 and the R14
addendum.

### Upgrading from rc.9

- **The history table gains two nullable columns**, `note` and `applied_by`,
  the first time `migrate()` runs. On MySQL and MariaDB that needs ALTER; a
  user without it migrates as before and records neither. Nothing recorded
  is changed, and no fingerprint moves: a database rc.9 recorded one for is
  not read again. rc.9 joins the upgrade baselines.
- **A NOT NULL column with no default is refused on a table with rows**,
  before anything runs, naming the column. SQLite used to fail partway
  through `ensure_schema()`; MySQL and MariaDB refused it as destructive, and
  under `allow_destructive` still fill each row with the type's zero.
- **`ensure_schema()` asks each such table whether it has rows**, one
  `SELECT 1 ... LIMIT 1` per table, and only for those operations.

### Schemas

- **`table_exists(conn, table, schema = {})` and `schema_exists(conn, name)`**
  (the pilot's R22 and its R14 addendum), one catalog query each and allowed
  inside a transaction. A base table only -- on MariaDB a system-versioned one
  counts -- never a view or a session's temporary table; names compare as the
  engine compares them. `schema_exists` and a named schema are MySQL and
  MariaDB only. A key into another schema now finds a system-versioned table
  there as well.
- **A NOT NULL column with no default is settled before anything runs**
  (the pilot's R15). `ensure_schema()` asks the table: empty, the column goes
  in -- on SQLite by a rebuild, since its ADD COLUMN refuses one with or
  without rows -- and with rows it is refused, naming the column and the two
  ways through, a DEFAULT or a before_schema migration that adds it
  nullable, backfills and tightens it. On MySQL and MariaDB
  `allow_destructive` still has the server fill each row with the type's
  zero. `SchemaOperation::needs_empty_table` marks such an operation in a
  diff, which reports it destructive on every engine, with
  `severity_when_empty` beside it. An identity column is not one: the engine
  numbers the rows. On MySQL and MariaDB a row inserted between the question
  and the ALTER is zero-filled; the window cannot be closed there.
- **A CHECK can be retired** (the pilot's R24): `e.retire_check("level >= 1")`
  or by constraint name. A live CHECK the model does not declare is still
  left alone, as the database's own rule, until the model retires it; then
  `verify_schema()` reports it and `ensure_schema()` drops it as widening --
  `DROP CHECK` on MySQL, `DROP CONSTRAINT` on MariaDB or, for one MariaDB
  holds as a column's, a `MODIFY` of that column, and on SQLite a rebuild
  that keeps every row and does not count the CHECK as lost. A rule the model
  still declares is kept whatever the entry says. New `OperationKind::
  drop_check`, and `SnapshotCheck::column_level` for MariaDB. A model that
  retires nothing fingerprints as before.

### Migrations

- **The list need not hold what has run** (the pilot's R21), now documented
  on `migrate()` and tested: a recorded migration the list leaves out is not
  run or checked again, so a project may squash its history into a baseline
  and hand over only the baseline onward. It still anchors the order rule. A
  baseline alone builds a new database.
- **The history table records a note and who ran it** (the pilot's R20):
  `Migration::note` and `MigrateOptions::applied_by`, at most 255 bytes each,
  written when a migration is first started and read back on
  `AppliedMigration`. Neither is hashed. A history table made by an earlier
  release gains the two nullable columns the next time `migrate()` runs; on
  MySQL and MariaDB a user without ALTER migrates as before and records
  neither, until one who may ALTER runs.
- **A migration can be checked without being read** (the pilot's R18).
  `Migration::content_hash`, worked out by the caller -- a file's hash --
  is what the history records and compares when set, and
  `Migration::load_statements` produces the statements only when the
  migration has to run. Every pending loader runs before any migration does,
  and what it returns is held to the usual rules. A migration recorded under
  its statements' hash moves to its content hash quietly the first time,
  where the statements still match the record; otherwise it reads as the
  edit it is. A loader needs a content hash and no statements beside it.
  While a content-hashed migration is under way its record carries the hash
  of the statements it is running, so one that stopped partway resumes only
  if its loader still splits it the same way, and is refused as a partial
  edit otherwise. A dry run loads what it would run; neither run loads a
  before_schema migration recorded as inert.

## v0.1.0-rc.9 -- 2026-09-29

What the pilot's P4 move is blocked on: R16, R17 and R19.

### Upgrading from rc.8

- **Nothing reads differently.** No rules number moved and the history table
  is the one rc.8 made, so a database rc.8 recorded a fingerprint for is not
  read again. rc.8 joins the upgrade baselines.
- **A refused migration list is a `migration_history_error`**, derived from
  the `schema_error` rc.8 threw, so an existing `catch` still catches it. The
  message now quotes the migration's `origin` where one is set.
- **Every new field is appended, with a default.** A list that sets no phase
  and a call that names no schema behave as in rc.8.

### Schemas

- **One connection can manage several schemas** (the pilot's R19).
  `DiffOptions::schema` and `MigrateOptions::schema`, and a trailing `schema`
  on `verify_schema()`, `read_schema()`, `recorded_fingerprint()`,
  `applied_migrations()` and `pending_migrations()`, point one call at a
  schema other than the session's own -- a physical name, or where the call
  has bindings, an alias. The call reads, locks, records and changes that
  schema, and `SELECT DATABASE()` answers the same before and after, on every
  way out. It switches the session's default schema for the length of the call
  rather than qualifying names, so nothing the call touches can land in the
  schema the caller happened to be in. A schema the server does not have is
  refused by name. MySQL and MariaDB only; the connection needs a default
  schema of its own to return to, since MySQL cannot put a session back to
  having none. `Context::verify_schema()` takes the schema too.
- **The schema lock is named once, when it is taken**, and released by that
  name. It used to be worked out again at release from the session's schema,
  so a migration statement that switched schemas left the real lock held by
  the connection.

### Migrations

- **A refused migration list raises `migration_history_error`** (the pilot's
  R17), a `schema_error` as before, carrying `kind()` -- `changed`, `partial`,
  `out_of_order`, `case_twin`, `duplicate` or `malformed` -- `id()`, and for an
  edited migration `recorded_checksum()` and `current_checksum()`. A caller can
  name the file, wait or retry without reading the message.
- **`Migration::origin`**, say the file a migration was read from, is quoted
  beside its id in every refusal about it. Not recorded and not hashed.
- **Migrations have a phase** (the pilot's R16): `before_schema` to carry an
  existing database's rows into the shape the model is about to take -- a
  column replaced by one computed from a join -- and `after_schema` for seeds
  that need the model's tables. `MigrateOptions::phase` picks the pass, and a
  startup runs before_schema, `ensure_schema()`, after_schema over the same
  list. On a database with no tables a before_schema migration is recorded as
  run without running (`MigrateResult::inert`, zero steps), so a new database
  and an upgraded one reach the same schema; the question is asked again once
  an earlier migration of the call has run, so a list that builds the old
  shape itself still carries its rows. The order rule holds within a pass.
  `MigrationPhase::any`, the default, runs whenever `migrate()` is called, as
  every migration did before, and as a `MigrateOptions::phase` it means every
  pass; nothing changes for a list that sets no phase.

## v0.1.0-rc.8 -- 2026-09-29

The rest of the pilot's requirements for its move onto MySQL, R10 to R14.

### Upgrading from rc.7

- **Nothing reads differently.** No rules number moved, so a database rc.7
  recorded a fingerprint for is not read again, and a model that uses none of
  what follows fingerprints as it did. rc.7 joins the upgrade baselines.
- **Tables are still created under utf8mb4's own default collation**, not the
  database's -- see `default_collation()` below, which is new, rather than a
  change. Check any table rc.7 or earlier created in a database you made with
  a collation of its own.
- **A data-only migration now fails whole on MySQL and MariaDB.** A seed
  that stopped partway under rc.7 kept the progress it recorded and resumes
  from there, in one transaction.

### Migrations

- **A migration of data statements alone runs as one transaction on MySQL and
  MariaDB.** When every statement of a migration is an INSERT, UPDATE, DELETE,
  REPLACE, SELECT or WITH, `migrate()` runs the statements and records the
  migration complete inside one transaction. A seed that failed at statement
  150 of 260 used to leave 149 statements' rows committed and a world half
  written; it now leaves none, and running it again starts from the first
  statement -- corrected or not: a migration stopped before recording any
  statement may be edited without `allow_changed`, as on SQLite. The window
  the per-statement path has -- a process killed between a statement and the
  record of it -- is not there either. Detected per migration, from each
  statement's leading keyword (VALUES, TABLE and DO count as data too); a
  migration with one DDL statement, CALL, SET or `/*! */` comment in it records
  progress per statement as before. Asked for by the pilot (its R10).
- **A trigger, procedure or `BEGIN NOT ATOMIC` body is one migration
  statement.** The check that refuses `"A; B"` read every semicolon as a
  separator, so a body with more than one statement in it could not be
  migrated at all. It now counts `BEGIN ... END` in a statement that starts
  with CREATE or BEGIN NOT.

- **`split_script(text, dialect)` splits a script into statements** (the
  pilot's R13), in `<schemata/sql/script.h>`. A terminator counts only outside
  literals, quoted identifiers and comments, by the dialect's rules: on the
  servers `"` is a string, a backslash escapes, `#` and `-- ` are comments and
  `--1` is not, `/*! */` is kept as code, and `DELIMITER` changes the
  terminator as the `mysql` client does; on SQLite `"` and `[]` quote names, a
  backslash is a character, and a `CREATE TRIGGER` runs to the end of its body.
  Comments stay with the statement they precede, and a script left inside a
  literal, a comment or a SQLite trigger body is refused naming the line it
  opened on. What it returns goes straight into a `Migration`.

### Validation

- **`validate()` refuses the CHECKs the MySQL family refuses at CREATE TABLE**
  (the pilot's R12): one naming an AUTO_INCREMENT column (MySQL 3818), and one
  naming a column a foreign key's referential action writes to (MySQL 3823).
  MariaDB refuses both too, as 1901, so the rule holds for either server. The
  actions that count were tried on both servers: ON UPDATE CASCADE, and SET
  NULL or SET DEFAULT on either event. ON DELETE CASCADE deletes the row
  instead of writing to it and is accepted. A column is found by its tokens,
  quoted or bare, qualified or not, and never in a literal or a function's
  name.

### Collations

- **`Model::default_collation(alias)` sets the collation of every table a model
  creates** on MySQL and MariaDB (the pilot's R14). Worth knowing whether or
  not you use it: every table has always been created `DEFAULT
  CHARSET=utf8mb4`, and a table that names its character set takes that set's
  default collation -- `utf8mb4_0900_ai_ci` on MySQL 8.4, `utf8mb4_uca1400_ai_ci`
  on MariaDB 12 -- rather than the database's. A database created `COLLATE
  utf8mb4_0900_bin` did not reach the tables `ensure_schema()` made in it.
  With a default the table is created `COLLATE=` it, and so are the columns
  that name no collation of their own. Tables already there keep theirs. It
  must be a `utf8mb4_` collation mapped for each server the model runs on;
  `validate()` says so. It enters the fingerprint only when set, so a model
  without one hashes as before.
- **`ensure_database(connection, name, collation)`** creates a database if it
  is not there, under the character set of the collation given, and moves an
  existing one's default to it. Only the default: no table or column in it is
  touched. MariaDB's UCA-14 names, `utf8mb4_uca1400_ai_ci` among them, are
  found where MariaDB keeps them.

### Connections

- **`MySqlOptions` gained what a server deployment sets** (the pilot's R11).
  All of it defaults to what a connection did before.
  - `found_rows`: `CLIENT_FOUND_ROWS`, so an UPDATE reports the rows it
    matched rather than the rows it changed -- as SQLite always does.
  - `connect_timeout_seconds`, `read_timeout_seconds`,
    `write_timeout_seconds`. A read that times out ends the statement with a
    `connection_error` and the connection with it.
  - `ssl_mode` (`SslMode`: MySQL's `--ssl-mode` values), `ssl_ca`, `ssl_cert`,
    `ssl_key`. Oracle's client takes the modes as they are. Connector/C has
    fewer switches: its `preferred` is a plain connection unless a CA or
    certificate is given, and its `verify_ca` checks the host name as well.
  - `init_statements`, run on every new session and again after every session
    reset -- which a pool does on each return and which puts session variables
    back to the server's defaults. One that fails fails the connection, and on
    a reset leaves the session at the server's defaults; one that begins, ends
    or changes the handling of a transaction, `SET completion_type` included,
    is refused.
  - No reconnect option. A client library's automatic reconnect swaps in a
    fresh session without saying so, dropping the transaction and the settings
    above; a lost connection is reported, and replaced by the caller or by the
    pool's ping on checkout. `mysql.h` shows the pattern.
- **Any failure to connect is a `connection_error`.** A failed TLS handshake or
  an unknown authentication plugin was reported as a `query_error`, by its
  error code, though no query had been sent.

## v0.1.0-rc.7 -- 2026-09-29

### Upgrading from rc.6

- **The first run of this release reads every database once.** A foreign key
  is now compared on the schema it references as well as its table, which is a
  change to the rules a live schema is compared by, so the fingerprint's rules
  number moved and no recorded fingerprint matches. Nothing else about an
  existing database reads differently: every key into its own schema compares
  as it did.

### Keys into another schema

- **A key can reference a table in another schema, on MySQL.** Asked for by the
  pilot, which is moving three SQLite files onto one MySQL server so that the
  references between them can be real foreign keys.

  ```cpp
  e.references({"item_id"}, "world", "items", {"id"});
  e.references({"character_id", "account_id"}, "player", "characters",
               {"id", "account_id"})
      .on_delete(schemata::ReferentialAction::cascade);

  schemata::DiffOptions options;
  options.schema_bindings = {{"world", "hb_dev_world"}};
  schemata::ensure_schema(*db, model, options);
  schemata::verify_schema(*db, model, options.schema_bindings);
  ```

  - The model names the other schema by an alias. Which schema the alias means
    is given per run in `DiffOptions::schema_bindings`, so one model runs
    against `hb_dev_world` in one environment and `hbv_17_world` in the next.
    An alias nobody bound is refused, naming it.
  - The fingerprint hashes the alias and never the binding: one model has one
    fingerprint everywhere. The binding is recorded beside it, so a database
    whose keys were made against one schema is read again when bound to
    another, rather than trusted.
  - DDL writes ``REFERENCES `hb_dev_world`.`items` (`id`)``, each part quoted on
    its own. The reader reports the referenced schema of every key, and
    compares a key on its schema as well as its table, so a key into
    `world.items` is no longer taken for one onto a local `items`. A key into
    another schema that the model does not declare is proposed for dropping,
    as any undeclared key is.
  - Ensured out of order, the call says which schema to ensure first instead
    of passing on MySQL's 1824. It also refuses, before anything runs, a pair
    of integer columns of different width or signedness (3780), and a key onto
    columns that are not the other table's primary key or a unique index over
    exactly them, in that order (6125) -- the rule MySQL 8.4 applies by
    default. Where `restrict_fk_on_non_standard_key` is off, or the server has
    no such setting, as 8.0 has not, any index that begins with those columns
    in that order will do (1822). A unique index over
    `(account_id, id)` does not cover a key onto `(id, account_id)`. Bind the
    other schema's model as well -- `{"world", {"hb_dev_world", &world_model}}`
    -- and these are caught from the model before the server is asked anything.
  - A key another schema holds is read too, from the table it references. A
    change the server refuses while it stands -- dropping that table, dropping
    a column or index under the key, moving the primary key it references, or
    changing a referenced column's type, signedness, collation or
    AUTO_INCREMENT -- is refused before anything runs, naming the key and the
    schema it is in, whatever `allow_destructive` says. The key is not this
    schema's to drop. A string lengthened under such a key goes through while
    its length still fits the one byte that counts it, as MySQL allows:
    `VARCHAR(16)` to `VARCHAR(40)` does, to `VARCHAR(300)` is refused (1833).
    Each rule was tried against MySQL 8.4 rather than read from the manual.
  - MySQL only. `validate()` refuses such a key for SQLite and for MariaDB.
  - `references()` with an empty schema declares a key onto a table of this
    model by name, which is how a composite key is declared on any engine.
  - `verify_schema()` and `Context::verify_schema()` take the bindings as an
    optional last argument, so a model with no key into another schema calls
    both exactly as before.

### Also

- **`validate()` refuses two foreign keys of one name on MySQL and MariaDB**,
  which keep a constraint name unique across the schema; the second `CREATE`
  used to fail on 1826. It also names a key column the table does not have,
  and a key by name onto a table the model does not map.
- **Dropping an undeclared key on MySQL drops the index InnoDB made for it.**
  `DROP FOREIGN KEY` leaves that index behind, under the key's name, and the
  next run found it undeclared and dropped it -- a heal that took two runs.
- **The upgrade tests take over a database rc.6 built**, as well as the four
  older baselines, since this release changes how every MySQL key is read.

## v0.1.0-rc.6 -- 2026-09-17

- **A column change says what changed.** `alter column
  'status_effects.display_id': text -> text` was the whole report of a column
  that had become nullable -- true, and no use to anyone reading it. A type
  name carries a type, so everything else the differ compares now says so
  itself: nullability, length and padding, a decimal's digits, a timestamp's
  fractional digits, the values an enumeration allows, identity, the on-update
  clause, collation and SQLite's unsigned CHECK. The pair of type names is
  printed only where the type has actually changed. Reported by the pilot; the
  same wording reaches a SQLite rebuild, which lists its reasons.
- **Schemata's own two tables are STRICT on a new SQLite database.**
  `__schemata_meta` and `__schemata_migrations` hold nothing but storage
  classes and nothing but this library writes to them, so a database whose
  tables are all STRICT no longer has two that are not. Both are created with
  `CREATE TABLE IF NOT EXISTS`, so one an earlier release wrote is left exactly
  as it is, and neither is touched below SQLite 3.37.

## v0.1.0-rc.5 -- 2026-09-16

- **A model can make a SQLite table `STRICT`.** `e.strict()` in `describe()`,
  and every value is then held to its column's type, from any writer. Asked
  for by the pilot.
  - The columns of a `STRICT` table are declared as storage classes, which is
    all SQLite accepts there: a bounded string is TEXT, a `.decimal()` is REAL.
    SQLite enforced neither the length nor the digits anyway, and the model
    still carries both. A `STRICT` table's REAL matches the model's decimal.
  - Making an existing table `STRICT` is a destructive rebuild: a row already
    holding the wrong type fails the copy, and nothing changes.
  - A model that does not declare `STRICT` leaves a `STRICT` table alone, and
    a column it adds is spelled so that the table accepts it -- where before,
    `ADD COLUMN ... VARCHAR(16)` was refused by SQLite outright. A rebuild for
    another reason still names `STRICT` as lost.
  - Needs SQLite 3.37; `ensure_schema()` and `verify_schema()` refuse such a
    model below it. Nothing on MySQL or MariaDB.
  - A model that does not use it keeps its fingerprint, so no database is read
    again for it.

## v0.1.0-rc.4 -- 2026-09-16

The findings of the rc.3 pilot, which passed on all three of its databases.

### Upgrading from rc.3

- **The first run of this release reads every database once.** The model
  fingerprint now starts with a number for the rules a live schema is read and
  compared by, and this release changes them. A recorded fingerprint meant
  "in line, as the release that wrote it saw things", and a model that had not
  changed hashed the same -- so `ensure_schema()` trusted rc.3's record and
  skipped exactly the drift `verify_schema()` now reports. The fingerprint
  also changed between rc.1 and rc.3, as a side effect of hashing CHECKs; from
  here on a change is deliberate and listed.
- **That read can refuse to start.** A SQLite table keyed by text without
  `NOT NULL` is now drift, and destructive (below), so `ensure_schema()`
  refuses it until told otherwise. Check that the key holds no NULL, run once
  with `DiffOptions::allow_destructive`, and later runs are quiet again.

### Schema comparison

- **Two CHECKs match one conjunction, and one matches two.**
  `CHECK (x >= 0) CHECK (x <= 10)` and `CHECK (x >= 0 AND x <= 10)` refuse the
  same rows, so on every engine a table's CHECKs are now split at top-level
  `AND` and a declared CHECK is present when all its terms are. On SQLite the
  two spellings used to propose a destructive rebuild on every run; on MySQL
  and MariaDB, an `ADD CONSTRAINT` for a rule already enforced. A rebuild now
  names a constraint as lost only when one of its terms is enforced by nothing
  in the model. `OR`, `NOT` and `BETWEEN ... AND` are not split.
- **On SQLite, the model decides what `x >= 0` means wherever it appears.**
  rc.3 let a signed member declare it on the column; it may now declare it
  over the row as well, and an unsigned member matches a table that refuses
  negatives inside a larger rule. A signed member the model says nothing
  about is not reinterpreted, so a conjunction nobody declared is left
  alone, as any undeclared CHECK is.
- **A SQLite key is read as nullable when the table allows NULL.** A rowid
  table's `PRIMARY KEY` does not imply `NOT NULL`, and every key was read as
  NOT NULL whatever the table said -- so `name TEXT PRIMARY KEY` stored a NULL
  key, twice, while `verify_schema()` attested it as the model's. It is now
  drift. The rowid alias and `WITHOUT ROWID` tables do refuse a NULL, and read
  as they always did.
- **A unique index under another collation is drift.**
  `UNIQUE (name COLLATE BINARY)` over a `NOCASE` column let `Map` in beside
  `map` and matched the model all the same. An ordinary index's collation is
  still carried rather than compared.

### Names

- **A generated name that does not fit is shortened instead of refused.**
  `FK_`, `IX_`, `UX_` and `CK_` names, and the index `.unique()` implies, are
  built from table and column names and could pass 64 characters -- a
  65-character foreign key name made the pilot's model invalid on every
  engine. One that is too long now keeps 55 characters and gains `_` and eight
  hex digits of a hash of the whole. A name that fits is unchanged, so no
  existing database sees a rename. A name the model spells out is still
  refused when too long.

### Also

- **A run with nothing to do writes nothing.** The fingerprint row was
  rewritten on every run that read the schema -- with `ignore_fingerprint`,
  say -- so an `ensure_schema()` reporting nothing applied had still written to
  the database. It is now written only when it changes, which the first run of
  a release that changed it still does, operations or none. The `-wal` and
  `-shm` files are a different matter: they belong to the connection, which
  switches the file to WAL unless `SqliteOptions::wal` is off or `read_only`
  is on.
- **The SQLite amalgamation built here waits in milliseconds on Linux and
  macOS.** Compiled without `HAVE_USLEEP`, its busy handler slept a whole
  second at a time: a busy timeout under a second never retried at all, and
  the default five seconds bought five tries. Eight processes starting on one
  file could exhaust them between them, and now and then did, on the floor
  build. Windows and a distribution's SQLite were never affected.
- **The scaffolder writes a nullable SQLite key as a plain member** and says, in
  the comment it leaves, that `verify_schema()` reports the table until it is
  rebuilt. No model can declare a nullable key.
- **The upgrade tests take over a database rc.3 built**, as well as the three
  earlier baselines.

## v0.1.0-rc.3 -- 2026-09-16

- **`.check("x >= 0")` on a signed integer no longer drifts on SQLite.**
  That expression is, character for character, the CHECK SQLite uses to mean
  unsigned, and the reader -- which has no model -- takes every one on an
  INTEGER column back as an unsigned type. A model declaring the rule on a
  signed member therefore read as a column of the wrong signedness with its
  own CHECK missing: a destructive rebuild proposed on every run, re-creating
  the very constraint it said was absent. 45 of the checks in the schema that
  found rc.2's feature have that shape. The model now decides which reading
  is meant, and a signed column that declares no such rule still reports the
  one the table has.

## v0.1.0-rc.2 -- 2026-09-16

One feature, found by pointing the library at a real schema: 85 of that
schema's CHECK constraints live inside a CREATE TABLE, and a model had no
words for any of them.

### CHECK constraints

- **A model can declare a CHECK.** `.check("level >= 1")` on a column,
  `e.check("CK_booking_span", "ends_at IS NULL OR ends_at >= starts_at")` over
  the row. The expression is raw SQL, emitted verbatim, and comes from the
  model the same way a column default does -- there is no expression type
  behind it because the one this library has renders every value as a bound
  parameter, and DDL takes no parameters.
- **Two CHECKs are the same rule when they say the same thing, not when they
  read the same.** No engine stores the expression it was given: MySQL and
  MariaDB both keep the parse tree printed back out -- their own quoting,
  their own keyword case, a `_utf8mb4` introducer before every string literal,
  and brackets around every operator -- and SQLite keeps whatever spacing a
  hand-written migration used. So the differ parses both sides and compares a
  canonical form. A model may therefore adopt a database whose CHECKs were
  written by hand, years ago, in somebody else's style, without proposing to
  restate them.
- **An expression the parser does not know falls back to its token stream.**
  `CASE`, a subquery, a cast. That direction costs a rebuild that was not
  needed and says so out loud; the other direction -- two different rules
  looking like one -- would be a wrong answer from `verify_schema()`, and is
  never taken.
- **A CHECK the model does not declare is left exactly where it is.** Never
  proposed for dropping, on any engine: the same stance already taken towards
  a trigger, a view or a table nothing in the model mentions. Where a SQLite
  rebuild would destroy one anyway, it is named in the description, which is
  what makes that rebuild destructive.
- **Adding one is destructive**, because rows already there may break the rule.
  On the MySQL family it is an `ALTER TABLE ... ADD CONSTRAINT`; on SQLite,
  which has no ALTER for a constraint, it is a table rebuild.
- **MySQL before 8.0.16 is refused rather than trusted.** It parses a CHECK
  and enforces nothing -- no error, no warning -- so a table would be reported
  created, the rule would not exist, and every run afterwards would propose
  adding it again. `ensure_schema()` names the model instead. MariaDB has
  enforced them since 10.2.1, below this library's own floor.
- **The scaffolder writes them back out.** A CHECK SQLite recorded against a
  column becomes `.check(...)` on that column; anything else becomes
  `e.check(name, ...)`, named after the table where the database never named
  it -- arbitrarily, and safe to rename, because the name is not what the
  constraint is recognised by.

### Also

- **`ensure_schema()` no longer trusts the fingerprint past a changed CHECK.**
  The model fingerprint covers both kinds, so editing one re-reads the live
  schema rather than taking the fast path past the drift it was asked to heal.
- **`SnapshotTable::checks` carries structure** -- name, column, expression --
  rather than the raw `CHECK (...)` text. Source-breaking for anything that
  read it, which was reporting rebuild losses.
- **`tools/gcc_check.sh`** runs CI's portable leg locally against a WSL
  toolchain: GCC with `-Werror`, SQLite from the vendored amalgamation, no
  client library needed. It caught a `-Wshadow=local` in this work that MSVC
  compiled without a word.
- **`tools/sqlite_floor.sh`** does the same for the `sqlite-versions` leg,
  building against 3.34.1, 3.35.5 and 3.37.2. The vendored amalgamation is
  current, so an ordinary build says nothing about the floor -- and what
  changes below it is capability rather than syntax, since there is no
  `DROP COLUMN` before 3.35.
- **macOS and the seven-version server matrix moved to `workflow_dispatch`.**
  A push costs 11 CI jobs instead of 20. Both still run, on demand, which is
  what a tag should be preceded by.

## v0.1.0-rc.1 -- 2026-09-15

The first tagged release candidate: four rounds of adversarial hardening, a
version matrix across the engines each release supports, and upgrade tests
that open databases older builds wrote.

Nothing before this was released, so the entries below are not upgrade notes
from a shipped version. They are what a caller who has been building against
`main` will notice.

### Supported engines

- **SQLite 3.34 or newer, MySQL 8.0 or newer, MariaDB 10.6 or newer**, tested
  in CI at both `lower_case_table_names` settings. Below SQLite 3.35 there is
  no `DROP COLUMN`, so dropping a column is planned as a table rebuild and is
  destructive there.
- **MySQL 9 removed `MD5()`.** The schema lock names itself with SHA2 where
  MD5 is not available, and still shares a lock with older builds elsewhere.

### Transactions and the tracker

- **A transaction the server ended is refused rather than joined.** After a
  deadlock, a lock-wait timeout, a trigger's `RAISE(ROLLBACK)` or DDL's
  implicit commit, `save_changes()`, `save_within()` and `commit()` raise.
  `Connection::transaction_loss()` says which happened, and the pool resets a
  connection handed back with a transaction open.
- **A COMMIT that dies with its connection has an unknown outcome**, and says
  so. The MySQL family runs the COMMIT on the server, so a lost reply may mean
  the work was committed or rolled back; the keys and staged work are left
  alone for `commit_within()` / `rollback_within()` rather than withdrawn and
  written again by a retry. SQLite is unchanged: it knows its own outcome.
- **A failing statement that takes the transaction with it is reported as
  rolled back**, and is retryable. Only DDL keeps the "commits implicitly"
  wording, and only a stored procedure or a SQLite script leaves the outcome
  unknown. MariaDB's 1020 joins 1213 and 1205 as a rollback.
- **Transaction control sent as raw SQL inside a library transaction is
  refused before it is sent** -- COMMIT, ROLLBACK, BEGIN, START TRANSACTION,
  END, XA, `SET autocommit` -- naming the call to use instead.
  `ROLLBACK TO SAVEPOINT` still works. A stored procedure that commits or
  restarts the transaction cannot be seen from the client at all, which is
  documented rather than guessed at.
- **A returned pooled connection sheds its whole session**, not just its
  transaction: `mysql_reset_connection` and the configured character set on
  the servers, the busy timeout and foreign-key enforcement on SQLite. What
  SQLite cannot shed is documented.
- **A row can be removed and another added under the same key in one save.**
  The delete now runs before the insert, with its dependants, and an update
  still pointing at the removed row is refused before anything is sent.
- **`from_sql()` over a `CALL` returns its rows.** Result metadata is read
  after execute, and further result sets are drained so the connection stays
  usable.
- **A keyed UPDATE or DELETE that reaches more than one row raises
  `schema_error` and rolls back**, instead of reporting one statement saved.
  That happens when the model keys a table on columns the database does not.
- **`lock_timeout`**, a `query_error` subclass, is raised for `SQLITE_BUSY`,
  `SQLITE_LOCKED` and MySQL-family 1205: the one failure a plain retry cures.
  A deadlock (1213) keeps its own meaning and stays a `query_error`.

### Schema management

- **Primary keys are compared.** A model keyed on other columns than the table
  is a destructive change -- `ALTER TABLE ... DROP PRIMARY KEY, ADD PRIMARY
  KEY` on the MySQL family, a rebuild on SQLite -- where before it was
  invisible and attested clean.
- **A foreign key is lifted around a column it stands on.** Retyping,
  lengthening or re-collating a key column now drops each affected foreign key
  before the column work and adds it back after, at the severity of the column
  change. Neither server alters a column under a key, so this previously
  failed on every run.
- **A foreign key the engine cannot enforce is refused.** The storage engine is
  read, and `ensure_schema()` and `verify_schema()` refuse a model key on or to
  a table on MyISAM, Aria or MEMORY, naming the table and engine.
- **A new table's indexes arrive inside its `CREATE TABLE`** on MySQL and
  MariaDB, where every DDL statement commits on its own, so an interrupted
  first build can no longer leave a table standing without its unique index.
- **Tables the reader used to hide are read**: a server table named `sqlite_x`
  (only SQLite reserves that prefix) and MariaDB system-versioned tables.
- **A table renamed by case only keeps its foreign keys** on a folding server.
- **Adding or removing `on_update_now` alone is a widening change**, described
  as "on update clause added/removed" rather than "timestamp -> timestamp".
- **`validate()` refuses more**: table names beginning `sqlite_` or
  `__schemata_`, tables differing only in case, `fixed_length()` past 255,
  enumeration values the servers call equal or that hold a NUL, and SQLite
  trigger-name collisions. It stops refusing BINARY and VARBINARY indexes.
- **A SQLite rebuild refuses to lose what the model cannot declare.** The
  reader now reads the table's stored `CREATE TABLE`: a user CHECK, a UNIQUE
  constraint, a generated column, `DEFERRABLE`, `ON CONFLICT`, `WITHOUT ROWID`
  and `STRICT`. A rebuild that would drop any of them is destructive whatever
  its column changes were, and names each one -- where before a merely
  widening change took them away silently and then attested clean.
- **A rebuild keeps what it used to rewrite**: a column's declared type where
  both sides mean the same type (so `DATE`, `TIMESTAMP` and `NUMERIC(10,2)`
  survive, and readers such as Python's `PARSE_DECLTYPES` keep working), and
  an index's own `COLLATE` and `DESC`.
- **An index no model could declare is left alone** -- over an expression,
  over some rows, over a column prefix, or over a generated column. It used to
  read as an index the model had dropped, which made every later change to
  that table destructive.
- **The `on_update_now` trigger is keyed on the primary key**, so it works on
  a `WITHOUT ROWID` table and beside a column named `rowid`, and it uses `IS`,
  so a column holding NULL is stamped. A trigger in the old text is recognised
  and replaced as an additive heal.
- **A column a view still names cannot be dropped**, on either the in-place
  path or a rebuild, and `allow_destructive` does not lift it: that option
  covers losing rows, not leaving the rest of the database broken.
  `verify_schema()` refuses it by name as well, where it used to report the
  drop as ordinary drift and leave the deploy to be refused.
- **`INTEGER PRIMARY KEY` is identity** on SQLite whether or not AUTOINCREMENT
  follows it, so an insert stops storing key 0.
- **SQLite signedness is compared**, through the `CHECK (col >= 0)` that
  stands in for an unsigned type.
- **A new table whose foreign key references a column the same run retypes**
  is created bare and gets its keys once the column has changed.
- **A virtual table and its shadow tables are never dropped as extras.** An
  FTS5 table stores its index in `..._data`, `_idx` and `_content` tables the
  model cannot map; `drop_extra_tables` proposed dropping them, and dropping
  one corrupts the table that owns it. A table that really is extra is still
  dropped.
- **A change MariaDB will not make to a system-versioned table is refused**
  before the server refuses it, naming the operations and the setting.
- **The MySQL-family migration history key is `VARBINARY(760)`.** An existing
  `VARCHAR(190)` key is converted by a one-time `ALTER TABLE` on the next
  `migrate()` run by a user with the ALTER privilege; a user without it keeps
  the old key and migrates as before.

### Values and queries

- **A date or timestamp no engine can read back is refused before it is
  stored**: an unset `schemata::date{}` (which renders as `0000-00-00`), a day
  its month does not have, or a year outside 0000-9999. Previously MariaDB and
  SQLite stored these and every later read of the row threw.
- **`conversion_error`** is raised when a stored value cannot be read as the
  type it maps to, and the materialiser names the column. The value parsers
  raised `std::invalid_argument`, from outside `schemata::error`.
- **A total past the int64 range raises** on the MySQL family instead of
  reading as 0, naming what the server sent. SQLite already refused it.
- **`AVG` returns the same double on every engine.** On the MySQL family the
  average is taken over `column * 1E0`, where whole numbers previously
  averaged as DECIMAL rounded to four places.
- **`Context::find()` returns an untracked copy**, which is what it always did;
  its documentation said otherwise. Pass the object to `track()` to save
  changes to it.
- **A column default never applies to a row Schemata inserts**, which is also
  unchanged and now documented: the INSERT names every mapped column.

### Scaffolding an existing database

- **SQLite columns scaffold by their declared type, not their affinity.**
  `DATETIME` and `TIMESTAMP` become `schemata::timestamp`, `DATE` becomes
  `schemata::date`, `BOOLEAN` becomes `bool`, and anything unrecognised
  becomes `std::string`. They used to become `double`, so
  `'2019-03-18 14:45:10'` read back as `2019`. The differ accepts either
  reading, so a model scaffolded from a database does not drift against it.
- **An untyped column becomes `std::string`** rather than a blob, with a
  comment saying so.
- **A column's literal default becomes the member's starting value**, so a
  freshly constructed entity carries what the database would have filled in.
- **The scaffolder refuses to write a model its own `validate()` rejects**,
  listing every problem. Virtual tables and their shadow tables, generated
  columns, and indexes no model can express are left out with a comment and
  named on stderr instead of being emitted as code that does not compile.
- **`BIT(n)` maps to an unsigned integer** and round-trips on both servers.
  Generated server columns get no member, since writing one fails every
  insert.
- **Reading a value other than 0 or 1 into a `bool` is refused** with a
  `conversion_error` naming the column and value, rather than silently writing
  1 back over it. A `TINYINT(1)` holding 5 is a value the model cannot carry,
  not a true.
- **A foreign key onto a table outside the scaffold becomes a comment**, not a
  `belongs_to<Parent>` naming a type no generated header declares. The key is
  listed in `omissions()` so the CLI prints it; scaffold the parent as well and
  it is a relationship again.
- **A MySQL column default reads back as the SQL that produces it.** MySQL
  reports a literal's value where MariaDB and SQLite report its SQL text, so a
  scaffolded `.default_sql("x")` rendered invalid DDL and a model declaring
  `.default_sql("'new'")` drifted for ever. Literals are now quoted on MySQL
  too, and an expression default is told apart by `DEFAULT_GENERATED`.
- **The CLI only reads.** It opens the database read-only, so it neither
  switches an application's journal mode to WAL nor creates a database when
  the path is wrong -- it says the file is not there. `SqliteOptions::read_only`
  exposes the same for callers.
- **The CLI accepts any path the filesystem does**, including non-ASCII ones.

### Packaging and tools

- **`Schemata::mysql` and `Schemata::mariadb` cannot share a binary.** Their
  client libraries export the same symbols, so linking both bound every call to
  whichever the linker read first. Refused in CMake and again at link time.
- **The archives require C++20 of whoever links them.** `Schemata::core`
  declares `cxx_std_20` as a public compile feature, so the standard arrives
  through the link interface. Without it a consumer compiled at its compiler's
  default and met the public headers as a parse error in `sql/dialect.h` --
  through `add_subdirectory`, `FetchContent` and the installed package alike --
  unless it happened to set `CMAKE_CXX_STANDARD` itself.
- **`Query` and `from<T>()` refuse a temporary `Model`** at compile time.
- The scaffolder names on stderr what it skipped: views, and anything else the
  reader does not scaffold.

### Tests

- The suite runs its cases in a worker process, so a test that crashes is
  reported as a crash and the rest of the suite still runs, rather than every
  later result in that suite being lost with the process. A filter that matches
  nothing fails, and every suite has a CTest entry.
- Upgrade tests build the three previous hardening baselines and check that
  databases they wrote are taken over unchanged, and that a changed model
  applies to them.
- A scaffold of an adopted database is compiled, not only compared as text, so
  output that reads correctly but does not build fails the suite.
- CI builds both Debug and Release on all three platforms. It built only Debug
  before, so no warning that needs an optimiser was ever seen -- including one
  in `<schemata/context/context.h>` that broke a consumer's Release build with
  `/WX` and a transaction body that throws.
- A consumer that vendors the repository with `add_subdirectory` is built and
  run on all three platforms, beside the one that consumes the install.
  Neither names a C++ standard, so both hold the archives to carrying C++20
  into whoever links them.
