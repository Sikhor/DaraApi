# Dungeon QuestXNPC integration · 2026-12-21

**Verified base URL for the temporary Linux test only** `https://127.0.0.1:18443/api/v001/daraapi`. Append the paths below once. The harness stops the proxy on exit. On Windows, loopback points to Windows. No persistent Windows-reachable development hostname or trusted certificate was supplied or verified. Obtain the actual private DNS name and confirm the proxy prefix before configuring Unreal.

## HTTP and MySQL compatibility

Each POST returned HTTP 200 on success against the Windows installer on Linux MySQL 8.0.46. See the [request and response contract](QuestXPlayer.md), [ordered result schemas](QuestXPlayerMySQLContract.md) and [six captured response bodies](QuestXNPCExamples.json). The outer example names are file labels only.

| POST | Procedure | Ordered sets | Verified behavior |
|---|---|---|---|
| /api/QuestXPlayer/Bootstrap | sp_QuestXPlayerBootstrap | MDSAPRFCTGX | Fresh state, saved definition and progress, expiration |
| /api/QuestXPlayer/GetForQuestGiver | sp_QuestXPlayerGetForQuestGiver | MQRF | Both NPCs, locked filtering, empty offers and rewards |
| /api/QuestXPlayer/GetNPCAvailability | sp_QuestXPlayerGetNPCAvailability | NV | Single call, mixed and empty zones, refresh deadlines |
| /api/QuestXPlayer/Abandon | sp_QuestXPlayerAbandon | MXT | Policy, conflicts, history, concurrent duplicate and reacceptance |
| /api/QuestXPlayer/Start | sp_QuestXPlayerStart | MDSAPRFXT | Initial progress, nested rewards, replay, conflicts |
| /api/QuestXPlayer/ApplyEvent | sp_QuestXPlayerApplyEvent | MOXCTGI | Accepted objective completed, deltas and revision advanced |

Bootstrap each character before requesting offers. SQL requires a character state row. The controller binds the verified JWT subject as the second argument. It rejects extra fields including client eligibility overrides. MySQL owns eligibility. Unreal still owns the live interaction and ownership checks. The internal helper has no route.

The existing controller, repository and JSON projection already implement these contracts. The driver iterates result sets and update counts through the terminal marker, checks columns even for empty sets and discards a connection on exceptions. Offer reasons pass through as data. Start failures use the following mappings. All twelve left revision and next sequence unchanged in the tests.

| HTTP | Start errorCode |
|---|---|
| 404 | QUEST_NOT_FOUND |
| 409 | QUEST_ALREADY_ACTIVE, QUEST_ALREADY_COMPLETED, QUEST_COOLDOWN_ACTIVE, OFFER_VERSION_CHANGED, REVISION_CONFLICT, SEQUENCE_CONFLICT, SEQUENCE_GAP, IDEMPOTENCY_CONFLICT |
| 422 | QUEST_REQUIREMENTS_MISSING, QUEST_NOT_AVAILABLE, QUEST_RETRY_NOT_ALLOWED |

## What changed and what passed

The old harness failed with MySQL 1304 when it tried to redefine GetForQuestGiver. The two obsolete doubles used fixed arguments, canned replay flags and fabricated errors. The revised suite uses both Windows procedures directly. The suite also uses the supplied GetNPCAvailability and Abandon procedures. Five unrelated doubles remain isolated. No production code, Admin API or Windows definitions needed changes.

* [HTTP suite](../tests/test_quest_x_player.py) and [disposable fixture](../tests/fixtures/quest_x_npc.sql) cover requested cases 1–23. Synthetic level 10 Mage publications replace unavailable backup data. Gate6 through Gate14 require Test1. The minimal LevelInfo table models only the columns read by the helper. Case-sensitive Linux lookup passed with lower_case_table_names=0. Confirm the real snapshot schema, casing, collation and latest StoreTime/id before rollout.
* Scout at level 9, Knight with the wrong class and an absent snapshot returned LEVEL_TOO_LOW, CLASS_RESTRICTED and CHARACTER_DATA_UNAVAILABLE respectively. Start mapped each to QUEST_REQUIREMENTS_MISSING. At level 10 Scout saw 14 Dungina quests with locked offers included and only Test1, Test3, Test4, Dummy003 and Dummy005 without them. Wrong giver and zone returned QUEST_NOT_AVAILABLE.
* Fresh state (revision 0, next sequence 1) advanced to (1, 2) on Start and (2, 3) on Kill. Replay matched the committed response except replayed=true even after completion. Competing IDs at the same sequence yielded one attempt and one SEQUENCE_CONFLICT. Two characters disconnected before reading responses, committed independently and recovered via replay. Forced expiration exercised retry cooldown and retry denial.
* Case 24 remains open. No Unreal player reference JSON was supplied. Linux assertions check field sets, unchanged questType whitespace, integer groups, boolean flags, numeric INT progress, decimal BIGINT strings beyond 2^53, nullable values, arrays, UUIDs and UTC microseconds. Run the captured bodies through the Windows parser and compare with its golden fixtures. The valid exchanges required no SQL or C++ changes. Windows container-specific NPC test scripts were not run against another environment.

## Unreal source review

Compared the four local UnrealCppLookup files with [six request bodies](QuestXNPCRequests.json) and their [matching responses](QuestXNPCExamples.json) from one isolated run. The four route strings, case-sensitive keys across 20 populated nested object types, command and event IDs, sequences, prior revisions and duplicate replay matched the inspected QuestXPlayerJson.cpp rules. FOffer reads reasonCode as text up to 64 characters, so these locks require no new parser enum. This was a source comparison. QuestXPlayerTypes.h, the token subsystem implementation, Unreal build environment and independent golden fixtures were unavailable for runtime verification.

For an offline Windows test, use each outer label to select the corresponding request and response. Use EOperation::Start for lockedAcceptance and duplicateAcceptance. Pass the inner request to Prepare and the matching inner response to Decode. Expect HTTP 422 and a false result with QUEST_REQUIREMENTS_MISSING for lockedAcceptance. The other five should decode successfully with HTTP 200. Reuse the exact Start body for duplicateAcceptance. These files contain synthetic data and no credentials.

**Windows validation recommendation.** In Prepare, reject blank questGiver and zoneId for offers and Start. In Event, require a nonblank zoneId and require targetId for Kill, Loot, Bring, Show, Discover and Interact. The current Unreal checks allow these omissions as empty strings. Linux returns HTTP 400. Preserve the existing Linux requirements.

**Dedicated server settings.** In DefaultGame.ini under `[/Script/EngineSettings.GeneralProjectSettings]`, set `QuestXAPIPath` to the trusted HTTPS origin and optional prefix only. The client appends the full route. In DefaultEngine.ini under `[/Script/Engine.NetworkSettings]`, set `n.VerifyPeer=1` before engine startup. The supplied client uses a 15-second timeout, calls CreateQuestXPlayerToken(), sends the bearer header and rejects changed effective URLs. Confirm the token provider emits the documented claims.

## Faction reputation

The backend contains faction definitions, requirements and configured reward deltas. No authoritative per-character reputation balance or ledger was found. Alliance cannot resolve this. DummyFire requires SolarEmpire 400 and stayed locked with QUEST_REQUIREMENTS_MISSING, group [2]. The Windows team must define an authoritative source and enforce faction comparisons inside its shared SQL helper before enabling reputation-based access. Keep the existing fail-closed behavior until then.

## Authentication and capacity

The [temporary Apache test](../tests/quest_x_player_https.py) validated the certificate chain and IP SAN, prefix removal and Authorization forwarding on all six paths. Missing tokens returned 401. Authenticated Bootstrap and GetNPCAvailability returned 200. Deliberately incomplete authenticated requests reached validation and returned 400 on the other four paths. Full successful calls ran over direct loopback HTTP. Malformed, expired, wrong issuer, audience, role, token type and invalid subject checks passed. ServerId was world-1 in receipts. No test credentials appeared in captured API logs.

The [JWT configuration](QuestXPlayer.md#deployment-and-trust-boundary) was sufficient in isolation. The local environment file names the server key. No live credentials or external grants were tested. Eight player workers used eight persistent connections with 128 queue slots against max_connections 151. Budget 12 connections per default process including four ordinary workers, plus headroom for other clients. Recheck actual limits and workload before rollout.

## Manual development deployment and rollback

1. Save the previous binary, proxy rules, grants and development database snapshot. In a separate fresh schema install the Windows Factions, Quests and QuestXPlayer scripts in order. Supply the game's LevelInfo snapshots. Never install test fixtures on a shared database.
2. Grant the API account EXECUTE separately on each procedure in the matrix. No direct table permissions or helper grant were required for these calls under the installed definer routines. Verify the definer can access underlying objects, invoke the helper and create temporary tables. Preserve unrelated grants.
3. Build and verify with the commands below. Configure the private development process with its database settings and separate DARA_QUEST_SERVER_JWT_SECRET through the secret manager. The key enables the entire player namespace. Restrict ingress to the required exact POST paths in the matrix, require trusted HTTPS, forward Authorization unchanged, strip the prefix and suppress credential logging.
4. Start only the development instance. Test missing and valid credentials from the dedicated server network. Confirm the actual base URL, then Bootstrap and exercise a disposable character through replay and ApplyEvent.
5. To roll back, stop new development commands, retain pending command IDs and receipts, remove the new proxy paths and restore prior configuration, grants and binary. Reconcile committed commands before resuming. Discard disposable schemas or restore the paired snapshot only after accounting for later writes. Never reset sequence counters independently.

```sh
cmake -S . -B build -DQUEST_X_PLAYER_INTEGRATION=ON
make build
ctest --test-dir build -R QuestXPlayer --output-on-failure
python3 -B tests/test_quest_x_player.py ./build/DaraApi --https 18443 --examples /tmp/QuestXNPCExamples.json --requests /tmp/QuestXNPCRequests.json
```
