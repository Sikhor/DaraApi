"""QuestX availability and abandonment checks on the harness's private MySQL socket."""
from concurrent.futures import ThreadPoolExecutor
from datetime import datetime
import json
import re
import statistics
import threading
import time
import uuid


def strict_json(raw):
    def unique(pairs):
        obj = dict(pairs)
        assert len(obj)==len(pairs), 'Duplicate JSON key'
        return obj

    doc = json.loads(raw, object_pairs_hook=unique)
    validate_fields(doc)
    return doc


def validate_fields(doc):
    for key in ('serverTime','nextRefreshAt','nextExpirationAt','updatedAt','finishedAt'):
        value = doc.get(key)
        if value is not None:
            assert re.fullmatch(r'\d{4}-\d\d-\d\dT\d\d:\d\d:\d\d\.\d{6}Z',value)
            datetime.strptime(value,'%Y-%m-%dT%H:%M:%S.%fZ')
    for key in ('revision','previousRevision','nextSequence','sequence','attemptId','currentRevision'):
        if key in doc:
            assert re.fullmatch(r'0|[1-9][0-9]*',doc[key]) and int(doc[key])<2**64
    for change in doc.get('attemptChanges',[]):
        assert type(change['questVersion']) is int
        validate_fields(change)
    if 'questGivers' in doc:
        assert set(doc)=={'success','serverTime','revision','zoneId','nextRefreshAt','questGivers'}
        assert doc['success'] is True and isinstance(doc['questGivers'],list)
        for row in doc['questGivers']:
            assert set(row)=={'questGiver','availableCount','repeatableCount','minQuestLevel','minRepeatableLevel'}
            for key in ('availableCount','repeatableCount'):
                assert type(row[key]) is int
            for key in ('minQuestLevel','minRepeatableLevel'):
                assert row[key] is None or type(row[key]) is int


def gameplay(sql):
    # Compare persisted rows, including receipts and objective progress, without a
    # Bootstrap that could itself reconcile an overdue attempt.
    tables = ('CharacterQuestState','CharacterQuests','CharacterQuestSteps',
              'CharacterQuestHistory','QuestXCommandReceipts','QuestRewardGrants','QuestXLootCredits')
    return sql(';'.join(f"SELECT '{table}', t.* FROM {table} t ORDER BY 2,3" for table in tables))


def counters(sql):
    # Client CALL statements only. The internal helper is not another client round trip.
    result = sql("""SELECT COALESCE(SUM(COUNT_STAR),0), COALESCE(SUM(SUM_ERRORS),0)
                    FROM performance_schema.events_statements_summary_by_account_by_event_name
                    WHERE USER='qx_player' AND EVENT_NAME LIKE 'statement/sql/call%'""")
    return tuple(map(int,result.split()))


def read_zone(post, sql, payload, status=200):
    state = gameplay(sql)
    calls, errors = counters(sql)
    doc = post('GetNPCAvailability',payload,status)
    assert counters(sql)==(calls+1, errors)
    assert gameplay(sql)==state
    return doc


def burst(post, sql, workers, zone):
    names = [f'Indicator{i:02}' for i in range(20)]
    sql("INSERT INTO LevelInfo(CharName,Level,CharClass) VALUES "+
        ','.join(f"('{n}',10,'Mage')" for n in names))
    for name in names:
        post('Bootstrap',dict(characterName=name))
    barrier = threading.Barrier(len(names),timeout=10)

    def timed(name):
        barrier.wait()
        start = time.perf_counter()
        doc = post('GetNPCAvailability',dict(characterName=name,zoneId=zone))
        elapsed = (time.perf_counter()-start)*1000
        assert doc['revision']=='0' and len(doc['questGivers'])==3
        return elapsed

    def connections():
        return list(map(int,sql("SELECT CURRENT_CONNECTIONS,TOTAL_CONNECTIONS FROM "
                                 "performance_schema.users WHERE USER='qx_player'").split()))

    state = gameplay(sql)
    prior = connections()
    calls, errors = counters(sql)
    with ThreadPoolExecutor(max_workers=len(names)) as pool:
        times = sorted(pool.map(timed,names))
    total, failed = counters(sql)
    after = connections()
    assert total-calls==20 and failed==errors and gameplay(sql)==state
    assert 0<after[0]<=workers
    print('Availability burst',dict(requests=20,client_calls=total-calls,db_errors=failed-errors,
          workers=workers,connections_before=prior[0],connections_after=after[0],
          opened=after[1]-prior[1],ms=[round(t,3) for t in times],
          median_ms=round(statistics.median(times),3),p95_ms=round(times[18],3)),flush=True)


def schedule(read, sql, base):
    # Move a single fixture window around MySQL's UTC clock, without sleeps.
    def window(start, end):
        sql(f"""UPDATE QuestVersions SET AvailabilityType='DateRange',
                AvailableFrom=UTC_TIMESTAMP(6)+INTERVAL {start} HOUR,
                AvailableUntil=UTC_TIMESTAMP(6)+INTERVAL {end} HOUR
                WHERE QuestId='Once' AND QuestVersion=1""")
        return read(base)

    def boundary(column):
        return sql(f"""SELECT DATE_FORMAT({column},'%Y-%m-%dT%H:%i:%s.%fZ')
                       FROM QuestVersions WHERE QuestId='Once' AND QuestVersion=1""")

    future = window(1,2)
    assert len(future['questGivers'])==2 and future['nextRefreshAt']==boundary('AvailableFrom')
    active = window(-1,1)
    assert len(active['questGivers'])==3 and active['nextRefreshAt']==boundary('AvailableUntil')
    ended = window(-2,-1)
    assert len(ended['questGivers'])==2 and ended['nextRefreshAt'] is None
    sql("UPDATE QuestVersions SET AvailabilityType='Always',AvailableFrom=NULL,AvailableUntil=NULL "
        "WHERE QuestId='Once' AND QuestVersion=1")


def publish_opposite_policies(sql):
    # Advance only the published pointers. Never edit either accepted version.
    sql("""
        INSERT INTO QuestVersions(QuestId,QuestVersion,QuestName,QuestLevel,SuccessMsg,QuestReqId,
            QuestGiver,QuestZoneId,RestrictedClass,QuestDevStatus,RepeatType,RepeatCooldownSeconds,
            ResetTimeUTC,ResetWeekday,TimeLimitSeconds,AllowRetry,RetryCooldownSeconds,CanAbandon)
        SELECT QuestId,2,QuestName,QuestLevel,SuccessMsg,QuestReqId,QuestGiver,QuestZoneId,
            RestrictedClass,QuestDevStatus,RepeatType,RepeatCooldownSeconds,ResetTimeUTC,
            ResetWeekday,TimeLimitSeconds,AllowRetry,RetryCooldownSeconds,NOT CanAbandon
        FROM QuestVersions WHERE QuestId IN ('Leave','Stay') AND QuestVersion=1;
        INSERT INTO QuestStepVersions(QuestId,QuestVersion,QuestStepId,QuestStepOrder,Action,
                                      ItemName,NeededItems,QuestStepZoneId,QuestStepArea)
        SELECT QuestId,2,QuestStepId,QuestStepOrder,Action,ItemName,NeededItems,QuestStepZoneId,QuestStepArea
        FROM QuestStepVersions WHERE QuestId IN ('Leave','Stay') AND QuestVersion=1;
        UPDATE Quests SET QuestVersion=2 WHERE QuestId IN ('Leave','Stay');
    """)
    assert sql("""SELECT q.QuestId,d.QuestVersion,d.CanAbandon FROM Quests q
                  JOIN QuestVersions d USING(QuestId,QuestVersion)
                  WHERE q.QuestId IN ('Leave','Stay') ORDER BY q.QuestId""").splitlines()==[
                      'Leave\t2\t0','Stay\t2\t1']


def verify_commit(sql, cmd, result):
    aid = int(cmd['attemptId'])
    assert sql(f"SELECT COUNT(*) FROM CharacterQuests WHERE Id={aid}")=='0'
    assert sql(f"SELECT COUNT(*) FROM CharacterQuestSteps WHERE CharacterQuestId={aid}")=='0'
    assert sql(f"SELECT COUNT(*) FROM CharacterQuestHistory WHERE CharacterQuestId={aid} AND Result='Abandoned'")=='1'
    ident = uuid.UUID(cmd['commandId'])
    saved = sql(f"""SELECT s.Revision,s.NextSequence,r.Revision,r.SequenceNo,r.ServerId,
                      DATE_FORMAT(r.DecisionTime,'%Y-%m-%dT%H:%i:%s.%fZ')
                    FROM QuestXCommandReceipts r JOIN CharacterQuestState s USING(CharacterName)
                    WHERE r.Operation='Abandon' AND r.CommandId='{ident}' AND r.Outcome='Abandoned'""")
    assert saved.split('\t')==[result['revision'],result['nextSequence'],result['revision'],
                               cmd['sequence'],'world-1',result['serverTime']]
    assert int(result['revision'])==int(cmd['expectedRevision'])+1
    assert int(result['nextSequence'])==int(cmd['sequence'])+1


def lifecycle(post, sql, zone, capture):
    who = dict(characterName='Lifecycle')
    sql("INSERT INTO LevelInfo(CharName,Level,CharClass) VALUES ('Lifecycle',10,'Mage')")
    base = dict(who,zoneId=zone)
    giver = dict(base,questGiver='Dungona')

    def check_count(expected):
        doc = read_zone(post,sql,base)
        assert sum(r['availableCount'] for r in doc['questGivers'] if r['questGiver']=='Dungona')==expected
        return doc

    def command(snapshot):
        return dict(who,commandId=str(uuid.uuid4()),sequence=snapshot['nextSequence'],
                    expectedRevision=snapshot['revision'])

    initial = post('Bootstrap',who)
    indicators = check_count(1)
    offer, = post('GetForQuestGiver',dict(giver,includeLocked=False))['quests']

    def start(snapshot):
        return post('Start',dict(command(snapshot),**giver,questId=offer['questId'],
                                 offeredVersion=offer['questVersion']))['attempt']

    first = start(initial)
    check_count(0)
    active = post('Bootstrap',who)
    assert active['attempts']==[first]
    cmd = dict(command(active),**{k:first[k] for k in ('attemptId','questId','questVersion')})
    result = post('Abandon',cmd)
    assert result['replayed'] is False and result['nextExpirationAt'] is None and result['cooldowns']==[]
    verify_commit(sql,cmd,result)
    check_count(1)
    empty = post('Bootstrap',who)
    assert empty['attempts']==empty['definitions']==[]
    second = start(empty)
    assert second['attemptId']!=first['attemptId']
    state = gameplay(sql)
    assert post('Abandon',cmd)==dict(result,replayed=True)
    assert gameplay(sql)==state and post('Bootstrap',who)['attempts']==[second]
    if capture:
        with open(capture,'w') as out:
            json.dump(dict(GetNPCAvailability=indicators,Abandon=result),out,indent=2)
            out.write('\n')
    print('Indicator, journal, reacceptance and delayed replay lifecycle passed')
