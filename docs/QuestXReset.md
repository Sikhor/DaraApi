# QuestXAdmin completed quest reset handoff

The Unreal server sends requests over HTTPS through the [admin gateway](QuestXAdmin.md).
Prefix the paths below with `https://gameinfo.daraempire.com/api/v001/daraapi`.
Send these headers and a UTF-8 JSON object up to 1 MiB, with no query string.

```http
Authorization: Bearer <JWT>
Content-Type: application/json
```

The existing JWT verifier checks issuer `dara-game-server`, audience `dara-api`,
signature and lifetime. Both routes require the signed `quest_admin` role.
The exact signed `characterName` supplies SQL `pModerator`. The service actor
setting has no effect on these calls. There is no character override header.
Extra or duplicate fields, including any body identity, are rejected.

All request fields are required strings. Keep the original quest ID verbatim,
1–255 Unicode characters without surrounding whitespace. Scope is case-sensitive.
Responses use `Cache-Control: no-store`. The two HTTP 200 bodies omit the usual
admin `success` flag. Errors keep `success:false`. Examples below are illustrative. See the [Windows handoff](QuestXResetIntegration.md) for captured responses.

## POST /api/QuestXAdmin/PreviewQuestReset

```json
{"questId":"MS_Litter","scope":"Self"}
```

DaraApi calls `sp_QuestAdminPreviewReset(pQuestId, pScope, pModerator)` once.
HTTP 200 returns all fields even when blocked.

```json
{"questId":"MS_Litter","questVersion":8,"scope":"Self","activeExcluded":0,"historyRecords":3,"currentStatus":"Completed","canAbandon":false,"eligibleCharacters":1,"dependentQuests":2,"canReset":true,"reasonCode":"OK","impactToken":"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"}
```

For `Self`, SQL reports the moderator's current state as `None`, `HistoryOnly`,
`Active`, `Completed`, `Failed`, `Expired` or `Abandoned`. Only an active Self
attempt uses the accepted version's `canAbandon`. Even when true, the reset
must leave that attempt and all older history for the pair intact.

```json
{"questId":"MS_Litter","questVersion":8,"scope":"Self","activeExcluded":1,"historyRecords":0,"currentStatus":"Active","canAbandon":true,"eligibleCharacters":0,"dependentQuests":2,"canReset":false,"reasonCode":"ACTIVE_ATTEMPT","impactToken":"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"}
```

For `AllCompleted`, `currentStatus` is `AllCompleted`. SQL includes prior
completers without active attempts. Review eligible characters, excluded
active pairs, history records and dependent quest counts with the moderator.
Only `OK` permits execution. `ACTIVE_ATTEMPT`, `NOTHING_TO_RESET` and
`RESET_TOO_LARGE` block execution. Preserve the SQL token unchanged.

## POST /api/QuestXAdmin/ResetQuestProgress

```json
{"questId":"MS_Litter","scope":"Self","impactToken":"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef","requestId":"01234567-89ab-cdef-0123-456789abcdef","confirmation":""}
```

Use the reviewed preview's 64 lowercase hexadecimal characters and a new
lowercase hyphenated UUID per distinct command. The existing admin UUID
validator rejects the nil UUID. Use `""` for Self confirmation. For
`AllCompleted`, send the exact quest ID including case, e.g. `"MS_Litter"`.
DaraApi calls `sp_QuestAdminResetProgress(pQuestId, pScope, pModerator, pImpactToken, pRequestId, pConfirmation)` once.

HTTP 200 returns the published version, original request identity and SQL totals.

```json
{"questId":"MS_Litter","questVersion":8,"scope":"Self","activeExcluded":0,"historyRecords":3,"requestId":"01234567-89ab-cdef-0123-456789abcdef","resetCharacters":1,"moderatorReset":true,"replayed":false}
```

If delivery is uncertain, retain the exact body, UUID and moderator for retry.
An exact replay returns `replayed:true`. A conflicting UUID returns 409.
No automatic retry, preview, abandonment or broadcast occurs. For either
scope Unreal refreshes the requesting moderator when `moderatorReset` is true.

## Errors

```json
{"errorCode":"IMPACT_CHANGED","message":"Quest impact changed. Review the impact again.","success":false}
```

```json
{"errorCode":"INTERNAL_ERROR","message":"Could not complete the request.","success":false}
```

Known SQLSTATE `45000` messages pass through exactly as `errorCode`.
Treat conflicts as a stop for moderator review.

| HTTP | Codes |
| --- | --- |
| 400 | INVALID_REQUEST, RESET_SCOPE_INVALID, IMPACT_TOKEN_INVALID, RESET_CONFIRMATION_INVALID, INVALID_QUERY_PARAMETERS |
| 401 | UNAUTHORIZED with WWW-Authenticate Bearer |
| 403 | FORBIDDEN, MODERATOR_REQUIRED |
| 404 | QUEST_NOT_FOUND |
| 405 | METHOD_NOT_ALLOWED with Allow POST |
| 409 | ACTIVE_ATTEMPT, NOTHING_TO_RESET, RESET_TOO_LARGE, IMPACT_CHANGED, REQUEST_ID_CONFLICT |
| 413 | PAYLOAD_TOO_LARGE |
| 415 | UNSUPPORTED_MEDIA_TYPE |
| 500 | INTERNAL_ERROR for unexpected signals, malformed results or other unexpected failures |
| 503 | DATABASE_BUSY, DATABASE_UNAVAILABLE |

`IMPACT_TOKEN_INVALID` is 400 for reset. The migration routes retain 409.

## Verification and release

Run the real [MySQL 8.4 regression suite](QuestXResetIntegration.md) before release.
The separate `QuestXResetHttp` target uses scripted responses to exercise malformed
result handling and does not verify database semantics. The real target uses only
the supplied SQL installers and private disposable fixtures.

After a timeout the procedure may still commit. Keep the original confirmation,
moderator, token and request ID and retry the identical command. If the server
returns a conflict, stop and require moderator review before any new reset.
