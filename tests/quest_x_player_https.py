"""One disposable Apache TLS vhost. No system configuration or external traffic."""
import http.client
import json
from pathlib import Path
import ssl
import subprocess
import tempfile
import time

from test_quest_x_admin import process

PREFIX = '/api/v001/daraapi'


def certificates(folder):
    def openssl(*args):
        subprocess.run(['openssl', *args], cwd=folder, check=True, stdout=subprocess.DEVNULL,
                       stderr=subprocess.PIPE)

    for name, issuer in [('root', None), ('intermediate', 'root'), ('server', 'intermediate')]:
        openssl('req', '-new', '-newkey', 'rsa:2048', '-nodes', '-subj', '/CN='+name,
                '-keyout', name+'.key', '-out', name+'.csr')
        extensions = ('basicConstraints=critical,CA:TRUE\nkeyUsage=critical,keyCertSign,cRLSign'
                      if name != 'server' else
                      'basicConstraints=critical,CA:FALSE\nsubjectAltName=IP:127.0.0.1\nextendedKeyUsage=serverAuth')
        (folder/'extensions').write_text(extensions+'\nsubjectKeyIdentifier=hash\n')
        signing = ['-CA',issuer+'.crt','-CAkey',issuer+'.key','-CAcreateserial'] if issuer else ['-signkey','root.key']
        openssl('x509','-req','-in',name+'.csr','-days','1','-extfile','extensions',
                *signing,'-out',name+'.crt')
    (folder/'chain.crt').write_bytes((folder/'server.crt').read_bytes()+(folder/'intermediate.crt').read_bytes())


def check_https(backend, auth, port):
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        certificates(folder)
        config = folder/'httpd.conf'
        modules = ['mpm_event','authz_core','ssl','proxy','proxy_http','headers']
        load = '\n'.join(f'LoadModule {m}_module /usr/lib/apache2/modules/mod_{m}.so' for m in modules)
        config.write_text(f"""
ServerRoot "{folder}"
ServerName 127.0.0.1
Listen 127.0.0.1:{port}
PidFile httpd.pid
ErrorLog error.log
{load}
DefaultRuntimeDir "{folder}"
DocumentRoot "{folder}"
<Directory />
    Require all denied
</Directory>
SSLEngine on
SSLCertificateFile chain.crt
SSLCertificateKeyFile server.key
RequestHeader set X-Forwarded-Proto https
ProxyRequests Off
ProxyPassMatch "^{PREFIX}(/api/QuestXPlayer/(?:Bootstrap|GetNPCAvailability|GetForQuestGiver|Start|Abandon|ApplyEvent))$" "http://127.0.0.1:{backend}$1"
""")
        trust = ssl.create_default_context(cafile=str(folder/'root.crt'))
        with process(['apache2','-f',str(config),'-DFOREGROUND'],cwd=tmp) as child:
            for _ in range(100):
                if child.poll() is not None:
                    raise RuntimeError((folder/'error.log').read_text())
                conn = http.client.HTTPSConnection('127.0.0.1',port,context=trust,timeout=5)
                try:
                    conn.connect()
                    conn.close()
                    break
                except ConnectionRefusedError:
                    time.sleep(.05)
            else:
                raise RuntimeError('HTTPS startup timeout')
            for route in ('Bootstrap','GetNPCAvailability','GetForQuestGiver','Start','Abandon','ApplyEvent'):
                body = dict(characterName='Bench000')
                if route=='GetNPCAvailability':
                    body['zoneId'] = 'Empty'
                for credential in (None, auth):
                    status = 401 if not credential else (200 if route in ('Bootstrap','GetNPCAvailability') else 400)
                    conn = http.client.HTTPSConnection('127.0.0.1',port,context=trust,timeout=5)
                    try:
                        headers = {'Content-Type':'application/json'}
                        if credential:
                            headers['Authorization'] = credential
                        conn.request('POST',PREFIX+'/api/QuestXPlayer/'+route,json.dumps(body),headers)
                        response = conn.getresponse()
                        assert response.status == status and not response.getheader('Location'), response.status
                        doc = json.loads(response.read())
                        if status==200 and route=='GetNPCAvailability':
                            assert doc['zoneId']=='Empty' and doc['questGivers']==[]
                        elif status==200:
                            assert doc['characterName']=='Bench000' and doc['revision']=='9007199254740994'
                        else:
                            assert doc['errorCode']==('UNAUTHORIZED' if status==401 else 'INVALID_REQUEST')
                    finally:
                        conn.close()
            print(f'HTTPS verified https://127.0.0.1:{port}{PREFIX} (temporary)', flush=True)
