"""HTTP contract tests. Mock only the two CALLs on a private MySQL Unix socket."""
import http.client
import json
import os
import secrets
import select
import socket
import socketserver
import subprocess
import sys
import threading
import time

from test_quest_x_admin import PREFIX, SECRET, bearer, private_mysql, process

PREVIEW = 'PreviewQuestReset'
RESET = 'ResetQuestProgress'
CALLS = {
    b'CALL sp_QuestAdminPreviewReset(@qx_id,@qx_scope,@qx_moderator)': PREVIEW,
    b'CALL sp_QuestAdminResetProgress(@qx_id,@qx_scope,@qx_moderator,@qx_token,@qx_request,@qx_confirmation)': RESET,
}
TOKEN = '0123456789abcdef' * 4
UUID = '01234567-89ab-cdef-0123-456789abcdef'
ADMIN = bearer(roles=['quest_admin'], characterName="O'Brien")


class MockCalls(socketserver.BaseRequestHandler):
    """Relay real prepared bindings. Substitute scripted SELECTs and SIGNALs for COM_QUERY CALLs."""
    def handle(self):
        client = self.request
        with socket.socket(socket.AF_UNIX) as db:
            db.connect(str(self.server.mysql))
            while True:
                ready, _, _ = select.select([db, client], [], [])
                if db in ready:
                    data = db.recv(65536)
                    if not data:
                        return
                    client.sendall(data)
                if client in ready:
                    header = client.recv(4, socket.MSG_WAITALL)
                    if len(header) != 4:
                        return
                    size = int.from_bytes(header[:3], 'little')
                    data = client.recv(size, socket.MSG_WAITALL)
                    if len(data) != size:
                        return
                    # Newer connectors prepend an empty query attribute list.
                    offset = 3 if data.startswith(b'\x03\x00\x01') else 1
                    if data[:1] == b'\x03' and data[offset:] in CALLS:
                        self.server.calls.append(CALLS[data[offset:]])
                        data = data[:offset] + self.server.reply.encode()
                        header = len(data).to_bytes(3, 'little') + header[3:]
                    db.sendall(header + data)


def check(port, mock):
    def send(route, body, status=200, reply=None, auth=ADMIN, media='application/json'):
        mock.calls.clear()
        mock.reply = reply or "SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='unexpected CALL'"
        headers = {'Content-Type': media, 'X-Moderator': 'Forged'}
        if auth:
            headers['Authorization'] = auth
        conn = http.client.HTTPConnection('127.0.0.1', port, timeout=6)
        payload = json.dumps(body) if isinstance(body, dict) else body
        conn.request('POST' if payload is not None else 'GET', PREFIX + route, payload, headers)
        res = conn.getresponse()
        data = json.loads(res.read())
        assert res.status == status, (route, res.status, data)
        assert res.getheader('Cache-Control') == 'no-store'
        assert mock.calls == ([route] if reply else [])
        if status != 200:
            assert set(data) == {'success', 'errorCode', 'message'} and data['success'] is False
            if status == 500:
                assert data == dict(success=False, errorCode='INTERNAL_ERROR', message='Could not complete the request.')
            return data['errorCode']
        for key, value in data.items():
            if key in ('canReset', 'canAbandon', 'moderatorReset', 'replayed'):
                assert type(value) is bool
            elif key not in ('questId', 'scope', 'currentStatus', 'reasonCode', 'impactToken', 'requestId'):
                assert type(value) is int
        return data

    base = dict(questId='MS_Litter', scope='Self')
    command = dict(base, impactToken=TOKEN, requestId=UUID, confirmation='')
    for route, body in [(PREVIEW, base), (RESET, command)]:
        for auth in (None, bearer(key='invalid', roles=['quest_admin']), bearer(characterName='', roles=['quest_admin'])):
            assert send(route, body, 401, auth=auth) == 'UNAUTHORIZED'
        assert send(route, body, 403, auth=bearer()) == 'FORBIDDEN'
        send(route, None, 405)
        send(route, body, 415, media='text/plain')
        send(route + '?characterName=Other', body, 400)
        for key in body:
            send(route, {k: v for k, v in body.items() if k != key}, 400)
            for value in (None, 42, False, [], {}):
                send(route, dict(body, **{key: value}), 400)
        for key in ('moderator', 'characterName', 'targetCharacter', 'unknown'):
            send(route, dict(body, **{key: 'Other'}), 400)
        for bad in ('', ' ', ' x', 'x\u2003', 'x\0y', 'x' * 256, 'x\ud800', '\udc01'):
            send(route, dict(body, questId=bad), 400)
        for bad in ('self', 'All', 'AllCompleted '):
            assert send(route, dict(body, scope=bad), 400) == 'RESET_SCOPE_INVALID'
        send(route, '{"scope":"Self",' + json.dumps(body)[1:], 400)
        send(route, json.dumps(body).replace('questId', 'questId\\u0000x'), 400)
        send(route, json.dumps(body).replace('MS_Litter', 'MS\nLitter'), 400)
        send(route, '{', 400)
    for bad in (TOKEN.upper(), TOKEN[:-1], TOKEN+'a', 'g'*64):
        assert send(RESET, dict(command, impactToken=bad), 400) == 'IMPACT_TOKEN_INVALID'
    for bad in (UUID.upper(), UUID.replace('-', ''), '00000000-0000-0000-0000-000000000000'):
        assert send(RESET, dict(command, requestId=bad), 400) == 'INVALID_REQUEST'
    for scope, bad in [('Self', 'MS_Litter'), ('AllCompleted', ''), ('AllCompleted', 'ms_litter')]:
        assert send(RESET, dict(command, scope=scope, confirmation=bad), 400) == 'RESET_CONFIRMATION_INVALID'

    common = "SELECT @qx_id QuestId,8 QuestVersion,@qx_scope Scope,"
    actor = " WHERE BINARY @qx_moderator='O''Brien'"
    for scope, state, abandon, eligible, excluded, records, reason in [
        ('Self', 'Completed', 0, 1, 0, 3, 'OK'),
        ('Self', 'HistoryOnly', 0, 1, 0, 2, 'OK'),
        ('Self', 'Active', 1, 0, 1, 0, 'ACTIVE_ATTEMPT'),
        ('Self', 'Active', 0, 0, 1, 0, 'ACTIVE_ATTEMPT'),
        ('Self', 'None', 0, 0, 0, 0, 'NOTHING_TO_RESET'),
        ('AllCompleted', 'AllCompleted', 0, 3, 2, 9, 'OK'),
        ('AllCompleted', 'AllCompleted', 0, 5000000000, 2, 6000000000, 'RESET_TOO_LARGE'),
    ]:
        body = dict(base, scope=scope)
        preview = common + f"""'{state}' CurrentStatus,{abandon} CanAbandon,{eligible} EligibleCharacters,
            {excluded} ActiveExcluded,{records} HistoryRecords,2 DependentQuests,{int(reason=='OK')} CanReset,
            '{reason}' ReasonCode,'{TOKEN}' ImpactToken""" + actor
        assert send(PREVIEW, body, reply=preview) == dict(body, questVersion=8, currentStatus=state,
            canAbandon=bool(abandon), eligibleCharacters=eligible, activeExcluded=excluded, historyRecords=records,
            dependentQuests=2, canReset=reason=='OK', reasonCode=reason, impactToken=TOKEN)
    long_id = "Q' " + '🌕' * 252
    assert send(PREVIEW, dict(base, questId=long_id, scope='AllCompleted'), reply=preview)['questId'] == long_id
    for scope, confirmation, count, excluded, affected in [
        ('Self', '', 1, 0, 1), ('AllCompleted', 'MS_Litter', 3, 2, 1), ('AllCompleted', 'MS_Litter', 3, 2, 0)
    ]:
        body = dict(command, scope=scope, confirmation=confirmation)
        for replayed in (0, 1):
            result = common + f"""@qx_request RequestId,{count} ResetCharacters,{excluded} ActiveExcluded,
                3 HistoryRecords,{affected} ModeratorReset,{replayed} Replayed""" + actor + f"""
                AND BINARY @qx_token='{TOKEN}' AND BINARY @qx_confirmation='{confirmation}'"""
            assert send(RESET, body, reply=result) == dict(base, scope=scope, questVersion=8, requestId=UUID,
                resetCharacters=count, activeExcluded=excluded, historyRecords=3,
                moderatorReset=bool(affected), replayed=bool(replayed))
    for status, codes in [(400, 'INVALID_REQUEST RESET_SCOPE_INVALID IMPACT_TOKEN_INVALID RESET_CONFIRMATION_INVALID'),
                          (403, 'MODERATOR_REQUIRED'), (404, 'QUEST_NOT_FOUND'),
                          (409, 'ACTIVE_ATTEMPT NOTHING_TO_RESET RESET_TOO_LARGE IMPACT_CHANGED REQUEST_ID_CONFLICT')]:
        for code in codes.split():
            body = dict(command, questId='Different') if code == 'REQUEST_ID_CONFLICT' else command
            assert send(RESET, body, status, f"SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='{code}'") == code
    all_preview = dict(base, scope='AllCompleted')
    all_reset = dict(command, scope='AllCompleted', confirmation='MS_Litter')
    for route, body, sql in [(PREVIEW, all_preview, preview), (RESET, all_reset, result)]:
        for bad in ['SET @unused=0', 'SELECT 1', sql + ' AND 0', sql + ' UNION ALL ' + sql,
                    sql.replace('8 QuestVersion', 'NULL QuestVersion'), sql.replace('2 ActiveExcluded', '-1 ActiveExcluded'),
                    "SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='private details'"]:
            send(route, body, 500, bad)
    send(PREVIEW, all_preview, 500, preview.replace(TOKEN, 'bad'))
    send(RESET, all_reset, 500, result.replace('1 Replayed', '2 Replayed'))


def run(sock):
    password = secrets.token_hex(24)
    subprocess.run(['mysql', '--no-defaults', '-uroot', '-S', str(sock)], check=True, text=True,
                   input=f"""CREATE DATABASE test_reset;
                   CREATE USER 'reset_http'@'localhost' IDENTIFIED BY '{password}';
                   GRANT EXECUTE ON test_reset.* TO 'reset_http'@'localhost';""")
    with socket.socket() as listener:
        listener.bind(('127.0.0.1', 0))
        port = listener.getsockname()[1]
    path = str(sock.parent / 'mock.sock')
    env = dict(os.environ, DARA_DB_URI='unix://' + path, DARA_DB_NAME='test_reset', DARA_DB_USER='reset_http',
               DARA_DB_PASSWORD=password, DARA_DB_WORKERS='1', DARA_API_JWT_SECRET=SECRET, DARA_API_PORT=str(port))
    with socketserver.ThreadingUnixStreamServer(path, MockCalls) as mock:
        mock.mysql, mock.calls = sock, []
        threading.Thread(target=mock.serve_forever, daemon=True).start()
        try:
            with process([sys.argv[1]], env=env) as server:
                for _ in range(100):
                    if server.poll() is not None:
                        raise RuntimeError('API exited')
                    try:
                        with socket.create_connection(('127.0.0.1', port)):
                            break
                    except OSError:
                        time.sleep(.05)
                check(port, mock)
        finally:
            mock.shutdown()


if __name__ == '__main__':
    private_mysql(run)
