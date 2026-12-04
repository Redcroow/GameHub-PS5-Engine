import http.server
import pathlib
import ssl
import subprocess
import sys
import tempfile
import threading

if len(sys.argv) != 2:
    raise SystemExit("Usage: run_qt_tls_test.py <test executable>")

exe = pathlib.Path(sys.argv[1]).resolve()

if not exe.is_file():
    raise SystemExit("TLS test executable not found.")

with tempfile.TemporaryDirectory(prefix="gamehub-tls-") as directory:
    root = pathlib.Path(directory)

    def openssl(*args):
        subprocess.run(
            ["openssl", *args],
            cwd=root,
            stdout=subprocess.DEVNULL,
            check=True
        )

    def make_ca(name):
        openssl(
            "req", "-x509", "-newkey", "rsa:2048",
            "-nodes", "-days", "2",
            "-subj", f"/CN=GameHub Test {name}",
            "-keyout", f"{name}.key",
            "-out", f"{name}.pem",
            "-addext", "basicConstraints=critical,CA:TRUE",
            "-addext", "keyUsage=critical,keyCertSign,cRLSign"
        )

    def make_leaf(name, issuer, san):
        openssl(
            "req", "-new", "-newkey", "rsa:2048",
            "-nodes",
            "-subj", f"/CN=GameHub Test {name}",
            "-keyout", f"{name}.key",
            "-out", f"{name}.csr"
        )

        ext = root / f"{name}.ext"

        ext.write_text(
            "basicConstraints=critical,CA:FALSE\n"
            "keyUsage=critical,digitalSignature,keyEncipherment\n"
            "extendedKeyUsage=serverAuth\n"
            f"subjectAltName={san}\n",
            encoding="ascii"
        )

        openssl(
            "x509", "-req",
            "-in", f"{name}.csr",
            "-CA", f"{issuer}.pem",
            "-CAkey", f"{issuer}.key",
            "-CAcreateserial",
            "-days", "1",
            "-sha256",
            "-extfile", ext.name,
            "-out", f"{name}.pem"
        )

    make_ca("trusted")
    make_ca("untrusted")

    make_leaf("valid", "trusted", "IP:127.0.0.1")
    make_leaf("wrong", "trusted", "DNS:wrong.invalid")
    make_leaf("foreign", "untrusted", "IP:127.0.0.1")

    class Handler(http.server.BaseHTTPRequestHandler):
        def log_message(self, *args):
            pass

        def do_GET(self):
            self.respond()

        def do_POST(self):
            size = int(self.headers.get("Content-Length", "0"))
            self.rfile.read(size)
            self.respond()

        def respond(self):
            self.server.paths.append(self.path)

            if self.path == "/redirect":
                self.send_response(307)

                self.send_header(
                    "Location",
                    f"https://127.0.0.1:{self.server.server_port}/sink"
                )

                self.send_header("Content-Length", "0")
                self.end_headers()
                return

            body = b'{"ok":true}'

            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

    servers = []

    try:
        for name in ("valid", "wrong", "foreign"):
            server = http.server.ThreadingHTTPServer(
                ("127.0.0.1", 0), Handler
            )

            server.paths = []

            context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
            context.minimum_version = ssl.TLSVersion.TLSv1_2

            context.load_cert_chain(
                root / f"{name}.pem",
                root / f"{name}.key"
            )

            server.socket = context.wrap_socket(
                server.socket,
                server_side=True
            )

            servers.append(server)

            threading.Thread(
                target=server.serve_forever,
                daemon=True
            ).start()

        result = subprocess.run(
            [
                str(exe),
                str(root / "trusted.pem"),
                *[str(s.server_port) for s in servers]
            ],
            timeout=120
        )

        expected = [
            ["/valid", "/valid", "/redirect"],
            [],
            []
        ]

        actual = [server.paths for server in servers]

        ok = actual == expected

        print(
            "[OK]" if ok else "[FAIL]",
            "No HTTP requests delivered to invalid TLS servers "
            "or redirect destination."
        )

        print("Observed request paths:", actual)

        exit_code = 0 if result.returncode == 0 and ok else 1

    finally:
        for server in servers:
            server.shutdown()
            server.server_close()

    raise SystemExit(exit_code)
