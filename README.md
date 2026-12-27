# DaraApi

C++17 REST service for the Dara Empire Unreal multiplayer game server. The
service exposes process health and MySQL readiness over HTTP.

## Build and run

Install a C++17 compiler, CMake 3.16 or later, Make, Boost 1.70 or later, and
MySQL Connector/C++ with the JDBC API, and json-c 0.15 or later. On Ubuntu,
install `build-essential`, `cmake`, `libboost-dev`, `libmysqlcppconn-dev`, and
`libjson-c-dev` and `libssl-dev`. The JWT headers are vendored from uDaraChat.

Set these environment variables through your shell or service manager.

| Variable | Purpose | Default |
| --- | --- | --- |
| `DARA_API_JWT_SECRET` | Raw HS256 signing secret shared with the trusted game server | Required in server mode |
| `DARA_API_PORT` | HTTP port | `8080` |
| `DARA_DB_URI` | MySQL Connector/C++ address | `tcp://127.0.0.1:3306` |
| `DARA_DB_NAME` | Existing game database name | Required |
| `DARA_DB_USER` | MySQL service account | Required |
| `DARA_DB_PASSWORD` | MySQL service account password | Required |
| `DARA_DB_WORKERS` | Maximum concurrent HTTP database operations, 1–64 | `4` |
| `DARA_DB_QUEUE_LIMIT` | Additional HTTP database requests that can wait, 1–1024 | `16` |

Keep the password in your local environment or secret manager. Use a dedicated
MySQL account with access to the game database. Keep the MySQL
connection on a trusted network or use a secure tunnel.

```sh
make build
make run
```

## Running behind Apache

Run `make StartServer` to build, load the trusted Bash-compatible `.env` and
start the server in the foreground. In a second terminal, `make CheckServer`
loads the same file and checks the local HTTP endpoint `/health` with curl.
It checks the process only. Test Apache HTTPS separately and use `/ready`
for database readiness.

Run `make StartServerBackground` to build, load the same `.env` and start
DaraApi with `nohup`. It prints the process ID and appends stdout and stderr
to `log/DaraApi.log`. Use `tail -f log/DaraApi.log` to follow the log and
`kill <PID>` to stop the background process.

`make run`, `make StartServer` and `make StartServerBackground` share one
`flock` lock per checkout. Stop the running server before switching modes,
even if you change ports. The lock releases automatically when DaraApi exits.

DaraApi always binds to `127.0.0.1` and ignores legacy `DARA_API_HOST` values.
Apache on the same host handles certificates and HTTPS. For example, with
`DARA_API_PORT=9025`, proxy the required paths from the HTTPS virtual host
to `http://127.0.0.1:9025`. Keep API routes off the plain HTTP virtual host.
Restrict QuestXAdmin to authorized users at Apache before exposing it.
The HTTP examples below are local checks using the default port.

See [DaraAdmin inventory](docs/DaraAdmin.md) and [item acquisition management](docs/DaraAdmin.md#item-acquisition-management)
for the 300-second maximum token lifetime, optional customer header, API contracts and deployment steps.

## Bearer tokens

Configure a dedicated random secret of at least 32 bytes on the issuer and
DaraApi. Both use the same literal UTF-8 bytes. Keep it out of clients, logs
and Git. The server refuses to start without it. Restart after rotating it.

The trusted game server should issue short-lived HS256 JWTs (for example,
five minutes). Clients send one `Authorization: Bearer <JWT>` header on each
quest request. DaraApi checks the signature and claims locally before SQL.
There is no revocation lookup. Role changes take effect when tokens expire.
Refresh a token before expiration. Deploy issuer and client support before
switching the API because anonymous quest requests will receive HTTP 401.

| Claim | Required value |
| --- | --- |
| `iss` | `dara-game-server` |
| `aud` | `dara-api` or an array containing it |
| `iat`, `exp` | Integer Unix seconds, expiration after issuance. QuestXAdmin and DaraAdmin require a lifetime of 1–300 seconds and accept issuance up to 30 seconds ahead. |
| `nbf` | Optional integer Unix seconds. Both admin APIs enforce strict expiration and `nbf`. `/QuestGetOpen` retains 30 seconds of skew for all time checks. |
| `characterName` | Nonempty string matching the player exactly |
| `roles` | Optional string array. All QuestXAdmin operations require `quest_admin` |

Remote endpoints use the prefix `https://gameinfo.daraempire.com/api/v001/daraapi`.
Keep Apache forwarding `Authorization` and setting `X-Forwarded-Proto`.
Exclude `/ready` from public proxying. DaraApi rejects readiness requests
with `Forwarded`, `X-Forwarded-For` or `X-Forwarded-Proto`. Health is public.
The examples use `DARA_API_TOKEN` for the issued JWT.

## REST endpoints

| Request | Status | JSON body |
| --- | --- | --- |
| `GET /health` | 200 | `{"status":"ok"}` |
| Forwarded `/ready` | 403 | `{"error":"forbidden"}` |
| `GET /ready` with MySQL available | 200 | `{"status":"ok"}` |
| `GET /ready` if MySQL connection or query fails | 503 | `{"status":"database_unavailable"}` |
| `GET /ready` if the database queue is full | 503 | `{"status":"database_busy"}` |
| Unsupported method on `/health` or `/ready` | 405 | `{"error":"method_not_allowed"}` |
| Unknown route | 404 | `{"error":"not_found"}` |

`HEAD` returns the corresponding status and headers with an empty body.
`/ready` runs `SELECT 1` on a database worker. Each worker opens its
connection on first use and reuses it for later requests. A failed operation
discards that worker's connection. The next operation on that worker opens a
fresh connection. The worker and queue settings apply to HTTP mode. `/health`
is handled on the HTTP event loop without a database worker.
```sh
curl -i http://127.0.0.1:8080/health
curl -i http://127.0.0.1:8080/ready
```

## Quest API

`POST /QuestGetOpen` takes a JSON object with a nonempty string `charName`.
It calls `sp_QuestGetOpen` in the configured database. The MySQL account
needs `EXECUTE` on that procedure. The response is `{"rows":[...]}` using
the same selected fields as the Node-RED flow. For example, the MySQL
`QuestId` column is returned as `QuestID`. An empty result returns `{"rows":[]}`.

| Status | Meaning |
| --- | --- |
| 200 | Quest rows returned |
| 400 | Invalid JSON or missing, empty, or non-string `charName` |
| 401 | Missing or invalid JWT, `{"error":"unauthorized"}` |
| 403 | `charName` differs from the signed character, `{"error":"forbidden"}` |
| 405 | Method other than POST |
| 413 | Request body exceeds 16 KiB |
| 503 | Database unavailable or database queue full |

```sh
printf 'Authorization: Bearer %s\n' "$DARA_API_TOKEN" | curl -H @- -i http://127.0.0.1:8080/QuestGetOpen \
  -H 'Content-Type: application/json' --data '{"charName":"ExampleCharacter"}'
```

## Player activity in the server console

DaraApi writes UTC timestamps and player activity to standard error. For example, a successful quest load at login looks like this.

```text
2026-12-22T12:00:00Z INFO: QuestXPlayer queue_us=42 operation=Bootstrap character="Mira" server=world-1 status=200 duration_ms=8 quests loaded
```

The game server can also call Bootstrap to refresh a journal, so repeated loads may belong to one session. Each validated QuestXPlayer request includes the character supplied by the game server, the server ID from its verified token, queue wait in microseconds, and elapsed time from submission in milliseconds. Legacy QuestGetOpen queries log the matching signed character and status.

## Mob catalog administration

[POST /api/QuestXAdmin/AdminSyncMobCatalog](docs/MobCatalog.md) imports a complete Unreal snapshot over HTTPS.
It requires the existing `quest_admin` JWT role and a compatible MySQL procedure.

[Loot system status and refresh](docs/QuestXAdmin.md#loot-system-status-and-refresh)
use GET `GetLootSystemStatus` and POST `AdminRefreshLootSystem` under `/api/QuestXAdmin/`.
Both require `quest_admin` and EXECUTE on the corresponding `sp_GetLootSystemStatus`
and `sp_RefreshLootSystem` procedures. Check status before retrying an uncertain refresh.

## QuestXAdmin API

The [QuestXAdmin contract](docs/QuestXAdmin.md) covers GET `GetQuests`, `GetQuestTree`, `GetQuest`,
`GetReferenceData`, [GetMobLootOverview](docs/QuestXAdmin.md#get-apiquestxadmingetmoblootoverview), `GetVersions` and `GetVersion` and POST `ValidateQuest`, `SaveQuest`, [`PreviewSaveImpact`, `SaveQuestWithMigration`](docs/QuestXMigration.md) and `SetEnabled` under
`/api/QuestXAdmin/`.
They require the signed `quest_admin` role. Set `DARA_QUEST_ADMIN_ACTOR` to a nonblank service label of up
to 255 characters (default `DaraApi`) for audit records. Quest writers share this label.
The MySQL account needs EXECUTE on
`sp_QuestAdminList`, `sp_QuestAdminGetTree`, `sp_QuestAdminGet`, `sp_FactionGetAll`, `sp_GetMobLootOverview`, `sp_QuestAdminValidate`,
`sp_QuestAdminGetExclusiveRewards`, `sp_QuestAdminSave`, `sp_QuestAdminSetEnabled`, `sp_QuestGetVersions`,
`sp_QuestGetVersion` and `sp_QuestGetRewards`, plus SELECT on
`Timeline`. The legacy quest endpoint keeps its existing permissions.
[PreviewQuestReset and ResetQuestProgress](docs/QuestXReset.md) use the signed character name and require EXECUTE on `sp_QuestAdminPreviewReset` and `sp_QuestAdminResetProgress`.
The migration routes additionally require EXECUTE on `sp_QuestAdminPreviewSaveImpact`
and `sp_QuestAdminSaveWithMigration`. The integration suite uses test doubles for
migration and [Phase 4 reward acquisition](docs/QuestXAdmin.md#phase-4-deployment)
in its disposable database.

Run unit tests after `make build` with `ctest --test-dir build --output-on-failure`.
For HTTP integration tests, run `python3 tests/test_quest_x_admin.py build/DaraApi`
as a non-root user with MySQL 8 server and client tools on PATH. The script starts
its own socket-only MySQL instance in a temporary directory, loads both SQL
modules and test fixtures, and runs the API on loopback. It ignores the game's database
settings. To include this suite in CTest, configure CMake with
`-DQUEST_X_ADMIN_INTEGRATION=ON`.

## Check the mob catalog database account

Run `make CheckMobGrants` to print the MySQL login, effective account, selected
database, active roles and grants using the server's local configuration.
This read-only command exits without starting a server. Keep the report private.
See [required privileges](docs/MobCatalog.md#check-the-mysql-account).

## One-off MySQL test

From the repository directory, load your local `.env` and run the test:

```sh
make build
(set -a; source ./.env && ./build/DaraApi Test1)
```

`Test1` connects to MySQL, runs the read-only query below, prints the result
as JSON to standard output, and exits. The HTTP listener is skipped.

```sql
SELECT * FROM `Lootinfo` ORDER BY `Storetime` DESC LIMIT 10;
```

The MySQL account needs `SELECT` on `Lootinfo`. The table name must match
the spelling in MySQL. The result has a `rows` array with one JSON object per
row, printed one row per line. Column values are strings, with SQL NULL represented by JSON null and
binary values represented as hexadecimal strings prefixed with `0x`.

Standard error carries UTC timestamps, connection and query timings, and
row counts. If the connection or query fails, the command exits nonzero and
logs an `ERROR:` line with the MySQL error code and SQLSTATE.

### Harvest leaders

```sh
(set -a; source ./.env && ./build/DaraApi Test2)
```

`Test2` runs `CALL sp_GetHarvestLeaders();` using the configured database.
It prints each row-producing result set as an array in the JSON
`resultSets` array, with one row per line as in `Test1`. The MySQL
account needs `EXECUTE` on the procedure. The HTTP listener is skipped.

## API benchmark

Requires Python 3, curl and an exported `DARA_API_TOKEN` for the requested character. By default, the script sends 100 requests to
`POST https://gameinfo.daraempire.com/api/v001/daraapi/QuestGetOpen`. Ten concurrent
clients each make ten sequential requests using `MeRobot`.

```sh
./scripts/benchmark_api.py
./scripts/benchmark_api.py --path /QuestGetOpen --data '{"charName":"OtherCharacter"}'
```

Repeat `--data` once per client to test distinct payloads for the same character, or use one payload
for all clients. Use `--base-url`, `--users`, and `--requests` to change the
destination or workload. Only benchmark routes you intend to call repeatedly.

The script reports HTTP statuses, curl failures, throughput in attempts
per second, and latency for successful requests, including p95. Each
request uses a fresh curl process and connection. The script discards
response bodies and exits nonzero if any request fails.

## GitHub

The expected SSH remote is `git@github.com:sikhor/DaraApi.git`. To create the
repository as private and push the initial commit, run from this directory:

```sh
gh auth login --hostname github.com --git-protocol ssh
gh repo create sikhor/DaraApi --private
git push -u origin main
```

If the repository already exists, run only the push after authenticating.

## QuestX Player

[Game-server API and Unreal contract](docs/QuestXPlayer.md) · [Windows MySQL handoff](docs/QuestXPlayerMySQLContract.md)

The POST operations under `/api/QuestXPlayer/` are disabled unless a separate
`DARA_QUEST_SERVER_JWT_SECRET` is configured. Install and verify the Windows-owned
procedures first. Enable the isolated contract suite with
`cmake -S . -B build -DQUEST_X_PLAYER_INTEGRATION=ON`, run `make build` and
`ctest --test-dir build -R QuestXPlayer --output-on-failure`.

The player integration suite requires the Windows SQL snapshots in `SQLLookup/`.
See [real Bootstrap and ApplyEvent results, HTTPS checks and reproduction](docs/QuestXPlayerBenchmark.md)
and [remaining Windows work](docs/QuestXPlayerMySQLContract.md#phase-3-windows-work).
