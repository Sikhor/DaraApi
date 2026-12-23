# QuestX Player development integration

## Reproduce

On Linux as a non-root user, install the normal build dependencies, MySQL 8 server and client tools, Python 3, OpenSSL and Ubuntu Apache 2 modules. Place the four Windows files below in the ignored `SQLLookup/` directory. No environment file, running database or system Apache configuration is needed.

```sh
cmake -S . -B build/player-release -DCMAKE_BUILD_TYPE=Release
make build BUILD_DIR=build/player-release
python3 -B tests/test_quest_x_player.py build/player-release/DaraApi --benchmark 1000 --https 19443
```

The test launches a socket-only private mysqld. In each fresh schema it installs `MySQLCreateFactions.sql`, `MySQLCreateQuests.sql` and `MySQLCreateQuestXPlayer.sql` in order. It runs `MySQLTestQuestXPlayerBootstrap.sql` in a separate connection to empty `DaraQuestTest`. That script verifies rollback, session zone restoration, repeated login, case alias rejection and cleanup. The HTTP schema `test_qx_player` uses independent [synthetic data](../tests/fixtures/quest_x_player.sql). Its API account can execute Bootstrap, GetForQuestGiver, GetNPCAvailability, Start, Abandon, ApplyEvent and five SELECT doubles. The harness creates temporary credentials and tears down its services at exit.

## Results on 2026-12-20

Windows SQL test and authenticated HTTP Bootstrap passed on MySQL 8.0.46. The HTTP suite uses a +05:00 connection default. It checks all eleven sets M/D/S/A/P/R/F/C/T/G/X with populated and empty snapshots, exact field casing, accepted v1 against published v2, five objective states, disabled reward exclusion, UTC microseconds, signed and unsigned decimal strings above 2^53, completion facts, cooldowns and expiration exactly once. It checks all three outstanding grant statuses and excludes Granted. A case alias returns 400 INVALID_REQUEST. Corrupt progress produces 503 DATABASE_UNAVAILABLE and leaves revision and history unchanged.

| Release build, 20 concurrent characters | p50 | p95 | p99 |
|---|---:|---:|---:|
| Direct authenticated HTTP | 11.81 ms | 16.56 ms | 18.02 ms |
| Submission to worker start | 2.785 ms | 6.929 ms | 7.476 ms |

50 synchronized bursts, 1,000 successful requests, zero errors, 4,638 JSON body bytes each. Performance Schema measured 1,000 CALLs and 1,000 total client commands across eight established worker connections, with 128 queue slots. Internal statements within the procedure are excluded from the command count. Queue percentiles use monotonic microsecond log measurements. HTTP percentiles use nearest rank from connection setup through body receipt, excluding client JSON validation. The load generator and API share a host.

Each measured character had one active attempt with five objectives, one completed quest, one previously expired attempt and three outstanding grants. Warm-up and initial expiration writes are excluded. This measures repeated login on loopback. TLS, WAN latency, larger journals, same-character contention, Unreal frame timing and gameplay writes require separate measurements.

## ApplyEvent integration

The same run tests authenticated `POST /api/QuestXPlayer/ApplyEvent` with the [event fixture](../tests/fixtures/quest_x_apply_event.sql) and the actual Windows procedure. No inventory tables are installed. The Bootstrap latency figures above do not measure ApplyEvent.

* Four concurrent submissions of one Loot event produced one commit and three replay replies. Two attempts received one increment each. A new command with the same pickup UUID returned NoMatch, advanced sequence once and left revision unchanged.
* Sequence gaps, consumed sequences, changed command payloads and revision conflicts returned 409. Two distinct events racing for the same sequence produced one success and one SEQUENCE_CONFLICT. After the race, Pilot had seven receipts, four objective-level Loot credits and one completion history row.
* Kill resolved an alternative group, Discover activated the next stage and Interact completed the attempt. The completion response populated all seven sets (M, O, X, C, T, G, I). Replaying after a later revision preserved the original timestamp, revision, deltas and grant IDs. Bootstrap confirmed the pending grants. Delivery was outside this test.
* Dance, Interview and Return matched the NPC with an empty target. Bring allocated the delivery once and replayed the saved result. Show credited 4 units after confirmed quantities of 3, 3, 2 and 4. Pilot finished with 17 receipts. A separate overdue attempt exercised EXPIRED. The suite checked all eight [ignored candidate reasons](QuestXPlayer.md#applyevent).

## HTTPS and credentials

The optional HTTPS check starts an isolated Apache instance at `https://127.0.0.1:19443/api/v001/daraapi` for the duration of the test. Append `/api/QuestXPlayer/Bootstrap` once. The direct endpoint is `http://127.0.0.1:<ephemeral-port>/api/QuestXPlayer/Bootstrap`. The [test configuration](../tests/quest_x_player_https.py) now proxies the six [player integration paths](QuestXNPCIntegration.md). It validates the IP SAN and leaf/intermediate chain against a temporary private root. Unauthenticated POST returns 401, authenticated Bootstrap and GetNPCAvailability return 200, and incomplete requests to the other four routes return 400 without redirects. No persistent or Windows-reachable service, public certificate or external proxy was tested.

For a separate private Windows integration environment, supply its private DNS base URL with the same prefix, allowlist the required verified paths, and grant the API account EXECUTE on those procedures. The existing server key activates the entire route namespace. Leave it unset outside isolated infrastructure. Validate the actual host's SAN and chain using the Windows trust store and repeat both POST checks before connecting Unreal.

Use a stable unique server subject such as `dev:world-01` per dedicated server instance. Provision a distinct random secret of at least 32 bytes through the development secret manager to the issuer and DaraApi (`DARA_QUEST_SERVER_JWT_SECRET`) only. The dedicated server obtains a short-lived signed bearer through its workload identity and refreshes before expiry. Follow the [JWT claims](QuestXPlayer.md#deployment-and-trust-boundary). Keep the key and token out of command lines, logs, source control, fixtures and client builds. Never disable certificate validation. Coordinate signing key rotation with the issuer and restart paginated reads after rotation.
