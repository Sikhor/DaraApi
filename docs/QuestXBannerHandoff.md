# QuestX quest banner handoff for Windows and Unreal

## Player HTTP contract

Each applicable object in a successful HTTP 200 response contains a top-level
`questImageId` string. Requests, permissions, status codes, error bodies and
all other response fields keep the [QuestXPlayer contract](QuestXPlayer.md).

| POST route | JSON location | Windows procedure | Result set and last existing column |
| --- | --- | --- | --- |
| `/api/QuestXPlayer/Bootstrap` | `definitions[].questImageId` | `sp_QuestXPlayerBootstrap` | 2, D definitions, after `FailureZoneId` |
| `/api/QuestXPlayer/GetForQuestGiver` | `quests[].questImageId` | `sp_QuestXPlayerGetForQuestGiver` | 2, Q offers, after `QuestXP` |
| `/api/QuestXPlayer/Start` | `definition.questImageId` | `sp_QuestXPlayerStart` | 2, D definition, after `FailureZoneId` |

Example field values within a definition or offer are shown below.

```json
{"questImageId":"T_QuestX_MS_Litter"}
```

```json
{"questImageId":""}
```

Linux passes the stored name through exactly, including case, whitespace and
Unicode. Empty strings, SQL NULL and older result sets without the column all
produce `""`. Unreal handles asset lookup, matching and defaults locally.
No image path, URL or additional request is needed. The field belongs to
each definition or offer, including locked offers and replayed Start results.

## Windows SQL change

Append `d.QuestImageId AS QuestImageId` (`VARCHAR(255)`) to the three existing
SELECT lists above. Use the existing `QuestVersions d` join for the accepted
version on Bootstrap and Start, including receipt replay, and for the offered
version on GetForQuestGiver. A newer publication must not change the banner on
an attempt pinned to an earlier version. Preserve all prior columns, procedure
parameters and [result-set order](QuestXPlayerMySQLContract.md), including
empty sets. No new query, join or result set is required.

## Admin and verification

`quest.questImageId` is part of the existing editable draft. SaveQuest persists
it and GetQuest and GetVersion return it. PreviewSaveImpact and
SaveQuestWithMigration pass the same field inside `pQuest`. Their responses
contain impact or publication metadata. Read back the published quest with
GetQuest or GetVersion to verify persistence.

The Linux HTTP tests exercise the legacy player procedures and use isolated
procedure doubles for the appended column and migration inputs. Run them with
MySQL 8 as a non-root user.

```sh
cmake -S . -B build -DQUEST_X_ADMIN_INTEGRATION=ON -DQUEST_X_PLAYER_INTEGRATION=ON
make build
ctest --test-dir build -R QuestX --output-on-failure
```

After Windows supplies the updated procedures, verify on an independent test
database that the same configured ID appears on the offer, Start, its replay
and Bootstrap. Publish a different banner with FutureAttemptsOnly. Confirm that
the accepted version retains its original banner and new offers use the new
one. Repeat with an empty ID and verify the corresponding admin snapshots.
