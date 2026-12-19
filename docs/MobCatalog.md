# Synchronize the mob catalog

Send the complete Unreal Editor DataTable to
`POST https://gameinfo.daraempire.com/api/v001/daraapi/api/QuestXAdmin/AdminSyncMobCatalog`.
Apache removes the public prefix and forwards `POST /api/QuestXAdmin/AdminSyncMobCatalog` to the loopback listener.
No query parameters are supported.

Use a short-lived [DaraApi bearer token](../README.md#bearer-tokens) with the signed
`roles` array containing `quest_admin`. The issuer must grant this role only to authorized
editors. A player token without this role receives 403. Keep the signing secret off clients.

```bash
curl --fail-with-body --show-error \
  -H "Authorization: Bearer ${DARA_API_TOKEN}" \
  -H 'Content-Type: application/json; charset=utf-8' \
  --data-binary @DaraMobDataTable.json \
  https://gameinfo.daraempire.com/api/v001/daraapi/api/QuestXAdmin/AdminSyncMobCatalog
```

## Request

Send UTF-8 JSON with these exact case-sensitive keys. All fields are required.
This one-row example is suitable for an empty test database. Sending a partial
snapshot to an existing catalog can trigger a retirement conflict.

```json
{
  "version": 1,
  "asset": "/Game/AASikhor/Character/Mob/DaraMobDataTable",
  "count": 1,
  "rows": [{
    "MobId": "001_Spider",
    "MobName": "Small Spider",
    "ClassName": "Small Spider",
    "BlueprintClass": "000MyMobBP_C",
    "SkeletalMesh": "Sk_SpiderBug1",
    "Bloodline": "Insect",
    "Alliance": "Mob",
    "Voice": "Spider",
    "MobLevel": 1,
    "Difficulty": "SingleMob",
    "WeaponMain": "",
    "WeaponOff": "",
    "LegacyLootMinRoll": 1000,
    "QuestItemId": "",
    "IsAggressive": true
  }]
}
```

Use exactly the integer version and asset string shown above. The integer
`count` must equal the nonzero length of `rows`. Within each row, `MobLevel` and
`LegacyLootMinRoll` are integers, `IsAggressive` is a boolean, and all other fields
are strings without NUL characters. String lengths follow the deployed columns.
`MobId` and `MobName` must contain text. IDs are unique under the database column's
collation. Display names may repeat. Use Unreal object names without paths for
`BlueprintClass` and `SkeletalMesh`. Allowed difficulties are `SingleMob`, `GroupMob`,
`RaidMob`, `SingleBoss`, `GroupBoss`, `RaidBoss` and `AllianceBoss`.

## Responses

HTTP 200 returns the committed batch ID, submitted row count and counts of new,
modified, unchanged and retired definitions. The API calculates `unchanged` as
`total - added - changed`. Retirement is disabled.

```json
{"success":true,"importBatchId":15,"total":442,"added":3,"changed":7,"unchanged":432,"retired":0}
```

Errors contain a boolean `success`, a stable string `errorCode` and a human-readable
string `message`. Responses include `Cache-Control: no-store`.

```json
{"success":false,"errorCode":"MOB_RETIREMENT_REQUIRED","message":"The snapshot would retire existing mob definitions."}
```

| HTTP | Error codes |
| --- | --- |
| 400 | INVALID_JSON, INVALID_REQUEST, INVALID_SNAPSHOT |
| 401 | UNAUTHORIZED (Bearer challenge) |
| 403 | FORBIDDEN, HTTPS_REQUIRED |
| 405 | METHOD_NOT_ALLOWED (Allow POST) |
| 409 | DUPLICATE_MOB_ID, MOB_RETIREMENT_REQUIRED, MOB_IMPORT_BUSY |
| 413 | PAYLOAD_TOO_LARGE, TOO_MANY_MOBS |
| 415 | UNSUPPORTED_MEDIA_TYPE |
| 422 | EMPTY_CATALOG, INVALID_MOB, MOB_FIELD_TOO_LONG |
| 500 | IMPORT_FAILED |
| 503 | DATABASE_BUSY (worker queue full) |

For retirement conflicts, restore missing IDs in the full export. Retry a busy
import after the other operation completes. A 500 or disconnected client can
occur after commit. Check import history before resubmitting.

## Database integration required before rollout

Install the separately maintained MySQL 8 catalog objects in `dara`. The API
expects `MobCatalog` to expose all twelve string columns under their JSON names
and `MobId` to use a utf8mb4 collation. It reads lengths and collation through
`information_schema.COLUMNS` and checks distinct IDs with `JSON_TABLE`.
Verify those names against the external DDL.

### Check the MySQL account

Run `make CheckMobGrants` from the repository root. It builds DaraApi and loads
the same local `.env` as `make StartServer`. For a service with its own exported
environment, run `./build/DaraApi CheckMobGrants` in that environment.
The command opens a new connection, reads identity and grants, then exits.
It never starts an HTTP listener or calls either import procedure.

Compare `configuredDatabase` with `session[0].selectedDatabase`. The
`loginIdentity` field comes from `USER()`. Use `effectiveAccount` from
`CURRENT_USER()` for privilege checks, including the host after the @ sign.
The `grants` array contains `SHOW GRANTS` for this account. If `activeRoles`
is not `NONE`, check inherited privileges separately. Keep the report private
because it identifies the account, host and permissions.

Both deployed procedures use `SQL SECURITY INVOKER`. Compare the account's
global, schema and object grants against these requirements.

| Scope | Required privileges |
| --- | --- |
| `dara.*` | CREATE TEMPORARY TABLES |
| `dara.MobCatalog` | SELECT, INSERT, UPDATE |
| `dara.MobCatalogImports` | SELECT, INSERT, UPDATE |
| `dara.sp_ImportMobCatalog` | EXECUTE |
| `dara.sp_ApplyMobSnapshot` | EXECUTE |

The API itself never writes catalog tables directly.

### Import execution

Like QuestXAdmin, the worker binds the body using a prepared
`SET @mob_doc=CONVERT(? USING utf8mb4)` and executes
`CALL sp_ImportMobCatalog(@mob_doc, FALSE)` on that same connection.
This supports large parameters and multiple results with Connector/C++ 1.x.
The worker drains results and clears the variable before reuse. Exceptions
discard the connection. The procedure owns locking and transactions.

**The existing procedure must return its own statistics.** After a successful
commit, return exactly one row in the final result set, using the ID captured
for this invocation when inserting the history row. For example, with a local
variable named `v_batch_id`, finish the routine with

```sql
SELECT ImportBatchId, RowCountImported, Added, Changed, Retired
FROM MobCatalogImports
WHERE ImportBatchId = v_batch_id;
```

Result column order and ASCII capitalization may vary. The API accepts
`total` as an alias for `RowCountImported` and ignores extra audit columns.
Return each required field once. If supplied, `Unchanged` must equal
`RowCountImported - Added - Changed`. Missing or ambiguous fields produce
a server diagnostic with sanitized column labels. Row values stay private.

All five values must be non-null nonnegative integers. The batch ID must be
positive, the count must match the request, and retired must be zero. Missing
or inconsistent results yield 500. No latest-batch lookup is performed.
For predictable errors, signal SQLSTATE `45000` (MySQL error 1644) with exact
`MESSAGE_TEXT` values `MOB_RETIREMENT_REQUIRED`, `MOB_IMPORT_BUSY`,
`DUPLICATE_MOB_ID` or `INVALID_MOB`. Confirm that missing existing IDs fail
atomically with retirement disabled. Unknown procedure errors yield 500.

## Deployment and verification

1. Validate the procedure contract and grants on an independent database first.
   Set `DARA_DB_NAME=dara` in deployment. The existing worker read timeout is
   three seconds. Verify full imports and lock rejection fit this timeout.
2. Run `make build`. Optionally set `DARA_MOB_MAX_MIB` (default 10, range 1–64)
   and `DARA_MOB_MAX_ROWS` (default 10000, range 1–65535). Allow room for the
   request in MySQL `max_allowed_packet` and Apache body limits.
3. Deploy the binary, restart DaraApi and check loopback `/ready`. Enable
   issuance of the role. In the HTTPS virtual host only, forward Authorization
   and **overwrite** any incoming X-Forwarded-Proto with `https`. Keep the
   listener restricted to trusted local access. A local process can set this
   header itself. Example for the default port, if no prefix mapping exists

   ```apache
   <Location "/api/v001/daraapi/api/QuestXAdmin/AdminSyncMobCatalog">
       RequestHeader set X-Forwarded-Proto "https"
   </Location>
   ProxyPass "/api/v001/daraapi/api/QuestXAdmin/AdminSyncMobCatalog" "http://127.0.0.1:8080/api/QuestXAdmin/AdminSyncMobCatalog"
   ```

4. Verify 401 and 403 through the proxy. Use the complete authorized snapshot
   for the first live sync. Check stderr for escaped actor, status, count,
   batch and elapsed milliseconds. Zero indicates an unavailable batch or count.

Run `python3 -B tests/test_mob_catalog.py build/DaraApi` with local MySQL 8
server and client binaries, or configure CMake with `-DMOB_CATALOG_INTEGRATION=ON`
and run CTest. The test starts its own temporary server with networking disabled.
Its procedure fixture exercises the interface only. Repeat integration checks
against the separately maintained SQL on a disposable database before deployment.
