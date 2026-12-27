"""Private MySQL HTTP test. Substitute a SELECT without installing a game routine."""
import http.client
import json
import os
import secrets
import select
import socket
import socketserver
import subprocess
import sys
import tempfile
import threading
import time

from test_quest_x_admin import SECRET, bearer, private_mysql, process

PATH = '/api/DaraAdmin/GetInventoryClass'
CALL = b'CALL sp_DaraAdminGetInventoryClass();'
TYPES = ('Unassigned', 'Common', 'MobRestricted', 'MobExclusive', 'QuestRestricted',
         'QuestExclusive', 'CraftRestricted', 'HarvestExclusive', 'HarvestRestricted', 'Pickup')
TYPE_SQL = f"ELT(1 + MOD(n, 10), {', '.join(repr(t) for t in TYPES)})"
LOCK_SQL = 'MOD(n DIV 10, 2)'
ACQUISITION = f', {TYPE_SQL} AcquisitionType, {LOCK_SQL} AcquisitionLocked'
CATALOG = rf"""
WITH RECURSIVE seq(n) AS (SELECT 1 UNION ALL SELECT n+1 FROM seq WHERE n<3800)
SELECT /*+ SET_VAR(cte_max_recursion_depth=4000) */
 CONCAT('WP_',n) ItemId, '雪🗡 "Iron"\\' ItemName, 'Weapon' Type,
 'Equipment.Slot.HandR' Slot, IF(n=1,NULL,0) ArmorLevel, IF(n=1,NULL,0) isClassRestricted,
 'Bordger' CharClass, '' Gender, IF(n=1,NULL,150) Value, 'Medium' Quality,
 IF(n=1,NULL,1) MaxStackSize, 'None' Stat1, 0 Stat1Value, 'Speed' Stat2, -1.25 Stat2Value,
 '' Stat3, 0 Stat3Value, '' Stat4, 0 Stat4Value, '' Stat5, 0.125 Stat5Value,
 '<tag>\n&' Description, IF(n=1,NULL,0) Lore, IF(n=1,NULL,1) ItemTemporary,
 IF(n=1,NULL,0) NoTrade{ACQUISITION} FROM seq ORDER BY n DESC
"""


class Fixture(socketserver.BaseRequestHandler):
    """Relay local MySQL packets, substituting only the expected COM_QUERY."""
    def handle(self):
        with socket.socket(socket.AF_UNIX) as db:
            db.connect(self.server.db)
            client = self.request
            while True:
                ready, _, _ = select.select([db, client], [], [])
                for source in ready:
                    header = source.recv(4, socket.MSG_WAITALL)
                    if not header:
                        return
                    packet = source.recv(int.from_bytes(header[:3], 'little'), socket.MSG_WAITALL)
                    if source is client and packet.startswith(b'\x03') and packet.endswith(CALL):
                        self.server.calls += 1
                        self.server.started.set()
                        assert self.server.resume.wait(3)
                        if self.server.query:
                            packet = packet[:-len(CALL)] + self.server.query.encode()
                            header = len(packet).to_bytes(3, 'little') + header[3:]
                    (db if source is client else client).sendall(header + packet)


def check(port, fixture, guid, logs):
    now = int(time.time())

    def token(**claims):
        return bearer(**dict(dict(iat=now, exp=now+60, roles=['dara_admin']), **claims))

    def request(status, auth=token(), path=PATH, proto='https', customer=guid, method='GET',
                reason=None, duplicate=False):
        offset = os.fstat(logs.fileno()).st_size
        headers = {'X-Forwarded-Proto': proto}
        if auth:
            headers['Authorization'] = auth
        if customer:
            headers['X-CustomerGUID'] = customer
        conn = http.client.HTTPConnection('127.0.0.1', port, timeout=8)
        before = fixture.calls
        if duplicate:
            headers['authorization'] = auth
        conn.request(method, path, headers=headers)
        response = conn.getresponse()
        data = json.loads(response.read())
        assert response.status == status, (response.status, status)
        assert response.getheader('Content-Type') == 'application/json'
        assert response.getheader('Cache-Control') == 'no-store'
        assert fixture.calls == before + (status in (200, 500))
        if status == 401:
            assert response.getheader('WWW-Authenticate') == 'Bearer'
            assert data == dict(success=False, errorCode='UNAUTHORIZED', message='A valid bearer token is required.')
        if reason:
            entries = os.pread(logs.fileno(), 16384, offset).decode()
            expected = f'DaraAdmin GetInventoryClass rejected status={status} reason={reason}'
            assert any(line.endswith(expected) for line in entries.splitlines()), reason
            if status == 403:
                if reason == 'HTTPS_REQUIRED':
                    assert data == dict(success=False, errorCode='HTTPS_REQUIRED', message='Use HTTPS.')
                else:
                    assert data == dict(success=False, errorCode='FORBIDDEN',
                                        message='Dara administrator access required.')
            assert all(value not in entries for value in (SECRET, guid, 'Nobody', 'eyJ', 'private-marker'))
            assert not auth or auth not in entries
        if status != 200:
            assert data['success'] is False
        if status == 500:
            assert data == dict(success=False, errorCode='DATABASE_ERROR', message='Could not read inventory.')
        return data

    request(401, None, reason='AUTH_HEADER_MISSING')
    request(401, duplicate=True, reason='AUTH_HEADER_DUPLICATE')
    request(401, 'Basic private-marker', reason='AUTH_HEADER_INVALID')
    request(401, 'Bearer malformed', reason='JWT_MALFORMED')
    for claims, reason in [
        (dict(key='invalid'), 'JWT_SIGNATURE_INVALID'),
        (dict(alg='HS512'), 'JWT_ALGORITHM_INVALID'),
        (dict(iss='private-marker'), 'JWT_ISSUER_INVALID'),
        (dict(aud='other'), 'JWT_AUDIENCE_INVALID'),
        (dict(iat=now-301, exp=now-1), 'JWT_EXPIRED'),
        (dict(iat=now+35, exp=now+95), 'JWT_IAT_IN_FUTURE'),
        (dict(nbf=now+30), 'JWT_NOT_YET_VALID'),
        (dict(nbf='invalid'), 'JWT_NBF_INVALID'),
        (dict(exp=now+301), 'JWT_LIFETIME_INVALID'),
        (dict(exp=now), 'JWT_LIFETIME_INVALID'),
        (dict(exp=now-1), 'JWT_LIFETIME_INVALID'),
        (dict(iat=float(now)), 'JWT_IAT_INVALID'),
        (dict(exp=str(now+60)), 'JWT_EXP_INVALID'),
        (dict(characterName=' \t　'), 'JWT_CHARACTER_INVALID'),
        (dict(roles='dara_admin'), 'JWT_ROLES_INVALID'),
        (dict(roles=['dara_admin', 1]), 'JWT_ROLES_INVALID'),
    ]:
        request(401, token(**claims), reason=reason)
    for role in ['moderator', 'quest_admin', 'player', 'Dara_Admin', 'dara_admin ']:
        request(403, token(roles=[role]), reason='DARA_ADMIN_ROLE_MISSING')
    request(403, bearer(iat=now, exp=now+60))
    request(403, path='/api/QuestXAdmin/GetQuestTree')
    request(403, proto='http', reason='HTTPS_REQUIRED')
    request(403, customer=None, reason='CUSTOMER_GUID_MISSING')
    request(403, customer='private-marker', reason='CUSTOMER_GUID_INVALID')
    request(405, method='POST')
    request(400, path=PATH+'?roles=dara_admin&characterName=Override')
    request(403, token(roles=['player']), PATH+'?roles=dara_admin')
    fixture.query = CATALOG
    # Accept a clock 30 seconds ahead without changing the signed lifetime.
    issued = int(time.time()) + 30
    data = request(200, token(iat=issued, exp=issued+300))
    assert type(data['schemaVersion']) is int and data['schemaVersion'] == 2
    assert data['count'] == len(data['items']) == 3800
    expected = dict(itemName='雪🗡 "Iron"\\', type='Weapon', slot='Equipment.Slot.HandR', armorLevel=0,
                    isClassRestricted=False, charClass='Bordger', gender='', value=150, quality='Medium',
                    maxStackSize=1, stat1='None', stat1Value=0, stat2='Speed', stat2Value=-1.25,
                    stat3='', stat3Value=0, stat4='', stat4Value=0, stat5='', stat5Value=.125,
                    description='<tag>\n&', lore=False, temporary=True, noTrade=False)
    for n, item in zip(range(3800, 0, -1), data['items']):
        expected['itemId'] = 'WP_' + str(n)
        expected['acquisitionType'] = TYPES[n % 10]
        expected['acquisitionLocked'] = bool((n // 10) % 2)
        assert item['acquisitionLocked'] is expected['acquisitionLocked']
        if n == 1:
            for field in ('armorLevel','isClassRestricted','value','maxStackSize','lore','temporary','noTrade'):
                expected[field] = None
        assert item == expected
        for key, value in item.items():
            if key.endswith('Value'):
                assert type(value) in (float, int)
            else:
                assert type(value) is type(expected[key])
    fixture.query = CATALOG + ' LIMIT 0'
    assert request(200) == dict(schemaVersion=2, count=0, items=[])
    # Keep a one-second token from expiring between signing and verification.
    issued = int(time.time()) + 5
    for lifetime in (1, 60, 299, 300):
        request(200, token(iat=issued, exp=issued+lifetime))
    # Hold the only worker, disconnect a queued caller, then verify no second CALL.
    fixture.started.clear()
    fixture.resume.clear()
    headers = {'Authorization': token(), 'X-Forwarded-Proto': 'https', 'X-CustomerGUID': guid}
    initial = fixture.calls
    active = http.client.HTTPConnection('127.0.0.1', port, timeout=5)
    active.request('GET', PATH, headers=headers)
    assert fixture.started.wait(2)
    queued = http.client.HTTPConnection('127.0.0.1', port, timeout=5)
    queued.request('GET', PATH, headers=headers)
    queued.close()
    request(401, None)
    fixture.resume.set()
    assert active.getresponse().status == 200
    request(200)
    assert fixture.calls == initial + 2

    # Reject the old shape, missing columns and invalid final rows without partial success.
    small = CATALOG.replace('n<3800', 'n<2')
    for missing in (ACQUISITION, f', {TYPE_SQL} AcquisitionType', f', {LOCK_SQL} AcquisitionLocked'):
        fixture.query = small.replace(missing, '')
        request(500)
    for invalid in ('NULL', "''", "'Unknown'", "'common'", "'Common '"):
        fixture.query = small.replace(TYPE_SQL, f"IF(n=1,{invalid},'Common')")
        request(500)
    for invalid in ('NULL', '2', '-1', "'true'", "''"):
        fixture.query = small.replace(LOCK_SQL, f"IF(n=1,{invalid},0)")
        request(500)

    for fixture.query in [CATALOG.replace('NoTrade', 'Image'), CATALOG.replace('0 Stat1Value', "IF(n=1,'NaN','0') Stat1Value"),
                          CATALOG.replace("'' Gender", "NULL Gender"), None]:
        request(500)


def run(sock):
    password = secrets.token_hex(24)
    subprocess.run(['mysql', '--no-defaults', '-uroot', '-S', str(sock)], check=True, text=True,
                   input=f"""CREATE DATABASE dara;
                   CREATE DATABASE IF NOT EXISTS Dara;
                   CREATE USER 'inventory_test'@'localhost' IDENTIFIED BY '{password}';
                   GRANT EXECUTE ON dara.* TO 'inventory_test'@'localhost';
                   GRANT EXECUTE ON Dara.* TO 'inventory_test'@'localhost';""")
    with socket.socket() as listener:
        listener.bind(('127.0.0.1', 0))
        port = listener.getsockname()[1]
    guid = secrets.token_hex(16)
    with socketserver.UnixStreamServer(str(sock)+'.fixture', Fixture) as fixture:
        fixture.db, fixture.calls, fixture.query = str(sock), 0, None
        fixture.started, fixture.resume = threading.Event(), threading.Event()
        fixture.resume.set()
        threading.Thread(target=fixture.serve_forever, daemon=True).start()
        env = dict(os.environ, DARA_DB_URI='unix://' + fixture.server_address,
                   DARA_DB_USER='inventory_test', DARA_DB_PASSWORD=password, DARA_DB_WORKERS='1',
                   DARA_API_JWT_SECRET=SECRET, DARA_API_PORT=str(port), DARA_CUSTOMER_GUID=guid)
        for schema in ('dara', 'Dara'):
            with tempfile.TemporaryFile() as logs, process(
                    [sys.argv[1]], env=dict(env, DARA_DB_NAME=schema), stderr=logs):
                for _ in range(100):
                    try:
                        with socket.create_connection(('127.0.0.1', port)):
                            break
                    except OSError:
                        time.sleep(.05)
                check(port, fixture, guid, logs)
        fixture.shutdown()


if __name__ == '__main__':
    private_mysql(run)
