# DaraAdmin inventory handoff

Send an HTTPS GET to
`https://gameinfo.daraempire.com/api/v001/daraapi/api/DaraAdmin/GetInventoryClass`.
Apache strips the existing `/api/v001/daraapi` prefix once. DaraApi receives
`GET /api/DaraAdmin/GetInventoryClass` on loopback. Send no query parameters or body.

```http
Authorization: Bearer <JWT>
X-CustomerGUID: <configured customer GUID>
Accept-Encoding: gzip
```

Include the customer header when required by the deployment. Keep any existing proxy check.
This checkout had no customer setting, so the new optional `DARA_CUSTOMER_GUID` setting
requires exactly one matching header on this endpoint when nonempty. Compression is optional.
No moderator key or Node-RED route is involved.

DaraApi verifies HS256 with the same raw `DARA_API_JWT_SECRET` as QuestXAdmin.
Unreal checks OWS IsAdmin before signing the exact string `dara_admin` in the
`roles` array. The issuer must be `dara-game-server`, the audience must be
`dara-api` or include it in an array, and `characterName` must be a nonblank string.
Use integer Unix seconds with `1 <= exp - iat <= 300`. DaraAdmin accepts `iat` up to 30 seconds
ahead of the API clock. Expiration and optional `nbf` remain strict. The API requires
`now < exp` and, when present, `nbf <= now`. Synchronize clocks and renew before expiry.
QuestXAdmin shares these timing rules and requires its own `quest_admin` role.
Never log the token, customer header, secrets or catalog.

## Diagnose rejected inventory requests

The service writes one UTC rejection line to stderr for each inventory authentication
or authorization failure. Foreground runs show it in the server terminal. For
`make StartServerBackground`, follow only these entries from the repository root.

```bash
tail -n 0 -F log/DaraApi.log | grep --line-buffered -F 'DaraAdmin GetInventoryClass rejected'
```

Retry synchronization with a fresh token. An issue time over 30 seconds ahead produces
`DaraAdmin GetInventoryClass rejected status=401 reason=JWT_IAT_IN_FUTURE`.
The reason comes from a fixed list. The service keeps request values and exception
messages out of these entries. The HTTP error body remains unchanged.

| Logged reason | Check |
|---|---|
| AUTH_HEADER_MISSING, AUTH_HEADER_DUPLICATE, AUTH_HEADER_INVALID | Forward exactly one Authorization header with the Bearer scheme. |
| JWT_MALFORMED, JWT_ALGORITHM_INVALID | Check compact JWT encoding and HS256. |
| JWT_SIGNATURE_INVALID | Verify that the issuer and API use the same signing key and the token reaches the API intact. |
| JWT_ISSUER_INVALID, JWT_AUDIENCE_INVALID | Check the issuer and audience above. |
| JWT_IAT_INVALID, JWT_EXP_INVALID, JWT_NBF_INVALID | Check required timestamps and integer Unix seconds. |
| JWT_EXPIRED, JWT_IAT_IN_FUTURE, JWT_NOT_YET_VALID | Check clock synchronization, token age and optional nbf. |
| JWT_LIFETIME_INVALID | Set exp to iat plus 1 through 300 seconds. |
| JWT_CHARACTER_INVALID, JWT_ROLES_INVALID | Check the nonblank character name and string array format. |
| JWT_VERIFICATION_FAILED | Verification failed without a more specific classification. |
| DARA_ADMIN_ROLE_MISSING | Check the signed role after the server verifies OWS IsAdmin. |
| CUSTOMER_GUID_MISSING, CUSTOMER_GUID_INVALID | Check that exactly one configured customer header arrives. |
| HTTPS_REQUIRED | Check HTTPS and the proxy's X-Forwarded-Proto setting. |

## Response

HTTP 200 returns `application/json` with `Cache-Control: no-store`. The top-level
`schemaVersion` is the number 2, `count` is the length of `items`, and the array preserves
the entire procedure order. An empty rowset gives `{"schemaVersion":2,"count":0,"items":[]}`.
Every item contains all 27 properties. For example, a single synthetic row gives

```json
{
  "schemaVersion": 2,
  "count": 1,
  "items": [{
    "itemId": "WP_Test", "itemName": "Iron \"Sword\" 雪", "type": "Weapon",
    "slot": "Equipment.Slot.HandR", "armorLevel": null, "isClassRestricted": false,
    "charClass": "Bordger", "gender": "", "value": 0, "quality": "Medium",
    "maxStackSize": 1, "stat1": "Speed", "stat1Value": -1.25,
    "stat2": "None", "stat2Value": 0, "stat3": "None", "stat3Value": 0,
    "stat4": "None", "stat4Value": 0, "stat5": "None", "stat5Value": 0,
    "description": "<tag>Test</tag>", "lore": false, "temporary": true, "noTrade": null,
    "acquisitionType": "QuestExclusive", "acquisitionLocked": true
  }]
}
```

The integer fields `armorLevel`, `value`, `maxStackSize` and boolean fields
`isClassRestricted`, `lore`, `temporary` (SQL `ItemTemporary`), `noTrade` preserve
SQL NULL as JSON null. Stat values are finite numbers. The required boolean
`acquisitionLocked` maps SQL 0 to false and 1 to true. All other fields are strings.

`acquisitionType` must exactly match one of `Unassigned`, `Common`, `MobRestricted`,
`MobExclusive`, `QuestRestricted`, `QuestExclusive`, `CraftRestricted`, `HarvestExclusive`,
`HarvestRestricted` or `Pickup`. Missing columns, NULL acquisition fields, unknown
types or invalid lock values fail the entire request with HTTP 500 and `DATABASE_ERROR`.

There are no image, icon, internal ID or store time fields.

| HTTP | Meaning |
|---|---|
| 400 | Query parameters or request body |
| 401 | Missing, malformed, invalid or expired credentials. Includes `WWW-Authenticate: Bearer` |
| 403 | Insufficient role, failed customer check or missing trusted HTTPS indication |
| 405 | Wrong method. Includes `Allow: GET` |
| 500 | Database failure, wrong schema or invalid rowset. No partial catalog |
| 503 | Database worker queue full |

Example error

```json
{"success":false,"errorCode":"DATABASE_ERROR","message":"Could not read inventory."}
```

## Deploy schema version 2

1. Confirm the target API account can execute `CALL sp_DaraAdminGetInventoryClass();`
   on the game database. Expect one rowset with the original 25 columns followed by
   `AcquisitionType` (VARCHAR) and `AcquisitionLocked` (TINYINT). Keep the existing
   EXECUTE grant. This release requires no SQL installation or migration.
2. Save the previous binary, run `make build` on Linux and restart the intended
   DaraApi service with the rebuilt `build/DaraApi` and existing environment.
   Preserve the configured database spelling, proxy prefix, HTTPS forwarding,
   compression, signing key and optional customer GUID.
3. Through the HTTPS proxy, verify 401 without a JWT, 403 without the role, and
   200 with a fresh administrator JWT. Confirm numeric version 2, all 27 fields,
   boolean lock values and matching SQL, count and array lengths on a stable snapshot.
   Verify synchronization in Unreal.
4. If rollback is necessary, disable inventory synchronization before restoring the
   previous binary. The old mapper rejects 27 columns and the current Unreal client
   requires version 2. Keep synchronization disabled until compatible versions are in place.

## Verification and limits

With private MySQL available, run `cmake -S . -B build -DQUEST_X_ADMIN_INTEGRATION=ON`,
`make build`, then `ctest --test-dir build -R 'DaraAdminHttp|QuestXAdmin'`.
The HTTP test intercepts the expected CALL on a disposable MySQL socket and substitutes
a synthetic SELECT. It also forwards a real missing-procedure call for the 500 case.
It never installs the Windows routine. It checks all ten acquisition types with both
boolean values, invalid and missing fields, and unauthorized requests.

The application buffers the complete result before writing. There is no catalog row cap
or pagination. Existing limits include 8 KiB request headers, 3-second Connector socket
timeouts and a 5-second HTTP write deadline. Disconnects cancel queued work and stop
row processing. A blocking Connector call may finish or time out before cancellation
is observed. Confirm deployed proxy timeouts, response size limits, compression and
client capacity with the actual catalog. The deployed proxy was not tested for this release.

## Item acquisition management

Use the same HTTPS proxy, signed `dara_admin` role, JWT timing rules and configured
`X-CustomerGUID` check as inventory. All three endpoints return JSON with
`Cache-Control: no-store`. Acquisition details are read on each request.
`GetInventoryClass` continues to use schema version 2.

| Method | Linux path | Purpose |
|---|---|---|
| GET | `/api/DaraAdmin/GetItemAcquisition?itemId=Exarch050401` | Read current policy, sources, conflicts and history. Send one URL-encoded item ID and no body. |
| POST | `/api/DaraAdmin/UpdateItemAcquisition` | Apply a manual classification and lock it. |
| POST | `/api/DaraAdmin/ResetItemAcquisition` | Restore the displayed automatic classification and unlock it. |

Send both POST requests as `application/json` without query parameters. Include
exactly these five fields. For example, a manual update might send

```json
{
  "itemId": "Exarch050401",
  "acquisitionType": "QuestRestricted",
  "expectedAcquisitionType": "CraftRestricted",
  "expectedAcquisitionLocked": false,
  "changeReason": "Reserved for armor quest series"
}
```

Use a nonblank item ID of up to 255 characters and a change reason string of
up to 512 characters. Both types must match the case-sensitive inventory list
above. Copy the expected type and boolean lock state from the last read.
For a reset, send the displayed `automaticType` as `acquisitionType`. MySQL
rechecks that value. The actor comes from the verified JWT `characterName`.
Duplicate fields and extra fields including client-supplied identities are rejected.

### Acquisition response

All three calls return HTTP 200 with the same shape. This example shows a
manual change. The three arrays retain procedure order and can each be empty.
Source keys are strings even when numeric. UTC history timestamps retain the
precision supplied by MySQL.

```json
{
  "itemId": "Exarch050401",
  "acquisitionType": "QuestRestricted",
  "acquisitionLocked": true,
  "automaticType": "CraftRestricted",
  "refreshRequired": true,
  "sources": [{"sourceKind":"Recipe","sourceKey":"123","detail":"","inPool":false}],
  "conflicts": [{"acquisitionType":"MobExclusive","sourceKind":"Recipe","sourceKey":"123"}],
  "history": [{
    "previousType":"CraftRestricted","newType":"QuestRestricted",
    "previousLocked":false,"newLocked":true,"changedBy":"MeRobot",
    "changedAt":"2026-12-27T10:00:00.000000Z","changeReason":"Reserved for armor quest series"
  }]
}
```

Errors use the existing `success: false`, `errorCode` and `message` envelope.

| HTTP | Codes |
|---|---|
| 400 | `INVALID_ACQUISITION_REQUEST`, `INVALID_ACQUISITION_TYPE`, `INVALID_QUERY_PARAMETERS`, `INVALID_REQUEST` |
| 401 | `UNAUTHORIZED` |
| 403 | `FORBIDDEN`, `HTTPS_REQUIRED` |
| 404 | `ITEM_NOT_FOUND` |
| 405 | `METHOD_NOT_ALLOWED` |
| 409 | `ACQUISITION_STALE` |
| 413 | `PAYLOAD_TOO_LARGE` for POST bodies over 1 MiB |
| 415 | `UNSUPPORTED_MEDIA_TYPE` |
| 422 | `ACQUISITION_CONFLICT` |
| 500 | `DATABASE_ERROR` |
| 503 | `CATALOG_BUSY`, `DATABASE_BUSY`, `DATABASE_UNAVAILABLE` |

Reload the item after a stale response or uncertain write outcome before
deciding whether to submit another change. The API does not retry writes.
MySQL owns locking, transactions and history. When `refreshRequired` is true,
an authorized QuestXAdmin operator can explicitly use
`POST /api/QuestXAdmin/AdminRefreshLootSystem`. Acquisition edits never
trigger that operation automatically.

### Phase 5 deployment

1. Confirm the prepared SQL SECURITY DEFINER procedures are present on the
   configured schema. Give the API account EXECUTE on
   `sp_DaraAdminGetItemAcquisition` and `sp_DaraAdminSetItemAcquisition`.
   Keep the existing inventory grant. No direct inventory write grants are needed.
2. Run `cmake -S . -B build -DQUEST_X_ADMIN_INTEGRATION=ON`, `make build` and
   `ctest --test-dir build -R Dara --output-on-failure`. These tests use private
   MySQL test doubles. Verify real procedure compatibility in staging.
3. Save the current binary, deploy `build/DaraApi` and restart the intended
   service with its existing environment. Forward the three paths through the
   existing HTTPS proxy with authorization, customer and protocol headers.
4. Check local `/health` and `/ready`. Verify inventory version 2 and a known
   item through HTTPS. On a disposable staging item, update and reset, then
   check the returned history, lock and actor. Verify 401 and 403 with missing
   credentials and insufficient role respectively.
5. To roll back the API, restore the previous schema version 2 binary and
   restart. Existing acquisition changes and history persist in MySQL.
