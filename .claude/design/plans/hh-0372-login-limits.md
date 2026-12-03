# HH-0372: limits on failed logins

_Proposal, 2026-11-30 (server editor). No code. The ticket keeps the ask; this file keeps the options. Values marked "proposed" are the user's to pick._

## Contents

- Today: what the server does now.
- Originals: 2.20 and 3.82.
- Options: what to count, what to do at the limit, the log cap.
- Recommendation, and the questions for the user.

## Today (read from code, 2026-11-30)

- A login connection is closed after its first message (`CGame::msg_process`, Source::LogServer). A limit per connection therefore already exists (one attempt) and can do no more; a guesser opens a new connection each time.
- Five requests check a password, all through `LoginServer::AccountLogIn`: login, create character, delete character, change password, enter game. `create_new_account` checks none and is uncapped.
- The version gate covers login and enter game only. Create, delete and change password take a guess without it, and in Debug the build proof is not enforced at all. A limit on login alone would be walked around: it belongs where all five pass.
- A guess costs one indexed account query, and one salted SHA-256 when the account exists (`password_hash.h`, one round). Guessing speed is bounded by connections and not by the hash.
- Log lines a peer forces without a cap: `Account Request Login`, `Account not found`, `Password mismatch`, the three `Request ...` lines of create, delete and enter game, `Request change password`, the two account-creation lines (`Request create new Account`, `Account creation failed`), the two "does not own" security lines (these need a right password), `Invalid creation stats` and `Unknown login message` (game.cpp, needs nothing).
- `request_login` tells an unknown account (NotExistingAccount) from a wrong password, as 2.20 does. The other four do not.
- The game port already bans an address (permanently, in player.db) when it holds more than nine game connections (`accept_from_async`). That is a connection limit and not a login limit.

## Originals

- **2.20** (Original-Helbreath, 2.20-Documentation `research/servers/official-mainserver.md` sections 3.1 and 7; pseudo-code in 2.20-Main-Log-Server-Source `decomp/RequestLogin.c`):
  - No failed-attempt counter appears in the login path: a mismatch is answered and logged ("Account(%s) Password Wrong", with the password as an argument), and nothing is recorded [V for the steps].
  - There is a 5-minute block list by account, checked before the password (reply REJECT). It is filled by BLOCKACCOUNT, accepted only from hard-coded admin addresses [V strings and ids, I purpose]. An account file can also carry a block date.
  - So 2.20 limits by an operator's decision and never by counting failures. Other fillers of the block list were not looked for in the binary.
- **3.82**: the bundle has no login server source, only `MainServer.exe` (History, `executables/3.82-bundle`). Unverified.
- Under d-055 a counted limit is new behaviour that neither source is known to have, so the choice is the user's.

## Options

### What is counted

| Option | Stops | Cost |
|---|---|---|
| A. per connection | nothing new (one message each) | none |
| B. per address | one machine guessing, on any account | players behind one address share the allowance |
| C. per account, hard lock | guessing spread over addresses | anyone can lock a player out by failing on purpose: conflicts with the ticket's done-when |
| D. per address and account | one machine on one account | a machine can still try one password on many accounts |
| E. B, plus a soft account limit: after many failures from several addresses, only addresses that logged in to that account recently may try | spread guessing, without locking out the player at home | a player on a new address waits while under attack; more state |

### What happens at the limit

1. **Refuse before the query and the hash**, until the allowance refills (proposed 10 failures at once, then one more each 30 seconds, per address). A right password does not refill it, or an attacker with one account of their own could reset it between guesses. A correct login still works while any allowance is left, and only failures spend it.
2. **Delay the answer.** Would hold login slots (2000) open, and an attacker can open more connections. Not recommended.
3. **Ban the address** for a fixed time (5 minutes would mirror 2.20's block). Simpler to explain, harsher on a shared address.

The reply at the limit: the login screen has no "too many attempts" text. PasswordMismatch needs no client change, but tells a player with the right password that it is wrong. A new `login_fail_reason` (too_many_attempts = 9) sent with PasswordMismatch is the truthful form: an older client ignores the byte, so no protocol bump; the client passes the packet to `show_log_result` in its PasswordMismatch cases and adds one text line.

### Log cap

- Each of the lines above gets a `refusal_log_limiter` of its own (5 a minute, the rest counted and reported once), as `refuse_version` and `refuse_short_request` already have. A success line stays uncapped and moves after the password check.
- The limiter is per kind of line and not per address, so during a flood one honest failure may be counted and not shown. Reaching the limit writes one capped security line with the address.
- `Unknown login message` gets the same cap; HH-0367 covered only the game connection's line. The general-log `Unknown message` line in `client_common_handler` has none either, and fits the same change.
- Passwords are never logged (2.20 did).

## Recommendation

B with action 1, at `AccountLogIn`, so all five requests spend one allowance:

- State: in memory, a bounded map of address -> (allowance, last refill); proposed 4096 entries. An entry at full allowance is dropped; at the cap the entry nearest to full is dropped. A restart clears it. No database change, so `sql_release` is untouched.
- Cost bound: while the map is full, storing a new address scans it, 38 to 107 us on the game thread at 4096 entries (measured 2026-11-30: 2000 evictions in 77, 133 and 214 ms, the last beside a compile, Windows Release). It takes 4096 addresses with a failure outstanding, then one new address per scan.
- Values: 10 failures, then one per 30 seconds. That leaves about 2,900 guesses a day per address (derived: 86400 / 30 + 10) and lets a player mistype ten times in a row. As constants, not config keys, until an operator needs them.
- Only a wrong account or password spends it. A database failure must not: `AccountLogIn` returns NoAcc for one, so it needs a result of its own first.
- The reason byte above, in the same change, so a refused player is told to wait.
- `create_new_account`: an allowance of its own per address, spent by accounts created (5, then one per 10 minutes). A `name_taken` answer spends a second one with the login values (10, then one per 30 seconds), so a player trying names loses no creation and probing still stops (PM, HH-0372 layer 3 review). Out of either, creation is refused.
- The log caps, whatever else is chosen. They need no decision and can go first.
- E later, only if spread guessing is ever seen. C never.

Files: `login_server.cpp/.h`, a new `login_attempts.h/.cpp` beside it, `net_messages.h` (one enum value), `overlay_log_res_msg.cpp`, the PasswordMismatch cases in `screen_login.cpp` and `screen_select_character.cpp`, `lan_eng.h`.

## Questions for the user

1. The limit: address allowance (recommended), a 5-minute address block, or log caps only?
2. The values: 10 failures, then one per 30 seconds?
3. Limit account creation as well (5, then one per 10 minutes)?
4. May login answer an unknown account and a wrong password alike? 2.20 tells them apart, and so do we; left as it is unless asked.
