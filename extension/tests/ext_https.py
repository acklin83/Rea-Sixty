#!/usr/bin/env python3
# ORC extensions, stage 3 (plan .local-docs/orc-extensions-plan.md, section 14):
# runs test_ext_net against an HTTPS server on 127.0.0.1 with a self-signed
# certificate, so the system's client (NSURLSession, WinHTTP) and the check of
# the address it connected to are tested too. Needs the openssl command.
# Usage: ext_https.py <test_ext_net> <scratch dir>
import http.server, os, shutil, ssl, subprocess, sys, tempfile, threading

def main():
    exe, scratch = sys.argv[1], sys.argv[2]
    openssl = shutil.which("openssl")
    if not openssl:
        print("ext_https: no openssl command, skipped")
        return 77   # ctest shows it as skipped (SKIP_RETURN_CODE)
    os.makedirs(scratch, exist_ok=True)
    d = tempfile.mkdtemp(dir=scratch)
    cert, key = os.path.join(d, "cert.pem"), os.path.join(d, "key.pem")
    subprocess.run([openssl, "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-keyout", key, "-out", cert,
                    "-days", "1", "-subj", "/CN=orc-test"], check=True, capture_output=True)

    class H(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            if self.path == "/moved":
                self.send_response(302)
                self.send_header("Location", "/")
                self.send_header("Content-Length", "0")
                self.end_headers()
                return
            b = b"secure"
            self.send_response(200)
            self.send_header("Content-Length", str(len(b)))
            self.end_headers()
            self.wfile.write(b)
        def log_message(self, *a):
            pass

    srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), H)
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.load_cert_chain(cert, key)
    srv.socket = ctx.wrap_socket(srv.socket, server_side=True)
    port = srv.server_address[1]
    t = threading.Thread(target=srv.serve_forever, daemon=True)
    t.start()
    env = dict(os.environ, ORC_EXT_HTTPS_PORT=str(port))
    r = subprocess.run([exe], env=env, capture_output=True, text=True)
    sys.stdout.write(r.stdout)
    sys.stderr.write(r.stderr)
    if r.returncode == 0 and "https checked" not in r.stdout:
        print("ext_https: the test did not reach the https part")
        return 1
    srv.shutdown()
    shutil.rmtree(d, ignore_errors=True)
    return r.returncode

if __name__ == "__main__":
    sys.exit(main())
