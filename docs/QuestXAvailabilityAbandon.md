# QuestX availability and abandonment verification · 2026-12-21

Both endpoints passed against Windows procedures on disposable Linux MySQL 8.0.46. No change to the API binary, Windows installer or Unreal protocol was required. [Captured HTTP 200 bodies](QuestXAvailabilityAbandonExamples.json) come from the same lifecycle. The two outer labels identify the routes and are absent from the HTTP bodies. The space-padded zone and NPC names are intentional.

## Environment and dependencies

The [HTTP harness](../tests/test_quest_x_player.py) creates a temporary data directory, disables MySQL networking and mysqlx, and supplies the API with an explicit temporary socket, schema and credentials. It runs the Windows Bootstrap regression in DaraQuestTest. It loads the supplied Factions, Quests and QuestXPlayer installers into test_qx_player, using synthetic LevelInfo snapshots, quests and characters. No reference or production connections are involved.

| Installed Windows procedure | Result sets | HTTP use |
|---|---|---|
| sp_QuestXPlayerBootstrap | MDSAPRFCTGX | Journal and command state |
| sp_QuestXPlayerGetNPCAvailability | NV | Zone summary |
| sp_QuestXPlayerGetForQuestGiver | MQRF | Eligible offers and versions |
| sp_QuestXPlayerStart | MDSAPRFXT | Acceptance and reacceptance |
| sp_QuestXPlayerAbandon | MXT | Abandonment and replay |
| sp_QuestXPlayerApplyEvent | MOXCTGI | Completion and prerequisite changes |
| sp_QuestXNPCOffersInternal | Internal temporary table | Called by Windows routines only |

The API account has procedure EXECUTE grants. The harness uses the disposable instance's local administrator for fixture setup, Performance Schema counters and independent row checks. The legacy sp_QuestAbandon is never called. Fail, ClaimReward, ReconcileTimers, GetCompleted and GetHistory retain doubles. A second API process pointed at test_qx_doubles runs the separate availability and Abandon mock regressions. Those doubles cover canned failure metadata, SQL exceptions, mismatched identities, year rollover, large revisions, stale attempts and replay flags. Neither endpoint depends on a double in the real lifecycle.

Reviewed the supplied GetForQuestGiver, Start, NPCAvailability and Abandon regression SQL. They require a verified DaraMysqlDB_Codex container and shared session. This socket-only harness leaves their guards intact and exercises the cases through HTTP independently. The reported MySQL 8.4 and Unreal build and automation results are Windows-side evidence. Linux tested the HTTP wire format and persisted rows.

## Results

* **Availability passed.** Authenticated requests returned three grouped givers including mixed, repeatable-only and nonrepeatable-only groups. Exact-case mismatch and empty zones returned empty arrays. An unknown character returned 400. Missing or invalid JWT returned 401. Missing, invalid and extra fields returned 400. Requests rejected before SQL issued zero calls.
* **Eligibility passed.** Low level, incorrect class and missing snapshots yielded no offers. Dungeon showed five eligible quests, then four after accepting Test1. Completing Test1 removed it from eligibility and unlocked nine dependent quests, bringing the count to 13. The faction gate remained closed. Expiration, retry denial, cooldown and active deadlines matched the offer and journal state. The scheduled fixture moved the UTC window around the database clock to check before, during and after availability. The next refresh matched the start, then the end, then null.
* **Read integrity passed.** Performance Schema counted exactly one API CALL per valid summary request, including the SQL rejection and empty zones. The test compares character state, attempts, progress, history, receipts, grants and loot credits before and after reads and the whole burst. No gameplay rows changed. Ordinary movement needs no new Linux request. Unreal can reuse a zone summary until a relevant state change or refresh deadline. Movement behavior was outside the Linux test.
* **Abandon passed.** The server returned 200 for a valid active quest, 401 for a missing token, 400 for malformed fields, 404 for nonexistent and foreign attempts, 422 for a prohibited policy and 409 for wrong quest ID, version, expiry, revision, consumed sequence, sequence gap or changed payload under the same ID. Rejected calls left the compared tables unchanged. After accepting two version 1 quests the test published version 2 with both policies reversed. The original forbidden attempt stayed forbidden and the original permitted attempt remained abandonable.
* **Concurrency passed.** Two barrier-synchronized identical commands returned 200 in 3.816 and 3.949 ms. One committed and one replayed. Bodies matched except replayed, including timestamp and revision. The checks found one Abandoned history record and one durable receipt, one revision and sequence advance, no active row or steps for that attempt, and an unchanged unrelated active quest with its own deadline.
* **Lifecycle passed.** Bootstrap → availability → offers → Start → availability → Bootstrap → Abandon → availability → Bootstrap → Start. Dungona's synthetic repeatable count went from 1 to 0 to 1. The journal added and removed the attempt. Immediate reacceptance returned a new ID. Replaying the original Abandon left the replacement and all compared rows intact.
* **Wire and pooling passed.** Checks include exact fields, duplicate keys, numeric counts and levels, decimal strings above 2^53, microsecond UTC dates, explicit nulls and empty arrays. The one-worker rerun exercised sequential calls through one worker, including empty V, X and T sets. The repository drains all result sets and update counts and drops a connection on an exception. The temporary HTTPS proxy checked Authorization forwarding and path handling. Successful mutation tests ran over local HTTP.

## Twenty-character availability burst

Each run synchronized 20 distinct bootstrapped characters with three eligible NPCs, a warm API process and 128 queue slots. Times in milliseconds include loopback HTTP setup, response and JSON checks. P95 is nearest rank. These local bursts measure only the tested host and workload.

| Workers | HTTP 200 | API calls | DB errors | Open connections before → after | New connections | Min | Median | P95 | Max |
|---|---|---|---|---|---|---|---|---|---|
| 8 | 20/20 | 20 | 0 | 8 → 8 | 0 | 13.437 | 23.832 | 28.363 | 28.560 |
| 1 | 20/20 | 20 | 0 | 1 → 1 | 0 | 9.009 | 49.515 | 84.069 | 87.585 |

## Reproduce from the repository root

Use a non-root account with the [build dependencies](../README.md#build-and-run), Python 3, MySQL 8 server and client tools, OpenSSL and Apache 2. Supply the Windows files in SQLLookup. The tests do not source .env.

```bash
cmake -S . -B build -DBUILD_TESTING=ON -DQUEST_X_PLAYER_INTEGRATION=ON
make build
ctest --test-dir build --output-on-failure
python3 -B tests/test_quest_x_player.py ./build/DaraApi --https 18443 --npc-examples /tmp/QuestXAvailabilityAbandonExamples.json
python3 -B tests/test_quest_x_player.py ./build/DaraApi --workers 1
```

## Manual development deployment and restart

This change updates tests and documentation only. An instance already running the reviewed binary with the correct routines and grants needs no restart for these tests. For a development instance still missing the routes or database dependencies, use the repository's foreground workflow below. No systemd unit is supplied.

1. Save the current development binary, proxy configuration and grants. Have the Windows owner install the approved procedures against the intended development schema. Confirm the account can execute the six public procedures above, including the two new ones, and the definer can access the helper and underlying data. Check grants again after procedure recreation. Never install test doubles or fixtures on that host.
2. Build and verify with the commands above. Configure the trusted development .env using the [environment settings](../README.md#build-and-run) and [separate game-server signing key](QuestXPlayer.md#deployment-and-trust-boundary). Verify DARA_DB_URI and DARA_DB_NAME identify development. Configure the private Apache allowlist for the two exact POST routes in addition to the existing player paths. Preserve Authorization, TLS and prefix stripping. If the vhost changed, validate and reload Apache on the development host only.

```bash
sudo apache2ctl configtest && sudo systemctl reload apache2
```

3. Drain development requests. Stop the foreground development process with Ctrl+C in its own terminal. From the repository root restart it with the existing Make target.

```bash
make StartServer
```

4. In a second terminal at the same root verify health and direct database readiness.

```bash
make CheckServer
( set -ea; source ./.env; curl --disable --noproxy '*' --fail --silent --show-error "http://127.0.0.1:${DARA_API_PORT:-8080}/ready" )
```

5. Through the actual development HTTPS prefix confirm unauthenticated POST returns 401. Use a disposable character and a trusted server credential to verify the lifecycle. If rollback is needed, drain and stop the development instance, restore the previous binary and proxy rules, restore prior grants with the database owner, reload the changed proxy and restart the saved binary with the same trusted environment. Preserve receipts and pending commands. Never independently rewind sequence or revision.
