#pragma once

// Internal. Not installed and not part of the public interface.

#include <string>
#include <string_view>
#include <vector>

namespace schemata::detail {

/// A CHECK expression reduced to the one spelling it is compared by.
///
/// No engine keeps the expression it was given. MySQL and MariaDB both store
/// the parse tree printed back out: the identifiers come back in the server's
/// own quotes, the keywords come back in the server's own case, every string
/// literal grows a `_utf8mb4` introducer in front of it, and the operators
/// come back fully parenthesised. SQLite keeps the text verbatim, which means
/// it keeps whatever spacing and quoting a hand-written migration used. So
/// `level >= 1` is stored three ways by three engines and none of them is the
/// way it was written.
///
/// Comparing that text is therefore hopeless, and comparing it badly is worse
/// than not comparing it: a differ that reads back a constraint it cannot
/// recognise proposes to add one that is already there, and on SQLite adding
/// a CHECK means rebuilding the table. Every run. So the expression is parsed
/// and printed again in one canonical form -- identifiers unquoted and
/// uppercased, keywords uppercased, introducers dropped but `_binary`, which
/// changes what the literal is, and every operator parenthesised whether it
/// needed it or not -- and the two canonical forms are what get compared.
///
/// Where a server prints a rule in another shape that means exactly the same,
/// both shapes reach one form: `NOT` over a comparison is the inverse
/// comparison (`NOT (a > 5)` is `a <= 5`) and over an IS the other IS;
/// `a NOT LIKE b`, `NOT IN` and `NOT BETWEEN` are the NOT of the positive;
/// `&&` is AND; TRUE and FALSE are 1 and 0, but after IS; `DATE'x'` is
/// `DATE 'x'`; and CASE is parsed. With `mysql_family`, and only there, where
/// the functions are the MySQL family's: `MOD(a, b)` and `a MOD b` are
/// `a % b` (on SQLite `mod()` is `fmod`, another function), `regexp_like(a,
/// b)` is `a REGEXP b`, and the functions `ucase`/`lcase` are `upper`/`lower`
/// -- a column of either name is itself. What
/// the server alone knows -- MariaDB's `LENGTH` being `octet_length`, a cast
/// printed with its character set -- the differ asks the server about. See
/// `SnapshotTable::canonical_checks`.
///
/// **What it does not do is understand SQL.** An expression it cannot parse
/// falls back to the flat token stream, parentheses and all. That direction
/// is the safe one: two spellings of the same thing may then look different,
/// which costs a rebuild that was not needed and says so out loud. The other
/// direction -- two different rules looking the same -- would be a silent
/// wrong answer from `verify_schema`, and this never takes it.
///
/// `backslash_escapes` is for the MySQL family, where a backslash in a string
/// literal escapes the character after it -- and where the server prints a
/// literal back with its own escapes, `'it\'s'` for the `'it''s'` it was
/// given. Both sides of a comparison are read with the same setting, so a
/// model's literal and the server's print of it arrive at one value.
[[nodiscard]] std::string normalise_check(std::string_view expression,
                                          bool             backslash_escapes = false,
                                          bool             mysql_family      = false);

/// A MySQL `CHECK_CLAUSE` as the server printed the expression.
///
/// MySQL escapes the printed expression once more for the catalog: every
/// quote and backslash in it comes back behind a backslash, so
/// `CHECK (x <> '')` reads `` (`x` <> _utf8mb4\'\') ``, and a literal
/// holding `it's`, printed `'it\'s'`, reads `\'it\\\'s\'`. This takes that layer
/// off -- the escapes `server_escape` knows, which are the ones measured there
/// -- leaving the expression `SHOW CREATE TABLE` shows. A clause holding a
/// quote no backslash escapes is not in that form, and is returned as it is:
/// MariaDB never adds the layer.
[[nodiscard]] std::string mysql_check_clause(std::string_view clause);

/// The rules a CHECK expression enforces, one per top-level AND, each in the
/// canonical form above.
///
/// `CHECK (x >= 0) CHECK (x <= 10)` and `CHECK (x >= 0 AND x <= 10)` refuse
/// exactly the same rows. A row fails a CHECK when the expression is false and
/// passes when it is true or NULL, and under SQL's three-valued logic `a AND b`
/// is false exactly when one of `a` and `b` is -- so splitting a conjunction
/// into separate constraints, or joining separate constraints into one, never
/// changes what a table accepts. Comparing these rather than whole expressions
/// is what lets a model say it either way.
///
/// Only AND. OR, XOR and NOT do not distribute that way, and are one term.
/// An expression that does not parse is one term, in its fallback form.
///
/// `backslash_escapes` and `mysql_family` as for `normalise_check`.
[[nodiscard]] std::vector<std::string> check_terms(std::string_view expression,
                                                   bool             backslash_escapes = false,
                                                   bool             mysql_family      = false);

} // namespace schemata::detail
