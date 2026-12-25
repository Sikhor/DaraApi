"""Real Windows QuestX reset integration. Only a newly initialized private 8.4 socket is used."""
import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from contextlib import contextmanager
import http.client
import json
import os
from pathlib import Path
import re
import secrets
import shutil
import socket
import subprocess
import tempfile
import threading
import time
import unittest
import uuid

from test_quest_x_admin import ROOT, PREFIX, bearer, process
from test_quest_x_player import player_api, request, token

Q = 'TEST_QuestReset'
PREVIEW = 'PreviewQuestReset'
RESET = 'ResetQuestProgress'
ALL = 'AllCompleted'
SCHEMA = 'test_qx_reset'
PUBLIC = ['sp_QuestAdminPreviewReset', 'sp_QuestAdminResetProgress']
PLAYER = ['Bootstrap', 'GetForQuestGiver', 'GetNPCAvailability', 'Start', 'ApplyEvent', 'Abandon']
DATA = ['CharacterQuestState', 'CharacterQuests', 'CharacterQuestHistory', 'CharacterQuestSteps',
        'QuestRewardGrants', 'QuestXCommandReceipts', 'QuestXLootCredits', 'QuestResetReceipts',
        'QuestResetAudit', 'Inventory']
DEFS = ['Quests', 'QuestVersions', 'QuestSteps', 'QuestStepVersions', 'QuestRequirements',
        'QuestRewardChoices', 'QuestFactionRewards']


def uid():
    return str(uuid.uuid4())


@contextmanager
def private84(binary):
    if not binary:
        raise RuntimeError('Specify a MySQL 8.4 mysqld with --mysqld')
    base = Path(binary).resolve().parents[1]
    with tempfile.TemporaryDirectory(prefix='quest84-') as tmp:
        sock = Path(tmp) / 'db.sock'
        cmd = [binary, '--no-defaults', '--basedir='+str(base), '--datadir='+tmp+'/data',
               '--skip-networking', '--mysqlx=OFF', '--skip-log-bin', '--secure-file-priv=NULL',
               '--default-time-zone=+00:00', '--socket='+str(sock), '--pid-file='+tmp+'/db.pid',
               '--log-error='+tmp+'/db.log', '--innodb-buffer-pool-size=256M']
        if (base/'share/mysql-8.4/english').exists():
            cmd.append('--lc-messages-dir='+str(base/'share/mysql-8.4'))
        if not re.search(r'Ver 8\.4\.', subprocess.check_output([binary, '--version'], text=True)):
            raise RuntimeError('Specify a MySQL 8.4 mysqld with --mysqld')
        if subprocess.run(cmd+['--initialize-insecure']).returncode:
            raise RuntimeError(Path(tmp, 'db.log').read_text()[-1500:])
        with process(cmd) as child:
            for _ in range(300):
                if child.poll() is not None:
                    raise RuntimeError(Path(tmp, 'db.log').read_text()[-1500:])
                if sock.exists() and not subprocess.call(['mysqladmin','--no-defaults','-uroot','-S',str(sock),'ping'],
                                                         stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL):
                    break
                time.sleep(.1)
            else:
                raise RuntimeError('MySQL startup timeout')
            yield sock


def install(sock, password):
    cli = ['mysql','--no-defaults','--protocol=SOCKET','-S',str(sock),'-uroot','-BN','--binary-as-hex']
    subprocess.run(cli, input=f'CREATE DATABASE {SCHEMA}; CREATE DATABASE baseline;', text=True, check=True)

    def sql(statement, error=None):
        p = subprocess.run(cli+[SCHEMA], input=statement, capture_output=True, text=True, timeout=90)
        if error:
            assert p.returncode and f'(45000) at line 1: {error}' in p.stderr, error
        elif p.returncode:
            raise RuntimeError(p.stderr.splitlines()[-1][:250])
        return p.stdout.rstrip('\n')

    for module in ('Factions', 'Quests', 'QuestXPlayer', 'QuestXReset'):
        sql((ROOT/'SQLLookup'/f'MySQLCreate{module}.sql').read_text())
    routines = PUBLIC + ['sp_QuestXPlayer'+op for op in PLAYER]
    sql(f"CREATE USER 'qx_player'@'localhost' IDENTIFIED BY '{password}';" +
        ''.join(f"GRANT EXECUTE ON PROCEDURE {SCHEMA}.{name} TO 'qx_player'@'localhost';" for name in routines))
    print('Database', sql('SELECT DATABASE(), VERSION(), @@session.time_zone, @@skip_networking'), flush=True)
    assert sql("SELECT COUNT(*) FROM information_schema.routines WHERE routine_schema=DATABASE() "
               "AND routine_type='PROCEDURE' AND routine_name IN ('sp_QuestAdminPreviewReset',"
               "'sp_QuestAdminResetProgress','sp_QuestResetInternal')") == '3'
    assert sql("SELECT COUNT(*) FROM information_schema.tables WHERE table_schema=DATABASE() AND "
               "table_name IN ('QuestResetReceipts','QuestResetAudit')") == '2'
    assert 'sp_QuestResetInternal' not in sql("SHOW GRANTS FOR 'qx_player'@'localhost'")
    assert sql("SELECT @@autocommit,@@session.time_zone,@@skip_networking") == '1\t+00:00\t1'
    # No helper EXECUTE grant, even if a future route tries to call it.
    with tempfile.NamedTemporaryFile(mode='w') as cnf:
        cnf.write(f'[client]\npassword={password}\n')
        cnf.flush()
        denied = subprocess.run(['mysql','--defaults-file='+cnf.name,'--protocol=SOCKET','-S',str(sock),
                                 '-uqx_player',SCHEMA],capture_output=True,text=True,
                                input="CALL sp_QuestResetInternal('X','Self','Mod',0,NULL,NULL,NULL,@unused)")
        assert denied.returncode and 'ERROR 1370' in denied.stderr
    return sql


class Game:
    def __init__(self, port, sql):
        self.port, self.sql = port, sql

    def player(self, op, name, **fields):
        return json.loads(request(self.port, op, dict(characterName=name, **fields), token()))

    def command(self, name):
        s = self.player('Bootstrap', name)
        return dict(sequence=s['nextSequence'], expectedRevision=s['revision'], commandId=uid())

    def start(self, name, version=2, quest=Q):
        return self.player('Start', name, **self.command(name), questGiver='Guide', zoneId='Camp',
                           questId=quest, offeredVersion=version)['attempt']

    def abandon(self, name, attempt):
        return self.player('Abandon', name, **self.command(name), questId=Q,
                           questVersion=attempt['questVersion'], attemptId=attempt['attemptId'])

    def advance(self, name, attempt, amount):
        s = self.player('Bootstrap', name)
        obj, = attempt['objectives']
        v = attempt['questVersion']
        candidate = dict(attemptId=attempt['attemptId'], questId=Q, questVersion=v,
                         questStepId=obj['questStepId'], activationRevision=obj['activationRevision'])
        r = self.player('ApplyEvent', name, eventId=uid(), sequence=s['nextSequence'], expectedRevision=s['revision'],
                        occurredAt=s['serverTime'], action='Kill', targetId='Wolf' if v == 1 else 'Spider',
                        receiverId='', quantity=amount, zoneId='Camp', areaId='Hill', sourceTransactionId='',
                        candidates=[candidate])
        assert r['outcome'] == 'Applied'

    def seed(self):
        names = ['Mod', 'Other', 'First', 'Repeat', 'Left', 'Empty', 'Failed', 'Expired', 'Protected',
                 'ThenLeft', 'History', 'Cooldown']
        self.sql("""
        CREATE TABLE LevelInfo(id INT AUTO_INCREMENT PRIMARY KEY,CharName VARCHAR(255),Level INT,
          CharClass VARCHAR(255),StoreTime DATETIME(6) DEFAULT CURRENT_TIMESTAMP(6));
        CREATE TABLE Inventory(CharacterName VARCHAR(255) PRIMARY KEY,Item VARCHAR(32),Amount INT);
        INSERT INTO Inventory VALUES ('Mod','Copper',7),('Other','Coin',11);
        INSERT INTO LevelInfo(CharName,Level,CharClass) VALUES """ +
        ','.join(f"('{n}',10,'Mage')" for n in names) + f""";
        INSERT INTO Quests(QuestId,QuestName,QuestDescription,SuccessMsg,QuestReqId,QuestGiver,QuestZoneId,
          RestrictedClass,QuestDevStatus,RepeatType,TimeLimitSeconds,CanAbandon,QuestXP,RetryCooldownSeconds)
        VALUES ('{Q}','Reset','','','','Guide','Camp','All','Ready','Immediate',3600,1,10,3600),
          ('Dependent','Dependent','','','{Q}','Guide','Camp','All','Ready','Never',0,1,0,0),
          ('Unrelated','Unrelated','','','','Guide','Camp','All','Ready','Never',0,1,0,0);
        INSERT INTO QuestSteps(QuestId,QuestStepId,QuestStepOrder,QuestStepName,QuestStepDescription,
          QuestStepSuccessMsg,Action,ItemName,NeededItems,QuestStepZoneId,QuestStepArea)
          SELECT QuestId,11,1,'Old','','','Kill','Wolf',3,'Camp','Hill' FROM Quests WHERE QuestZoneId='Camp';
        CALL sp_QuestPublishVersion('{Q}',NULL);
        CALL sp_QuestPublishVersion('Dependent',NULL);
        CALL sp_QuestPublishVersion('Unrelated',NULL);""")
        for name in names:
            self.player('Bootstrap',name)
        for name in ('First','Left','ThenLeft','Repeat','Mod','History','Other'):
            attempt = self.start(name,1)
            if name == 'First':
                self.advance(name,attempt,1)
            elif name == 'Left':
                self.abandon(name,attempt)
            else:
                self.advance(name,attempt,3)
        self.abandon('ThenLeft',self.start('ThenLeft',1))
        self.start('Mod',1,'Unrelated')
        self.sql(f"""UPDATE Quests SET CanAbandon=0 WHERE QuestId='{Q}';
            UPDATE QuestSteps SET QuestStepId=22,QuestStepName='New',ItemName='Spider' WHERE QuestId='{Q}';
            CALL sp_QuestPublishVersion('{Q}',NULL);
            DELETE FROM CharacterQuests WHERE CharacterName='History';
            UPDATE QuestRewardGrants SET GrantStatus='Granted' WHERE CharacterName='Mod';
            INSERT INTO QuestXLootCredits SELECT UUID_TO_BIN(UUID()),Id,11,CharacterName FROM CharacterQuests
              WHERE CharacterName='Mod' AND QuestId='{Q}';""")
        self.advance('Mod',self.start('Mod'),3)
        self.advance('Cooldown',self.start('Cooldown'),3)
        self.sql("UPDATE CharacterQuests SET RepeatAvailableAt=UTC_TIMESTAMP()+INTERVAL 1 DAY WHERE CharacterName='Cooldown'")
        for name in ('Repeat','Protected'):
            self.advance(name,self.start(name),1)
        failed = self.start('Failed')
        self.sql(f"CALL sp_QuestFail('Failed',{int(failed['attemptId'])},'ScriptedFailure')")
        self.start('Expired')
        self.sql("UPDATE CharacterQuests SET ExpiresAt=UTC_TIMESTAMP()-INTERVAL 1 MINUTE WHERE CharacterName='Expired'")
        self.player('Bootstrap','Expired')
        assert self.sql("SELECT COUNT(*) FROM QuestRewardGrants WHERE CharacterName='Mod' AND GrantStatus='Granted'")=='1'
        assert self.sql("SELECT COUNT(*) FROM QuestRewardGrants WHERE CharacterName='Mod' AND GrantStatus='PendingDelivery'")=='1'
        assert int(self.sql("SELECT COUNT(*) FROM QuestXCommandReceipts"))>0
        assert self.sql("SELECT COUNT(*) FROM QuestXLootCredits")=='1'
        self.sql(';'.join(f'CREATE TABLE baseline.{t} AS SELECT * FROM {t}' for t in DATA+DEFS))

    def restore(self):
        self.sql('SET FOREIGN_KEY_CHECKS=0;' + ''.join(
            f'DELETE FROM {t}; INSERT INTO {t} SELECT * FROM baseline.{t};' for t in reversed(DATA+DEFS)))


def command(preview):
    return dict(questId=Q, scope=preview['scope'], impactToken=preview['impactToken'], requestId=uid(),
                confirmation=Q if preview['scope']==ALL else '')


class ResetTests(unittest.TestCase):
    def setUp(self):
        self.game.restore()
        self.sql = self.game.sql

    def send(self, route, body, who='Mod', status=200, auth=True, lose=False):
        headers = {'Content-Type':'application/json', 'X-Moderator':'Other'}
        if auth:
            headers['Authorization'] = bearer(characterName=who,roles=['quest_admin']) if auth is True else auth
        conn = http.client.HTTPConnection('127.0.0.1',self.game.port,timeout=15)
        try:
            conn.request('POST',PREFIX+route, json.dumps(body) if isinstance(body,dict) else body, headers)
            if lose:
                return
            res = conn.getresponse()
            doc = json.loads(res.read())
            if route == 'sp_QuestResetInternal':
                self.assertEqual((res.status,doc),(404,{'error':'not_found'}))
                return
            self.assertEqual(res.getheader('Cache-Control'),'no-store')
            if res.status == 401:
                self.assertEqual(res.getheader('WWW-Authenticate'),'Bearer')
            if res.status != 200:
                self.assertEqual(set(doc),{'success','message','errorCode'})
                self.assertIs(doc['success'],False)
                self.assertNotRegex(doc['message'],r'(?i)SQLSTATE|sp_quest|traceback|password|CALL |SELECT ')
            else:
                flags = {'canReset','canAbandon'} if route == PREVIEW else {'moderatorReset','replayed'}
                numbers = {'activeExcluded','historyRecords','questVersion'} | (
                    {'dependentQuests','eligibleCharacters'} if route == PREVIEW else {'resetCharacters'})
                strings = {'questId','scope'} | (
                    {'currentStatus','impactToken','reasonCode'} if route == PREVIEW else {'requestId'})
                self.assertEqual(set(doc),flags|numbers|strings)
                for key in doc:
                    self.assertIs(type(doc[key]),bool if key in flags else int if key in numbers else str)
                if route == PREVIEW:
                    self.assertTrue(re.fullmatch('[a-f0-9]{64}',doc['impactToken']))
                else:
                    self.assertEqual(doc['requestId'],body['requestId'])
            self.assertIn(res.status, status if isinstance(status,tuple) else (status,),
                          (route,doc.get('errorCode')))
            return doc
        finally:
            conn.close()

    def snapshot(self):
        # Full rows including deadlines, identifiers, payloads, counters and timestamps.
        rows = {t:set() for t in DATA+DEFS}
        for line in self.sql(';'.join(f"SELECT '{t}', x.* FROM {t} x" for t in rows)).splitlines():
            table,*row = line.split('\t')
            rows[table].add(tuple(row))
        return rows

    def unchanged(self, before):
        after = self.snapshot()
        for table in before:
            self.assertTrue(before[table]==after[table],table)

    def preview(self, who='Mod', scope='Self', state='Completed', reason='OK', eligible=1,
                excluded=0, history=2, abandon=False):
        p = self.send(PREVIEW,dict(questId=Q,scope=scope),who)
        direct = self.sql(f"CALL sp_QuestAdminPreviewReset('{Q}','{scope}','{who}')").split('\t')
        self.assertTrue(p['impactToken']==direct[-1], 'SQL token mismatch')
        self.assertEqual({k:v for k,v in p.items() if k!='impactToken'},
                         dict(questId=Q,scope=scope,currentStatus=state,questVersion=2,
                              eligibleCharacters=eligible,activeExcluded=excluded,historyRecords=history,
                              dependentQuests=1,canAbandon=abandon,canReset=reason=='OK',reasonCode=reason))
        return p

    def verify(self, before, names, who, body, reply, excluded=0):
        names = set(names)
        history = {r for r in before['CharacterQuestHistory'] if r[1] in names and r[2]==Q}
        current = {r for r in before['CharacterQuests'] if r[1] in names and r[2]==Q}
        ids = {r[0] for r in current}
        expected = dict(questId=Q,scope=body['scope'],questVersion=2,requestId=body['requestId'],
                        resetCharacters=len(names),activeExcluded=excluded,historyRecords=len(history),
                        moderatorReset=who in names,replayed=False)
        self.assertEqual(reply,expected)
        before['CharacterQuests'] -= current
        before['CharacterQuestHistory'] -= history
        before['CharacterQuestSteps'] = {r for r in before['CharacterQuestSteps'] if r[1] not in ids}
        revisions = {name:rev for name,rev,seq in before['CharacterQuestState']}
        before['CharacterQuestState'] = {(name,str(int(rev)+(name in names)),seq)
                                         for name,rev,seq in before['CharacterQuestState']}
        after = self.snapshot()
        for table in ('QuestResetReceipts', 'QuestResetAudit'):
            self.assertTrue(before[table] <= after[table])
        receipt, = after.pop('QuestResetReceipts') - before.pop('QuestResetReceipts')
        self.assertEqual(receipt[0],body['requestId'])
        self.assertEqual(receipt[2:10],(who,Q,'2',body['scope'],str(len(names)),str(excluded),
                                        str(len(history)),str(int(who in names))))
        audits = after.pop('QuestResetAudit') - before.pop('QuestResetAudit')
        counts = Counter(r[1] for r in history)
        self.assertEqual({(r[0],r[1],r[5],r[6]) for r in audits},
                         {(body['requestId'],n,str(counts[n]),revisions[n]) for n in names})
        for table in before:
            self.assertTrue(after[table]==before[table],table)

    def reject(self, body, code, who='Mod', status=409):
        before = self.snapshot()
        doc = self.send(RESET,body,who,status)
        self.assertEqual(doc['errorCode'],code)
        self.unchanged(before)
        return doc

    def offers(self,name):
        g = self.game
        npc = g.player('GetNPCAvailability',name,zoneId='Camp')['questGivers']
        quests = g.player('GetForQuestGiver',name,zoneId='Camp',questGiver='Guide',includeLocked=False)['quests']
        self.assertEqual(sum(r['availableCount'] for r in npc),len(quests))
        return {r['questId'] for r in quests}

    def test_transport(self):
        before = self.snapshot()
        for route in (PREVIEW,RESET):
            for method,suffix,media,status,code in [
                ('GET','','application/json',405,'METHOD_NOT_ALLOWED'),
                ('POST','?moderator=Other','application/json',400,'INVALID_QUERY_PARAMETERS'),
                ('POST','','text/plain',415,'UNSUPPORTED_MEDIA_TYPE')]:
                conn = http.client.HTTPConnection('127.0.0.1',self.game.port,timeout=5)
                try:
                    conn.request(method,PREFIX+route+suffix,None if method=='GET' else '{}',
                                 {'Content-Type':media,'Authorization':bearer(roles=['quest_admin'])})
                    response = conn.getresponse()
                    error = json.loads(response.read())
                    self.assertEqual((response.status,error['errorCode']),(status,code))
                    if status==405:
                        self.assertEqual(response.getheader('Allow'),'POST')
                    if route==PREVIEW:
                        self.example(str(status),error)
                finally:
                    conn.close()
        self.unchanged(before)

    def test_self(self):
        self.assertIn('Dependent',self.offers('Mod'))
        before = self.snapshot()
        p = self.preview()
        self.unchanged(before)
        body = command(p)
        result = self.send(RESET,body)
        self.verify(before,{'Mod'},'Mod',body,result)
        offers = self.offers('Mod')
        self.assertNotIn('Dependent',offers)
        self.assertIn(Q,offers)
        fresh = self.game.start('Mod')
        self.assertEqual(fresh['questVersion'],2)
        self.assertNotIn(fresh['attemptId'],self.sql(
            'SELECT CharacterQuestId FROM baseline.CharacterQuestHistory').splitlines())
        obj, = fresh['objectives']
        self.assertEqual((obj['questStepId'],obj['currentAmount']),(22,0))
        self.game.advance('Mod',fresh,3)
        self.assertEqual(self.sql("SELECT COUNT(*) FROM QuestRewardGrants WHERE CharacterName='Mod'"),'3')
        self.assertIn('Dependent',self.offers('Mod'))
        self.example('Self preview',p)
        self.example('Self reset',result)

    def test_active(self):
        for who,abandon in [('First',True),('Protected',False),('Repeat',False)]:
            before = self.snapshot()
            p = self.preview(who,state='Active',reason='ACTIVE_ATTEMPT',eligible=0,excluded=1,
                             history=0,abandon=abandon)
            err = self.reject(command(p),'ACTIVE_ATTEMPT',who)
            self.unchanged(before)
            self.example(who,p)
            self.example('409',err)
        attempt, = self.game.player('Bootstrap','First')['attempts']
        self.game.abandon('First',attempt)
        body = command(self.preview('First',state='Abandoned',history=1))
        self.verify(self.snapshot(),{'First'},'First',body,self.send(RESET,body,'First'))
        self.assertEqual(self.game.start('First')['questVersion'],2)

    def test_empty(self):
        p = self.preview('Empty',state='None',reason='NOTHING_TO_RESET',eligible=0,history=0)
        self.example('409',self.reject(command(p),'NOTHING_TO_RESET','Empty'))

    def test_other_states(self):
        for who,state in [('Left','Abandoned'),('Failed','Failed'),('Expired','Expired'),
                          ('Cooldown','Completed'),('History','HistoryOnly')]:
            with self.subTest(who=who):
                if who in ('Expired','Cooldown'):
                    self.assertNotIn(Q,self.offers(who))
                body = command(self.preview(who,state=state,history=1))
                self.verify(self.snapshot(),{who},who,body,self.send(RESET,body,who))
                self.assertIn(Q,self.offers(who))

    def cohort(self):
        rows = self.sql(f"""SELECT c.CharacterName,IFNULL(q.Status,'-'),COUNT(h.HistoryId)
            FROM (SELECT CharacterName FROM CharacterQuestHistory WHERE QuestId='{Q}' AND Result='Completed'
                  UNION SELECT CharacterName FROM CharacterQuests WHERE QuestId='{Q}' AND Status='Completed') c
            LEFT JOIN CharacterQuests q ON c.CharacterName=q.CharacterName AND q.QuestId='{Q}'
            LEFT JOIN CharacterQuestHistory h ON c.CharacterName=h.CharacterName AND h.QuestId='{Q}'
            GROUP BY c.CharacterName,q.Status""")
        people = {n:(st,int(h)) for n,st,h in (row.split('\t') for row in rows.splitlines())}
        eligible = {n for n,(st,h) in people.items() if st!='Active'}
        return eligible,len(people)-len(eligible),sum(people[n][1] for n in eligible)

    def all_preview(self,who='Mod'):
        names,excluded,hist = self.cohort()
        self.assertEqual(names,{'Mod','Other','History','ThenLeft','Cooldown'})
        self.assertEqual((excluded,hist),(1,7))
        return self.preview(who,ALL,ALL,'OK',len(names),excluded,hist)

    def bulk(self, who):
        before = self.snapshot()
        p = self.all_preview(who)
        self.unchanged(before)
        body = command(p)
        for confirmation in ('','Wrong',Q.lower(),Q+' ',' '+Q):
            self.reject(dict(body,confirmation=confirmation),'RESET_CONFIRMATION_INVALID',who,400)
        names,excluded,_ = self.cohort()
        result = self.send(RESET,body,who)
        self.verify(before,names,who,body,result,excluded)
        self.example('All preview '+who,p)
        self.example('All reset '+who,result)

    def test_all(self):
        self.bulk('Mod')

    def test_outside(self):
        self.bulk('Empty')

    def test_retry(self):
        body = command(self.preview())
        before = self.snapshot()
        initial = self.send(RESET,body)
        self.verify(before,{'Mod'},'Mod',body,initial)
        self.example('Initial before retry',initial)
        self.game.start('Mod')
        before = self.snapshot()
        replay = self.send(RESET,body)
        self.assertEqual(replay,dict(questId=Q,questVersion=2,scope='Self',requestId=body['requestId'],
                                     resetCharacters=1,activeExcluded=0,historyRecords=2,moderatorReset=True,replayed=True))
        self.unchanged(before)
        self.example('Replay',replay)
        self.example('409',self.reject(body,'REQUEST_ID_CONFLICT','Other'))
        self.reject(dict(body,scope=ALL,confirmation=Q),'REQUEST_ID_CONFLICT')

    def test_history_change(self):
        body = command(self.preview())
        self.sql("UPDATE CharacterQuestHistory SET Result='Abandoned' WHERE CharacterName='Mod' AND QuestVersion=1")
        self.example('409',self.reject(body,'IMPACT_CHANGED'))

    def test_publish(self):
        body = command(self.preview())
        self.sql(f"CALL sp_QuestPublishVersion('{Q}',NULL)")
        self.assertEqual(self.sql(f"SELECT QuestVersion FROM Quests WHERE QuestId='{Q}'"),'3')
        self.reject(body,'IMPACT_CHANGED')

    def test_swap(self):
        body = command(self.all_preview())
        self.sql("UPDATE CharacterQuestHistory SET CharacterName='Empty' WHERE CharacterName='History'")
        self.assertEqual(self.cohort(),({'Mod','Other','ThenLeft','Cooldown','Empty'},1,7))
        self.reject(body,'IMPACT_CHANGED')

    @staticmethod
    def example(label,doc):
        safe = dict(doc)
        if 'impactToken' in safe:
            safe['impactToken'] = '<redacted>'
        print(label,json.dumps(safe,separators=(',',':')),flush=True)

    def test_auth(self):
        before = self.snapshot()
        now = int(time.time())
        for route in (PREVIEW,RESET):
            for auth,status,code in [(None,401,'UNAUTHORIZED'),(bearer(key='invalid'),401,'UNAUTHORIZED'),
                                     (bearer(roles=['quest_admin'],iat=now-600,exp=now-120),401,'UNAUTHORIZED'),
                                     (bearer(),403,'FORBIDDEN'),(token(),401,'UNAUTHORIZED')]:
                error = self.send(route,{},status=status,auth=auth)
                self.assertEqual(error['errorCode'],code)
                if route == PREVIEW:
                    self.example(str(status),error)
        self.send('sp_QuestResetInternal',{},status=404)
        self.unchanged(before)

    def test_validation(self):
        before = self.snapshot()
        base = dict(questId=Q,scope='Self')
        cmd = command(self.preview())
        for route,body in [(PREVIEW,base),(RESET,cmd)]:
            for field in body:
                self.send(route,{k:v for k,v in body.items() if k!=field},status=400)
                for bad in [None,True,42,[],{}]:
                    self.send(route,dict(body,**{field:bad}),status=400)
            for field in ('moderator','characterName','targetCharacterName','pModerator','unknown'):
                self.send(route,dict(body,**{field:'Other'}),status=400)
            for bad in ('', ' ', Q+' ', ' '+Q, 'x'*256):
                self.send(route,dict(body,questId=bad),status=400)
            for scope in ('self','allCompleted','All','Self '):
                self.assertEqual(self.send(route,dict(body,scope=scope),status=400)['errorCode'],'RESET_SCOPE_INVALID')
            self.send(route,'{',status=400)
            self.send(route,'{"scope":"Self",'+json.dumps(body)[1:],status=400)
            self.assertEqual(self.send(route,dict(body,questId='Unknown'),status=404)['errorCode'],'QUEST_NOT_FOUND')
            self.assertEqual(self.send(route,body,' Mod',403)['errorCode'],'MODERATOR_REQUIRED')
        for bad in ('', '0'*63,'0'*65,'A'*64,'g'*64):
            self.assertEqual(self.send(RESET,dict(cmd,impactToken=bad),status=400)['errorCode'],'IMPACT_TOKEN_INVALID')
        for bad in ('', 'invalid',str(uuid.UUID(int=0)), 'AAAAAAAA-AAAA-AAAA-AAAA-AAAAAAAAAAAA'):
            self.assertEqual(self.send(RESET,dict(cmd,requestId=bad),status=400)['errorCode'],'INVALID_REQUEST')
        self.send(RESET,dict(cmd,confirmation=Q),status=400)
        bulk = command(self.all_preview())
        del bulk['confirmation']
        self.assertEqual(self.send(RESET,bulk,status=400)['errorCode'],'INVALID_REQUEST')
        self.send(RESET,dict(cmd,scope=ALL,confirmation=Q+' '),status=400)
        self.send(RESET,dict(cmd,scope=ALL,confirmation=Q.lower()),status=400)
        self.unchanged(before)

    def test_signals(self):
        before = self.snapshot()
        for q,scope,actor,impact,confirmation,code,status in [
            ('','Self','Mod','0'*64,'','INVALID_REQUEST',400),
            (Q,'self','Mod','0'*64,'','RESET_SCOPE_INVALID',400),
            (Q,'Self','Mod','z'*64,'','IMPACT_TOKEN_INVALID',400),
            (Q,ALL,'Mod','0'*64,'','RESET_CONFIRMATION_INVALID',400),
            (Q,'Self',' Mod','0'*64,'','MODERATOR_REQUIRED',403),
            ('Unknown','Self','Mod','0'*64,'','QUEST_NOT_FOUND',404),
            (Q,'Self','mod','0'*64,'','INVALID_REQUEST',400)]:
            rid = uid()
            self.sql(f"CALL sp_QuestAdminResetProgress('{q}','{scope}','{actor}','{impact}','{rid}','{confirmation}')",code)
            body = dict(questId=q,scope=scope,impactToken=impact,requestId=rid,confirmation=confirmation)
            error = self.send(RESET,body,actor,status)
            self.assertEqual(error['errorCode'],code)
            self.example(str(status),error)
        self.unchanged(before)

    def test_simultaneous(self):
        names,excluded,_ = self.cohort()
        body = command(self.all_preview())
        before = self.snapshot()
        gate = threading.Barrier(2,timeout=5)
        def run(_):
            gate.wait()
            return self.send(RESET,body)
        with ThreadPoolExecutor(2) as pool:
            first,repeat = sorted(pool.map(run,range(2)),key=lambda r:r['replayed'])
        self.assertEqual(repeat,dict(first,replayed=True))
        self.verify(before,names,'Mod',body,first,excluded)

    def test_lost(self):
        body = command(self.preview())
        before = self.snapshot()
        self.send(RESET,body,lose=True)
        for _ in range(50):
            if self.sql("SELECT COUNT(*) FROM QuestResetReceipts")=='1':
                break
            time.sleep(.05)
        else:
            self.fail('Reset did not commit after client disconnect')
        committed = self.snapshot()
        replay = self.send(RESET,body)
        self.assertTrue(replay['replayed'])
        self.unchanged(committed)
        self.verify(before,{'Mod'},'Mod',body,dict(replay,replayed=False))

    def test_pickup_waiting_reset(self):
        body = command(self.all_preview())
        # Block the receipt insert only. No gameplay row is locked by this fixture.
        rid = body['requestId']
        with ThreadPoolExecutor(2) as pool:
            lock = pool.submit(self.sql, f"START TRANSACTION; INSERT INTO QuestResetReceipts VALUES "
                              f"('{rid}',UNHEX(REPEAT('00',32)),'Mod','{Q}',0,'AllCompleted',0,0,0,0,NOW());"
                              "SELECT SLEEP(1.5); ROLLBACK")
            for _ in range(60):
                if int(self.sql("SELECT COUNT(*) FROM performance_schema.data_locks WHERE "
                                "OBJECT_NAME='QuestResetReceipts' AND LOCK_STATUS='GRANTED'")):
                    break
                time.sleep(.01)
            reset = pool.submit(self.send,RESET,body,'Mod',409)
            for _ in range(60):
                if int(self.sql("SELECT COUNT(*) FROM performance_schema.data_lock_waits")):
                    break
                time.sleep(.01)
            else:
                self.fail('Reset did not wait for receipt')
            new = self.game.start('Other')
            before = self.snapshot()
            lock.result()
            self.assertEqual(reset.result()['errorCode'],'IMPACT_CHANGED')
        self.unchanged(before)
        self.assertEqual(self.sql("SELECT Id FROM CharacterQuests WHERE CharacterName='Other' AND Status='Active'"),
                         new['attemptId'])

    def test_pickup_contended(self):
        body = command(self.all_preview())
        cmd = dict(self.game.command('Other'),characterName='Other',questId=Q,offeredVersion=2,
                   questGiver='Guide',zoneId='Camp')
        before = self.snapshot()
        def deadlocks():
            return int(self.sql("SELECT COUNT FROM information_schema.innodb_metrics WHERE NAME='lock_deadlocks'"))
        initial = deadlocks()
        # A separate fixture connection briefly holds the completed row. Queue Start first.
        def wait_for(count):
            for _ in range(60):
                if int(self.sql('SELECT COUNT(DISTINCT REQUESTING_THREAD_ID) FROM performance_schema.data_lock_waits'))>=count:
                    return
                time.sleep(.01)
            self.fail('Expected concurrent lock wait')
        with ThreadPoolExecutor(3) as pool:
            lock = pool.submit(self.sql, f"START TRANSACTION; SELECT Id FROM CharacterQuests WHERE "
                              f"CharacterName='Other' AND QuestId='{Q}' FOR UPDATE; SELECT SLEEP(1.5); COMMIT")
            for _ in range(40):
                if self.sql("SELECT COUNT(*) FROM performance_schema.data_locks WHERE OBJECT_NAME='CharacterQuests' "
                            "AND LOCK_TYPE='RECORD' AND LOCK_STATUS='GRANTED'")!='0':
                    break
                time.sleep(.01)
            pickup = pool.submit(request,self.game.port,'Start',cmd,token(),(200,503))
            wait_for(1)
            reset = pool.submit(self.send,RESET,body,'Mod',(200,409))
            wait_for(2)
            lock.result()
            started, result = json.loads(pickup.result()),reset.result()
        print('Contention deadlocks',deadlocks()-initial,'Start',started.get('errorCode','OK'),
              'Reset',result.get('errorCode','OK'),flush=True)
        if not started['success']:
            # InnoDB can abort Start before an attempt exists. Only the complete
            # reset may have committed. Verify the victim and retry its exact command.
            self.assertEqual(deadlocks()-initial,1)
            self.assertEqual(started['errorCode'],'RESULT_UNKNOWN')
            self.verify(before,{'Mod','Other','History','ThenLeft','Cooldown'},'Mod',body,result,1)
            committed = self.snapshot()
            retry = json.loads(request(self.game.port,'Start',cmd,token(),409))
            self.assertEqual(retry['errorCode'],'REVISION_CONFLICT')
            self.unchanged(committed)
            return
        new = started['attempt']
        self.assertEqual(result['errorCode'],'IMPACT_CHANGED')
        self.assertEqual(self.sql("SELECT Id,Status,QuestVersion FROM CharacterQuests WHERE CharacterName='Other'"),
                         new['attemptId']+'\tActive\t2')
        self.assertEqual(self.sql('SELECT COUNT(*) FROM CharacterQuestHistory'),
                         self.sql('SELECT COUNT(*) FROM baseline.CharacterQuestHistory'))
        self.assertEqual(self.sql('SELECT COUNT(*) FROM QuestResetReceipts UNION ALL SELECT COUNT(*) FROM QuestResetAudit'),'0\n0')

    def test_timeout(self):
        body = command(self.preview())
        before = self.snapshot()
        with ThreadPoolExecutor(1) as pool:
            lock = pool.submit(self.sql, f"START TRANSACTION; SELECT QuestId FROM Quests WHERE "
                              f"QuestId='{Q}' FOR UPDATE; SELECT SLEEP(4.5); COMMIT")
            for _ in range(60):
                if int(self.sql("SELECT COUNT(*) FROM performance_schema.data_locks WHERE "
                                "OBJECT_NAME='Quests' AND LOCK_TYPE='RECORD'")):
                    break
                time.sleep(.01)
            else:
                self.fail('Could not establish lock')
            t = time.perf_counter()
            error = self.send(RESET,body,status=503)
            self.assertEqual(error['errorCode'],'DATABASE_UNAVAILABLE')
            self.example('Timeout ms '+str(round((time.perf_counter()-t)*1000)),error)
            lock.result()
        retry = self.send(RESET,body)
        print('Timeout exact retry replayed',retry['replayed'],flush=True)
        self.verify(before,{'Mod'},'Mod',body,dict(retry,replayed=False))

    def test_pool(self):
        def connections():
            return list(map(int,self.sql("SELECT CURRENT_CONNECTIONS,TOTAL_CONNECTIONS FROM "
                            "performance_schema.users WHERE USER='qx_player'").split()))
        def burst():
            for _ in range(12):
                self.send(PREVIEW,dict(questId=Q,scope='Self'))
        burst()
        start = connections()
        burst()
        steady = connections()
        self.assertEqual(start,steady)
        for _ in range(4):
            self.send(PREVIEW,dict(questId='Unknown',scope='Self'),status=404)
        failed = connections()
        burst()
        recovered = connections()
        burst()
        self.assertEqual(recovered,connections())
        self.assertEqual(failed,steady)
        self.assertEqual(recovered,steady)
        print('Pool current,total',start,steady,failed,recovered,flush=True)

    def populate(self, count):
        self.sql(f"""SET SESSION cte_max_recursion_depth=110000;
            INSERT INTO CharacterQuestState(CharacterName,Revision,NextSequence)
            WITH RECURSIVE n(i) AS (SELECT 1 UNION ALL SELECT i+1 FROM n WHERE i<{count})
            SELECT CONCAT('Bulk',LPAD(i,5,'0')),4,5 FROM n;
            INSERT INTO CharacterQuests(CharacterName,QuestId,QuestVersion,Status,CompletedAt)
            SELECT CharacterName,'{Q}',2,'Completed',UTC_TIMESTAMP(6)
            FROM CharacterQuestState WHERE CharacterName LIKE 'Bulk%';
            INSERT INTO CharacterQuestSteps(CharacterQuestId,QuestStepId,RequiredAmount,CurrentAmount,
              ObjectiveStatus,CompletedAt,ActivationRevision)
            SELECT Id,22,3,3,'Completed',CompletedAt,3 FROM CharacterQuests WHERE CharacterName LIKE 'Bulk%';
            INSERT INTO CharacterQuestHistory(CharacterQuestId,CharacterName,QuestId,QuestVersion,Result,
              AcceptedAt,FinishedAt) SELECT Id,CharacterName,QuestId,QuestVersion,Status,AcceptedAt,CompletedAt
              FROM CharacterQuests WHERE CharacterName LIKE 'Bulk%';""")

    def timed(self, route, body, status=200):
        routine = PUBLIC[route==RESET]
        def metrics():
            row = self.sql("SELECT COUNT_STAR,SUM_TIMER_WAIT FROM performance_schema."
                           "events_statements_summary_by_program WHERE OBJECT_SCHEMA=DATABASE() "
                           f"AND OBJECT_NAME='{routine}'")
            return list(map(int,row.split())) if row else [0,0]
        calls,start = metrics()
        t = time.perf_counter()
        doc = self.send(route,body,status=status)
        elapsed = (time.perf_counter()-t)*1000
        total,end = metrics()
        self.assertEqual(total-calls,1)
        self.assertGreater(end,start)
        print(route,status,'SQL ms',round((end-start)/1e9,2),'HTTP ms',round(elapsed,2),flush=True)
        return doc

    def test_performance(self):
        self.populate(4998)
        names,excluded,hist = self.cohort()
        self.assertEqual((len(names),excluded,hist),(5003,1,5005))
        before = self.snapshot()
        p = self.timed(PREVIEW,dict(questId=Q,scope=ALL))
        self.assertEqual((p['eligibleCharacters'],p['historyRecords'],p['activeExcluded']),(5003,5005,1))
        self.unchanged(before)
        body = command(p)
        result = self.timed(RESET,body)
        self.verify(before,names,'Mod',body,result,excluded)

    def limit(self, count, history):
        before = self.snapshot()
        p = self.timed(PREVIEW,dict(questId=Q,scope=ALL))
        self.assertEqual((p['canReset'],p['reasonCode'],p['eligibleCharacters'],p['historyRecords']),
                         (False,'RESET_TOO_LARGE',count,history))
        self.unchanged(before)
        err = self.timed(RESET,command(p),409)
        self.assertEqual(err['errorCode'],'RESET_TOO_LARGE')
        self.unchanged(before)
        self.example('409',err)

    def test_limit_people(self):
        self.populate(9996)
        self.limit(10001,10003)

    def test_limit_rows(self):
        self.sql(f"""SET SESSION cte_max_recursion_depth=110000;
            INSERT INTO CharacterQuestHistory(CharacterQuestId,CharacterName,QuestId,QuestVersion,Result,
              AcceptedAt,FinishedAt)
            WITH RECURSIVE n(i) AS (SELECT 1 UNION ALL SELECT i+1 FROM n WHERE i<99991)
            SELECT 1000000+i,'Mod','{Q}',1,'Completed',NOW(),NOW() FROM n""")
        self.assertEqual(self.sql(f"SELECT COUNT(*) FROM CharacterQuestSteps s JOIN CharacterQuests c "
                                  f"ON c.Id=s.CharacterQuestId WHERE c.QuestId='{Q}' AND c.Status='Completed'"),'3')
        self.limit(5,99998)

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('binary')
    parser.add_argument('--mysqld', default=shutil.which('mysqld'))
    parser.add_argument('tests', nargs='*',help='Optional test names')
    parser.set_defaults(workers=2, queue=16)
    args = parser.parse_intermixed_args()
    with private84(args.mysqld) as sock:
        password = secrets.token_hex(24)
        sql = install(sock,password)
        with player_api(sock,args,password,SCHEMA) as (port,log):
            game = Game(port,sql)
            game.seed()
            ResetTests.game = game
            suite = (unittest.TestSuite(ResetTests(name) for name in args.tests) if args.tests else
                     unittest.defaultTestLoader.loadTestsFromTestCase(ResetTests))
            result = unittest.TextTestRunner(verbosity=2).run(suite)
            raw = os.pread(log.fileno(),log.tell(),0)
            if re.search(rb'[0-9a-f]{64}|impactToken|CALL sp_Quest',raw):
                raise AssertionError('Sensitive details in server logs')
            if not result.wasSuccessful():
                raise SystemExit(1)


if __name__ == '__main__':
    main()
