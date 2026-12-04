# SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
import base64
import datetime as dt
import hashlib
import http.server
import os
from pathlib import Path
import ssl
import subprocess
import sys
import tempfile
import threading
import uuid


def main():
    if len(sys.argv) != 2:
        raise SystemExit('Usage: run_schannel_tls_test.py <test executable>')
    exe = Path(sys.argv[1]).resolve(strict=True)
    identity = subprocess.check_output(['whoami.exe'], text=True).strip()
    if identity.rsplit('\\', 1)[-1].casefold() != 'gamehubpoc':
        raise SystemExit('Run exclusively under the GameHubPOC Windows account.')
    print('Windows account:', identity, flush=True)
    with tempfile.TemporaryDirectory(prefix='gamehub-schannel-') as tmp:
        run(exe, Path(tmp))


def run(exe, root):
    uid = uuid.uuid4().hex[:12]
    servers = []
    threads = []
    root_hash = None
    imported = False

    def openssl(*args):
        p = subprocess.run(['openssl', *args], cwd=root, capture_output=True, text=True)
        if p.returncode:
            raise RuntimeError('OpenSSL failed: ' + p.stderr)

    class CRLHandler(http.server.BaseHTTPRequestHandler):
        def log_message(self, *args):
            pass
        def do_GET(self):
            # Never serve private keys or other fixture files.
            if self.path not in ('/root.crl', '/issuer.crl', '/foreign.crl', '/foreign-issuer.crl'):
                self.send_error(404)
                return
            path = root / self.path[1:]
            if not path.is_file():
                self.send_error(404)
                return
            data = path.read_bytes()
            self.send_response(200)
            self.send_header('Content-Type', 'application/pkix-crl')
            self.send_header('Content-Length', str(len(data)))
            self.end_headers()
            self.wfile.write(data)

    class WSHandler(http.server.BaseHTTPRequestHandler):
        protocol_version = 'HTTP/1.1'
        def log_message(self, *args):
            pass
        def do_GET(self):
            self.server.received.append((self.path, self.headers.get('Authorization') == 'Bearer FAKE_SCHANNEL_TEST_TOKEN'))
            key = self.headers.get('Sec-WebSocket-Key')
            if not key or self.headers.get('Upgrade', '').lower() != 'websocket':
                self.send_error(400)
                return
            accept = base64.b64encode(hashlib.sha1((key + '258EAFA5-E914-47DA-95CA-C5AB0DC85B11').encode('ascii')).digest()).decode('ascii')
            self.send_response(101)
            self.send_header('Upgrade', 'websocket')
            self.send_header('Connection', 'Upgrade')
            self.send_header('Sec-WebSocket-Accept', accept)
            self.end_headers()
            self.wfile.flush()
            self.connection.settimeout(35)
            self.close_connection = True
            try:
                self.connection.recv(1)
            except OSError:
                pass

    def start(server):
        servers.append(server)
        t = threading.Thread(target=server.serve_forever, daemon=True)
        threads.append(t)
        t.start()
        return server

    try:
        crl = start(http.server.ThreadingHTTPServer(('127.0.0.1', 0), CRLHandler))
        base = f'http://127.0.0.1:{crl.server_port}'

        def ca_config(name):
            (root / f'{name}.db').write_text('', encoding='ascii')
            (root / f'{name}.serial').write_text('1000\n', encoding='ascii')
            (root / f'{name}.crlnumber').write_text('1000\n', encoding='ascii')
            (root / f'{name}-issued').mkdir()
            (root / f'{name}.cnf').write_text(f'''[ ca ]
 default_ca = CA_default
[ CA_default ]
 database = {name}.db
 serial = {name}.serial
 crlnumber = {name}.crlnumber
 new_certs_dir = {name}-issued
 certificate = {name}.pem
 private_key = {name}.key
 default_md = sha256
 default_days = 2
 default_crl_days = 1
 policy = policy_any
 unique_subject = no
[ policy_any ]
 commonName = supplied
''', encoding='ascii')

        def make_root(name):
            openssl('req', '-x509', '-newkey', 'rsa:2048', '-nodes', '-days', '3',
                    '-subj', f'/CN=GameHub test {uid} {name}', '-keyout', name+'.key', '-out', name+'.pem',
                    '-addext', 'basicConstraints=critical,CA:TRUE,pathlen:1',
                    '-addext', 'keyUsage=critical,keyCertSign,cRLSign',
                    '-addext', 'subjectKeyIdentifier=hash',
                    '-addext', f'crlDistributionPoints=URI:{base}/{name}.crl')
            ca_config(name)

        def issue(name, issuer, is_ca=False, wrong=False, expired=False):
            cn = f'GameHub test {uid} {name}' if is_ca else ('wrong.invalid' if wrong else '127.0.0.1')
            openssl('req', '-new', '-newkey', 'rsa:2048', '-nodes', '-subj', '/CN='+cn,
                    '-keyout', name+'.key', '-out', name+'.csr')
            ext = ('basicConstraints=critical,CA:TRUE,pathlen:0\nkeyUsage=critical,keyCertSign,cRLSign\n' if is_ca else
                   'basicConstraints=critical,CA:FALSE\nkeyUsage=critical,digitalSignature,keyEncipherment\nextendedKeyUsage=serverAuth\n' +
                   ('subjectAltName=DNS:wrong.invalid\n' if wrong else 'subjectAltName=IP:127.0.0.1\n'))
            ext += f'subjectKeyIdentifier=hash\nauthorityKeyIdentifier=keyid,issuer\ncrlDistributionPoints=URI:{base}/{issuer}.crl\n'
            (root / (name+'.ext')).write_text('[ cert ]\n'+ext, encoding='ascii')
            args = ['ca', '-batch', '-notext', '-config', issuer+'.cnf', '-extfile', name+'.ext',
                    '-extensions', 'cert', '-in', name+'.csr', '-out', name+'.pem']
            if expired:
                now = dt.datetime.now(dt.timezone.utc)
                args += ['-startdate', (now-dt.timedelta(days=2)).strftime('%Y%m%d%H%M%SZ'),
                         '-enddate', (now-dt.timedelta(days=1)).strftime('%Y%m%d%H%M%SZ')]
            openssl(*args)
            if is_ca:
                ca_config(name)

        make_root('root')
        make_root('foreign')
        issue('issuer', 'root', is_ca=True)
        issue('foreign-issuer', 'foreign', is_ca=True)
        for name in ('valid', 'wrong', 'expired', 'revoked'):
            issue(name, 'issuer', wrong=name=='wrong', expired=name=='expired')
        issue('untrusted', 'foreign-issuer')
        openssl('ca', '-config', 'issuer.cnf', '-revoke', 'revoked.pem')
        for name in ('root', 'issuer', 'foreign', 'foreign-issuer'):
            openssl('ca', '-config', name+'.cnf', '-gencrl', '-out', name+'-crl.pem')
            openssl('crl', '-in', name+'-crl.pem', '-outform', 'DER', '-out', name+'.crl')
        openssl('x509', '-in', 'root.pem', '-outform', 'DER', '-out', 'root.der')
        root_hash = hashlib.sha1((root/'root.der').read_bytes()).hexdigest().upper()
        print('Temporary test CA SHA1:', root_hash, flush=True)
        print('Only this certificate is added to the current user ROOT store.', flush=True)
        imported = True
        subprocess.run(['certutil.exe', '-user', '-addstore', 'Root', str(root/'root.der')], check=True)

        def ws(name, chain=None):
            cert = root / (name+'.pem')
            if chain:
                full = root / (name+'-chain.pem')
                full.write_bytes(cert.read_bytes() + (root/(chain+'.pem')).read_bytes())
                cert = full
            context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
            context.minimum_version = ssl.TLSVersion.TLSv1_2
            context.load_cert_chain(cert, root/(name+'.key'))
            server = http.server.ThreadingHTTPServer(('127.0.0.1', 0), WSHandler)
            server.received = []
            server.socket = context.wrap_socket(server.socket, server_side=True)
            return start(server)

        # First use the incomplete chain, before Windows can cache its issuer.
        missing = ws('valid')
        full = ws('valid', 'issuer')
        foreign = ws('untrusted', 'foreign-issuer')
        wrong = ws('wrong')
        expired = ws('expired')
        revoked = ws('revoked')
        (root/'foreign-bundle.pem').write_bytes((root/'foreign-issuer.pem').read_bytes()+(root/'foreign.pem').read_bytes())

        def probe(label, server, blob, expected):
            before = len(server.received)
            p = subprocess.run([str(exe), f'wss://127.0.0.1:{server.server_port}/test',
                                str(root/blob) if blob else '-'], timeout=45)
            received = server.received[before:]
            ok = p.returncode == expected and received == ([('/test', True)] if expected==0 else [])
            print(f'[{"OK" if ok else "FAIL"}] {label} (HTTP requests={len(received)}, exit={p.returncode})', flush=True)
            return ok

        checks = [
            ('Missing intermediate rejected before repair', missing, None, 1),
            ('Valid intermediate supplied as untrusted issuer', missing, 'issuer.pem', 0),
            ('Complete trusted chain accepted', full, None, 0),
            ('Foreign root rejected', foreign, None, 1),
            ('Foreign intermediate cannot become trust anchor', foreign, 'foreign-issuer.pem', 1),
            ('Foreign root in AIA blob cannot become trusted', foreign, 'foreign-bundle.pem', 1),
            ('Wrong hostname rejected after repair', wrong, 'issuer.pem', 1),
            ('Expired certificate rejected after repair', expired, 'issuer.pem', 1),
            ('Revoked certificate rejected after repair', revoked, 'issuer.pem', 1),
        ]
        passed = sum(probe(*item) for item in checks)
        print(f'Schannel WSS: {passed}/{len(checks)}', flush=True)
        if passed != len(checks):
            raise SystemExit(1)
    finally:
        try:
            if imported:
                subprocess.run(['certutil.exe', '-user', '-delstore', 'Root', root_hash], check=True)
                print('[OK] Temporary test CA removed.', flush=True)
        finally:
            for server in reversed(servers):
                server.shutdown()
                server.server_close()


if __name__ == '__main__':
    main()
