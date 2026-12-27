"""HTTP contract tests on a disposable MySQL socket with synthetic procedures."""
import http.client
import json
import os
import secrets
import socket
import subprocess
import sys
import tempfile
import time
from urllib.parse import quote

from test_dara_admin import TYPES
from test_quest_x_admin import SECRET, bearer, private_mysql, process

GET = 'GetItemAcquisition'
ITEM = 'Exarch050401'
READ = GET + '?itemId=' + ITEM
UPDATE = 'UpdateItemAcquisition'
RESET = 'ResetItemAcquisition'
ACTOR = "Me'Robot 雪"
STAMP = '2026-12-27T10:00:00.000000Z'

# Stand-ins only. The Linux checkout does not install the production routines.
FIXTURE = """
CREATE DATABASE acquisition;
USE acquisition;
CREATE TABLE Policy (kind VARCHAR(32), locked BOOLEAN);
INSERT INTO Policy VALUES ('CraftRestricted',0);
CREATE TABLE Changes (id INT AUTO_INCREMENT PRIMARY KEY, PreviousType VARCHAR(32), NewType VARCHAR(32),
    PreviousLocked BOOLEAN, NewLocked BOOLEAN, ChangedBy VARCHAR(255), ChangeReason VARCHAR(512));
CREATE TABLE Attempts (item VARCHAR(255));
DELIMITER //
CREATE PROCEDURE sp_DaraAdminGetItemAcquisition(IN pItem VARCHAR(255))
SQL SECURITY DEFINER
BEGIN
    IF pItem='Missing' THEN SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='ITEM_NOT_FOUND'; END IF;
    IF pItem='Broken' THEN SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='private-marker'; END IF;
    SELECT pItem ItemId, kind AcquisitionType, locked AcquisitionLocked,
        'CraftRestricted' AutomaticType, locked RefreshRequired FROM Policy;
    SELECT 'Recipe' SourceKind, 123 SourceKey, '' Detail, 0 InPool WHERE pItem='Exarch050401'
        UNION ALL SELECT 'Mob', 456, '雪', 1 WHERE pItem='Exarch050401';
    SELECT 'QuestRestricted' AcquisitionType, 'Recipe' SourceKind, 123 SourceKey WHERE pItem='Exarch050401';
    IF pItem <> 'Short' THEN
        SELECT PreviousType, NewType, PreviousLocked, NewLocked, ChangedBy,
            '2026-12-27T10:00:00.000000Z' ChangedAt, ChangeReason FROM Changes ORDER BY id DESC;
    END IF;
    IF pItem='Extra' THEN SELECT 'private-marker'; END IF;
END //
CREATE PROCEDURE sp_DaraAdminSetItemAcquisition(IN pItem VARCHAR(255), IN expected VARCHAR(32),
    IN expectLock BOOLEAN, IN target VARCHAR(32), IN resetFlag BOOLEAN, IN actor VARCHAR(255),
    IN reason VARCHAR(512))
SQL SECURITY DEFINER
BEGIN
    INSERT INTO Attempts VALUES (pItem);
    IF pItem IN ('INVALID_ACQUISITION_TYPE','INVALID_ACQUISITION_REQUEST','ACQUISITION_CONFLICT',
                 'CATALOG_BUSY','ITEM_NOT_FOUND','private-marker') THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT=pItem;
    END IF;
    IF (resetFlag AND target <> 'CraftRestricted') OR
        NOT EXISTS(SELECT 1 FROM Policy WHERE kind=expected AND locked=expectLock) THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='ACQUISITION_STALE';
    END IF;
    INSERT INTO Changes (PreviousType,NewType,PreviousLocked,NewLocked,ChangedBy,ChangeReason)
        SELECT kind,target,locked,NOT resetFlag,actor,reason FROM Policy;
    UPDATE Policy SET kind=target,locked=NOT resetFlag;
    CALL sp_DaraAdminGetItemAcquisition(pItem);
END //
DELIMITER ;
"""


def run(sock):
    mysql = ['mysql', '--no-defaults', '-uroot', '-S', str(sock), '-BN']
    password, guid = secrets.token_hex(24), secrets.token_hex(16)
    subprocess.run(mysql, text=True, check=True, input=FIXTURE + f"""
        CREATE USER 'phase5'@'localhost' IDENTIFIED BY '{password}';
        GRANT EXECUTE ON PROCEDURE acquisition.sp_DaraAdminGetItemAcquisition TO 'phase5'@'localhost';
        GRANT EXECUTE ON PROCEDURE acquisition.sp_DaraAdminSetItemAcquisition TO 'phase5'@'localhost';
    """)
    with socket.socket() as listener:
        listener.bind(('127.0.0.1', 0))
        port = listener.getsockname()[1]
    auth = bearer(characterName=ACTOR, roles=['dara_admin'])

    def request(path, status=200, body=None, token=auth, customer=guid, proto='https',
                media='application/json', code=None):
        headers = {'Content-Type': media, 'X-Forwarded-Proto': proto, 'X-CustomerGUID': customer}
        if token:
            headers['Authorization'] = token
        if isinstance(body, dict):
            body = json.dumps(body)
        with_conn = http.client.HTTPConnection('127.0.0.1', port, timeout=6)
        try:
            with_conn.request('GET' if body is None else 'POST', '/api/DaraAdmin/' + path, body, headers)
            reply = with_conn.getresponse()
            data = json.loads(reply.read())
            assert reply.status == status, (path, status, reply.status, data)
            assert reply.getheader('Cache-Control') == 'no-store'
            if status == 401:
                assert reply.getheader('WWW-Authenticate') == 'Bearer'
            if status == 405:
                assert reply.getheader('Allow') == ('GET' if path == READ else 'POST')
            if status != 200:
                assert set(data) == {'success','errorCode','message'} and data['success'] is False
                assert data['message'] and 'private-marker' not in str(data)
                if code:
                    assert data['errorCode'] == code, data
            return data
        finally:
            with_conn.close()

    change = dict(itemId=ITEM, acquisitionType='QuestRestricted', expectedAcquisitionType='CraftRestricted',
                  expectedAcquisitionLocked=False, changeReason="Armor's quest 雪")
    for offline in (False, True):
        env = dict(os.environ, DARA_DB_URI='unix://' + str(sock) + ('.absent' if offline else ''),
                   DARA_DB_NAME='acquisition', DARA_DB_USER='phase5', DARA_DB_PASSWORD=password,
                   DARA_DB_WORKERS='1', DARA_API_JWT_SECRET=SECRET, DARA_API_PORT=str(port), DARA_CUSTOMER_GUID=guid)
        with tempfile.TemporaryFile() as logs, process([sys.argv[1]], env=env, stderr=logs):
            for _ in range(100):
                try:
                    with socket.create_connection(('127.0.0.1', port)):
                        break
                except OSError:
                    time.sleep(.05)
            if offline:
                request(READ, 503, code='DATABASE_UNAVAILABLE')
                request(UPDATE, 503, change, code='DATABASE_UNAVAILABLE')
            else:
                check(request, change)
                attempts = subprocess.check_output(mysql + ['-e',
                    "SELECT COUNT(*) FROM acquisition.Attempts WHERE item='private-marker'"], text=True)
                assert attempts.strip() == '1'
            logs.seek(0)
            output = logs.read().decode()
            assert all(value not in output for value in (auth, guid, SECRET, password, 'private-marker'))


def check(request, change):
    for path, body in [(READ, None), (UPDATE, change), (RESET, change)]:
        request(path, 401, body, token=None)
        request(path, 401, body, token=bearer(key='wrong', roles=['dara_admin']))
        request(path, 403, body, token=bearer(roles=['quest_admin']))
        request(path, 403, body, customer='wrong')
        request(path, 403, body, proto='http')
        request(path, 405, {} if body is None else None)

    for query in ['', '?itemId=', '?itemId=%20', '?itemId=%FF', '?itemId=%00', '?itemId=%XX',
                  '?itemId=A&itemId=B', '?itemId=A&extra=B', '?itemId='+'x'*256]:
        request(GET + query, 400)
    for path in (UPDATE, RESET):
        request(path, 415, change, media='text/plain')
        request(path+'?actor=Fake', 400, change)
        for bad in ['{', '[]', {}, json.dumps(change)[:-1]+',"itemId":"forged"}',
                    {k:v for k,v in change.items() if k != 'changeReason'}]:
            request(path, 400, bad)
        for key, value in [('itemId',' '), ('itemId','雪'*256), ('changeReason','雪'*513),
                           ('changeReason',None), ('expectedAcquisitionLocked',1), ('expectedAcquisitionLocked','true'),
                           ('actor','Fake'), ('characterName','Fake'), ('changedBy','Fake'), ('pActor','Fake')]:
            request(path, 400, dict(change, **{key:value}), code='INVALID_ACQUISITION_REQUEST')
        for key in ('expectedAcquisitionType','acquisitionType'):
            request(path, 400, dict(change, **{key:'common'}), code='INVALID_ACQUISITION_TYPE')

    for item in [" MiXeD 雪 +&'?", '雪'*255]:
        assert request(GET+'?itemId='+quote(item, safe='')) == dict(itemId=item, acquisitionType='CraftRestricted',
            automaticType='CraftRestricted', acquisitionLocked=False, refreshRequired=False,
            sources=[], conflicts=[], history=[])
    for item in ['Broken', 'Short', 'Extra']:
        request(GET+'?itemId='+item, 500, code='DATABASE_ERROR')
    request(GET+'?itemId=Missing', 404, code='ITEM_NOT_FOUND')
    for code, status in [('ITEM_NOT_FOUND',404), ('INVALID_ACQUISITION_REQUEST',400),
                         ('INVALID_ACQUISITION_TYPE',400), ('ACQUISITION_CONFLICT',422),
                         ('CATALOG_BUSY',503), ('private-marker',500)]:
        request(UPDATE, status, dict(change, itemId=code), code='DATABASE_ERROR' if status == 500 else code)

    expected = dict(itemId=ITEM, acquisitionType='CraftRestricted', automaticType='CraftRestricted',
        acquisitionLocked=False, refreshRequired=False, history=[],
        sources=[dict(sourceKind='Recipe', sourceKey='123', detail='', inPool=False),
                 dict(sourceKind='Mob', sourceKey='456', detail='雪', inPool=True)],
        conflicts=[dict(acquisitionType='QuestRestricted', sourceKind='Recipe', sourceKey='123')])
    assert request(READ) == expected
    for stale in (dict(expectedAcquisitionType='Common'), dict(expectedAcquisitionLocked=True)):
        request(UPDATE, 409, dict(change, **stale), code='ACQUISITION_STALE')
    reset = dict(change, acquisitionType='CraftRestricted', expectedAcquisitionType='QuestRestricted',
                 expectedAcquisitionLocked=True, changeReason='Restore')
    for path, body in [(UPDATE, change), (RESET, reset)]:
        if path == RESET:
            request(RESET, 409, dict(reset, acquisitionType='Common'), code='ACQUISITION_STALE')
        locked = path == UPDATE
        expected.update(acquisitionType=body['acquisitionType'], acquisitionLocked=locked, refreshRequired=locked)
        expected['history'].insert(0, dict(previousType=body['expectedAcquisitionType'], newType=body['acquisitionType'],
            previousLocked=not locked, newLocked=locked, changedBy=ACTOR, changedAt=STAMP, changeReason=body['changeReason']))
        data = request(path, body=body)
        assert data == expected and request(READ) == expected
        assert data['acquisitionLocked'] is locked and data['refreshRequired'] is locked
        assert data['sources'][0]['inPool'] is False and data['sources'][1]['inPool'] is True
        assert data['history'][0]['previousLocked'] is not locked and data['history'][0]['newLocked'] is locked
    for kind in TYPES:
        data = request(UPDATE, body=dict(change, acquisitionType=kind, expectedAcquisitionType=data['acquisitionType'],
                                         expectedAcquisitionLocked=data['acquisitionLocked'], changeReason='雪'*512))
        assert data['acquisitionType'] == kind and data['history'][0]['changeReason'] == '雪'*512


if __name__ == '__main__':
    private_mysql(run)
