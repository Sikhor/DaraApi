# Windows handoff for QuestXAdmin progress resets

**PASS — 23 integration tests passed, 0 failed, 0 skipped.** Final run on 2026-12-25.
The real suite took 24.497 seconds, or 32.24 seconds including database setup and teardown.
`make build` and both C++ unit targets also passed. No deployment took place.

**Important for Unreal:** a reset can commit after HTTP 503. Persist the original
moderator, quest ID, scope, token, UUID and confirmation. Retry only that identical
command after uncertain delivery. Stop on 409. Never automatically preview and execute
a replacement command. On success refresh the requesting moderator if
`moderatorReset` is true. Other players refresh normally. No broadcast is needed.

## Environment and scope

MySQL Community Server 8.4.13 on Linux, schema `test_qx_reset`, UTC +00:00,
autocommit enabled. A private temporary data directory and Unix socket were used
with MySQL networking and MySQL X disabled. The API listened on loopback.
No production connection, backup, shared database or test double was used.
No caller transaction wrapped a procedure. Lock tests used separate fixture connections.

Installed the supplied Factions, Quests, QuestXPlayer and QuestXReset installers unchanged.
The reset installer SHA-256 was
`4e3fc6674bbe0dc96af7a058426e7aa236f1f81f6f6c2b7e5346ea8c7147ff8f`.
Confirmed `sp_QuestAdminPreviewReset`, `sp_QuestAdminResetProgress`,
`sp_QuestResetInternal`, `QuestResetReceipts` and `QuestResetAudit`.
The API account had procedure-specific EXECUTE only. Calling the helper directly
failed with MySQL 1370. Its attempted HTTP path returned 404.

Executed real HTTP requests through JWT verification, the Linux service, Connector/C++,
the Windows procedures and JSON serialization. Used real player Bootstrap,
GetNPCAvailability, GetForQuestGiver, Start, ApplyEvent and Abandon endpoints.
The fixtures also used real publication and failure routines. Expiration used a
backdated deadline followed by Bootstrap. A future stored deadline on a current
version completion exercised cooldown removal. Synthetic rows supplied high volumes.
The inventory table was an unchanged sentinel because the game inventory schema was
not supplied. Live inventory, Apache/TLS, Unreal UI, refresh and broadcast behavior
were not executed.

## HTTP contract

- POST `/api/QuestXAdmin/PreviewQuestReset`
- POST `/api/QuestXAdmin/ResetQuestProgress`

Use the existing external prefix `https://gameinfo.daraempire.com/api/v001/daraapi`
when routed through the configured gateway. Tests used the paths directly on loopback.
Send `Content-Type: application/json` and `Authorization: Bearer <JWT>`.
The HS256 JWT needs issuer `dara-game-server`, audience `dara-api`, valid times,
the signed `quest_admin` role and current signed `characterName`. Only this name
becomes SQL `pModerator`. The player server JWT is rejected for these routes.
Body identity fields are rejected, and an injected moderator header had no effect.

Preview takes only `questId` and case-sensitive `scope` (`Self` or `AllCompleted`).
Execution adds the unchanged SQL `impactToken`, a non-nil lowercase hyphenated
`requestId` UUID and `confirmation` equal to the empty string for Self or the
exact quest ID for AllCompleted. No extra fields or query string. Responses use
`Cache-Control: no-store`. Successful bodies are flat and omit the optional
`success` field. Counts and version are integers, flags are booleans. Preview
tokens matched direct SQL and were lowercase 64-character hexadecimal strings.
They are redacted below.

## Captured HTTP 200 responses

Self preview

```json
{"questId":"TEST_QuestReset","questVersion":2,"scope":"Self","activeExcluded":0,"historyRecords":2,"currentStatus":"Completed","canAbandon":false,"eligibleCharacters":1,"dependentQuests":1,"canReset":true,"reasonCode":"OK","impactToken":"<redacted>"}
```

Active preview, accepted version 1

```json
{"questId":"TEST_QuestReset","questVersion":2,"scope":"Self","activeExcluded":1,"historyRecords":0,"currentStatus":"Active","canAbandon":true,"eligibleCharacters":0,"dependentQuests":1,"canReset":false,"reasonCode":"ACTIVE_ATTEMPT","impactToken":"<redacted>"}
```

Protected active preview, accepted version 2

```json
{"questId":"TEST_QuestReset","questVersion":2,"scope":"Self","activeExcluded":1,"historyRecords":0,"currentStatus":"Active","canAbandon":false,"eligibleCharacters":0,"dependentQuests":1,"canReset":false,"reasonCode":"ACTIVE_ATTEMPT","impactToken":"<redacted>"}
```

Self reset

```json
{"questId":"TEST_QuestReset","questVersion":2,"scope":"Self","activeExcluded":0,"historyRecords":2,"requestId":"a0f1ef22-b90c-4e5c-9a72-141175516544","resetCharacters":1,"moderatorReset":true,"replayed":false}
```

AllCompleted preview

```json
{"questId":"TEST_QuestReset","questVersion":2,"scope":"AllCompleted","activeExcluded":1,"historyRecords":7,"currentStatus":"AllCompleted","canAbandon":false,"eligibleCharacters":5,"dependentQuests":1,"canReset":true,"reasonCode":"OK","impactToken":"<redacted>"}
```

AllCompleted reset

```json
{"questId":"TEST_QuestReset","questVersion":2,"scope":"AllCompleted","activeExcluded":1,"historyRecords":7,"requestId":"308fc2ae-1604-450f-9b9d-8face5e31ef0","resetCharacters":5,"moderatorReset":true,"replayed":false}
```

AllCompleted reset by an unaffected moderator

```json
{"questId":"TEST_QuestReset","questVersion":2,"scope":"AllCompleted","activeExcluded":1,"historyRecords":7,"requestId":"d90e1c97-6c5e-4c4e-8ba5-3b788e022716","resetCharacters":5,"moderatorReset":false,"replayed":false}
```

Independent Self command before retry

```json
{"questId":"TEST_QuestReset","questVersion":2,"scope":"Self","activeExcluded":0,"historyRecords":2,"requestId":"5dbebd33-3b9c-490f-8c35-b6ebcd3ce933","resetCharacters":1,"moderatorReset":true,"replayed":false}
```

Exact retry after a new pickup

```json
{"questId":"TEST_QuestReset","questVersion":2,"scope":"Self","activeExcluded":0,"historyRecords":2,"requestId":"5dbebd33-3b9c-490f-8c35-b6ebcd3ce933","resetCharacters":1,"moderatorReset":true,"replayed":true}
```

## Captured HTTP errors

The first column is the HTTP status. Each body is a separate response.

| HTTP | JSON body |
| --- | --- |
| 400 | `{"errorCode":"IMPACT_TOKEN_INVALID","message":"Invalid quest impact token.","success":false}` |
| 400 | `{"errorCode":"INVALID_QUERY_PARAMETERS","message":"Use the JSON request body.","success":false}` |
| 400 | `{"errorCode":"INVALID_REQUEST","message":"Invalid quest reset request.","success":false}` |
| 400 | `{"errorCode":"RESET_CONFIRMATION_INVALID","message":"Invalid reset confirmation.","success":false}` |
| 400 | `{"errorCode":"RESET_SCOPE_INVALID","message":"Use Self or AllCompleted.","success":false}` |
| 401 | `{"errorCode":"UNAUTHORIZED","message":"A valid bearer token is required.","success":false}` |
| 403 | `{"errorCode":"FORBIDDEN","message":"Quest administrator access required.","success":false}` |
| 403 | `{"errorCode":"MODERATOR_REQUIRED","message":"Moderator identity required.","success":false}` |
| 404 | `{"errorCode":"QUEST_NOT_FOUND","message":"The requested quest does not exist.","success":false}` |
| 405 | `{"errorCode":"METHOD_NOT_ALLOWED","message":"Use POST for this endpoint.","success":false}` |
| 409 | `{"errorCode":"ACTIVE_ATTEMPT","message":"An active quest attempt prevents reset.","success":false}` |
| 409 | `{"errorCode":"IMPACT_CHANGED","message":"Quest impact changed. Review the impact again.","success":false}` |
| 409 | `{"errorCode":"NOTHING_TO_RESET","message":"No completed progress to reset.","success":false}` |
| 409 | `{"errorCode":"REQUEST_ID_CONFLICT","message":"The reset request ID is already in use.","success":false}` |
| 409 | `{"errorCode":"RESET_TOO_LARGE","message":"The reset exceeds the allowed size.","success":false}` |
| 415 | `{"errorCode":"UNSUPPORTED_MEDIA_TYPE","message":"Use application/json.","success":false}` |
| 503 | `{"errorCode":"DATABASE_UNAVAILABLE","message":"Database unavailable.","success":false}` |

The 401 responses included `WWW-Authenticate: Bearer`. The 405 responses
included `Allow: POST`. All 11 requested domain codes matched their HTTP
statuses. For malformed inputs rejected before SQL, direct calls independently
confirmed the corresponding SQLSTATE 45000 signals. A case mismatch between
an existing character and the signed name also exercised SQL `INVALID_REQUEST`.
Missing, expired, wrong-key and wrong-audience credentials, absent admin role,
forged identity, malformed JSON, duplicate and extra fields, types, lengths, case,
confirmation and UUID checks passed. No SQL details, keys or tokens appeared
in the checked API errors or logs.

## Database integrity and concurrency

- Published version 1 had Wolf objective 11 and allowed abandonment. Version 2
  had Spider objective 22 and prohibited it. The Self moderator lost one current
  row, the associated steps and two history rows. A new Start used a new ID and
  version 2 with zero progress. The previous earned and pending grants stayed
  intact. Completing again added a third grant.
- The NPC procedures removed the dependent QuestCompleted offer on reset and
  restored it after completion. The test deliberately included one dependent
  quest, so the preview showed 1. Active, protected active, active repeat and
  empty cases blocked correctly. Abandon followed by reset and reacceptance
  passed, as did abandoned-only, failed, expired, cooldown and history-only resets.
- An independent cohort query identified five eligible characters and seven
  history records. Completed then abandoned and history-only completions counted.
  One active repeat counted as excluded. Two first-time active characters did
  not count. All three active records, accepted versions, attempts, objective
  counters, deadlines, prior history and revisions survived unchanged. Failed,
  expired, abandoned-only and never-started characters were untouched in bulk.
- Full-row comparisons covered CharacterQuests, CharacterQuestHistory,
  CharacterQuestSteps, CharacterQuestState, QuestRewardGrants, QuestXCommandReceipts,
  QuestXLootCredits, QuestResetReceipts, QuestResetAudit, the inventory sentinel,
  unrelated progress, definitions, requirements, rewards and versions. Each affected
  revision increased by one. NextSequence was unchanged. Each committed UUID added
  one receipt and one audit per affected character. Rejections left no partial writes.
- Exact retries kept the original counts even after reacceptance. Changing moderator
  or scope with the same UUID returned REQUEST_ID_CONFLICT. Simultaneous duplicate
  HTTP requests committed once and returned one initial result and one replay.
  Closing the HTTP client without reading the reply, confirming the receipt and
  retrying returned a replay. Altered history, a new publication and a same-size
  substitution of an eligible player all returned IMPACT_CHANGED.
- With reset waiting on a receipt lock, Start completed first. Reset returned
  IMPACT_CHANGED and the newly active attempt survived. A second test queued
  Start and reset against a locked completed row. MySQL recorded one deadlock,
  rolled back Start and committed the full reset. Start returned HTTP 503
  `RESULT_UNKNOWN`. Retrying the identical player command returned HTTP 409
  `REVISION_CONFLICT`. No new attempt had committed. Bootstrap before issuing
  a new player command in that case.
- **Windows SQL review:** Start takes CharacterQuestState before gameplay rows.
  Reset takes gameplay locks before CharacterQuestState. Review lock ordering
  under concurrent pickup. Both verified outcomes preserved committed active
  attempts. No reset request or response schema mismatch was observed.
- Holding a quest lock for 4.5 seconds caused the connector to time out at
  3,006 ms. HTTP 503 DATABASE_UNAVAILABLE was followed by a database commit.
  An identical reset retry returned `replayed:true`. A 503 cannot establish rollback.
- Linux now clears bound reset arguments and restores the session after handled
  SQLSTATE 45000 errors. Previously four domain errors discarded four connections.
  After the fix the API account stayed at six current and eight cumulative connections
  through repeated successful calls, four SQL errors and recovery calls. These counts
  include player workers. The tests saw no unread result failures. Broken transports
  still cause connection replacement.

## Performance

Single local observations. SQL time is the delta of MySQL Performance Schema
`events_statements_summary_by_program.SUM_TIMER_WAIT` for exactly one public
routine during the corresponding HTTP call. HTTP time covers the Python client,
local transport, authentication, service, SQL and response parsing. These are
measurements on this host, not release thresholds.

| Fixture | Operation | SQL ms | HTTP ms | HTTP |
| --- | --- | ---: | ---: | ---: |
| 5,003 eligible, 5,005 history, 1 active excluded | Preview | 343.15 | 346.25 | 200 |
| Same | Execute | 657.91 | 660.80 | 200 |
| 10,001 eligible | Preview | 469.40 | 472.24 | 200 |
| Same | Execute | 669.80 | 673.00 | 409 |
| 99,998 history plus 3 steps | Preview | 1,078.85 | 1,081.80 | 200 |
| Same | Execute | 1,783.44 | 1,786.30 | 409 |

Both limits yielded complete blocked previews with RESET_TOO_LARGE and unchanged
database snapshots after execution. The 5,003-character SQL timings exceeded
the Windows references of about 164 and 514 ms. Host and fixture differences
prevent a direct capacity comparison.

## Reproduce on Linux

This integration pass changed `CMakeLists.txt`, `src/main.cpp`,
`src/quest_x_admin_repository.cpp`, `src/quest_x_admin_repository.h`,
`src/quest_x_admin_service.cpp`, `src/quest_x_admin_service.h`,
`tests/test_quest_x_reset_real.py`, `docs/QuestXReset.md` and
`docs/QuestXResetIntegration.md` relative to the preceding implementation.
The other working-tree changes belong to that earlier implementation.
The repository ignores `SQLLookup/*`. Supply the Windows files locally on
each test machine. This run used an extracted Oracle server binary under
`/tmp/qxr84`. Set MYSQL84D to an installed 8.4 binary on other hosts.
The test requires the mysql and mysqladmin clients, Performance Schema and
permission to open a private socket and loopback port. Run as a non-root user.

```bash
export MYSQL84D=/tmp/qxr84/usr/sbin/mysqld
cmake -S . -B build -DQUEST_X_RESET_REAL=ON -DQUEST_X_MYSQL84D="$MYSQL84D"
make build
ctest --test-dir build -R '^QuestXResetReal$' -V
```

The real target creates and removes its own instance. It does not read the
game's .env. The older QuestXResetHttp target is a separate mocked contract
test and is excluded here.

## Development deployment and restart

1. Drain development traffic and save the current binary, grants and proxy
   configuration. Verify the approved development host and schema. In a new
   development database install MySQLCreateFactions.sql, MySQLCreateQuests.sql
   and MySQLCreateQuestXPlayer.sql in that order. On a prepared database check
   the prerequisites instead of reinstalling them. Never deploy test fixtures.
2. From the repository root, use the authorized development MySQL login path
   and schema. The following assumes login path `dara-dev`, schema
   `dara_dev` and application account `'dara_api'@'localhost'`. Substitute
   the actual development identifiers before execution. Verify the displayed
   host and database before running the installer.

```bash
mysql --login-path=dara-dev dara_dev -e 'SELECT @@hostname,DATABASE(),VERSION()'
mysql --login-path=dara-dev --init-command="SET time_zone='+00:00'" dara_dev < SQLLookup/MySQLCreateQuestXReset.sql
```

3. Have the database owner reapply the two public grants after routine creation.
   Preserve existing player grants. The definer must be able to run the helper,
   create temporary tables and access the underlying tables. Do not grant the
   application direct helper access or schema-wide EXECUTE.

```sql
GRANT EXECUTE ON PROCEDURE dara_dev.sp_QuestAdminPreviewReset TO 'dara_api'@'localhost';
GRANT EXECUTE ON PROCEDURE dara_dev.sp_QuestAdminResetProgress TO 'dara_api'@'localhost';
SHOW GRANTS FOR 'dara_api'@'localhost';
```

4. Build and verify as above. No new application setting or signing key is
   needed. Verify the trusted .env points to development, with existing
   DARA_API_JWT_SECRET and separate DARA_QUEST_SERVER_JWT_SECRET for player
   routes. Allow the two POST paths through the private HTTPS gateway, preserving
   Authorization and prefix stripping. If Apache changed, run
   `sudo apache2ctl configtest && sudo systemctl reload apache2`.
5. Stop the foreground development process with Ctrl+C in its terminal.
   From the repository root run `make StartServer`. In a second terminal run

```bash
make CheckServer
( set -ea; source ./.env; curl --disable --noproxy '*' --fail --silent --show-error "http://127.0.0.1:${DARA_API_PORT:-8080}/ready" )
```

6. Verify unauthorized requests return 401 through the development gateway.
   Use disposable characters for a signed preview and controlled reset before
   enabling Unreal controls. If rollback is needed, disable those controls,
   drain traffic, restore the previous binary and proxy settings, and restart
   with the saved environment. Preserve receipts, audit and player revisions.
