"""Fail a local SOCKS5 handshake and verify WebView2 never contacts the HTTP origin."""
import socketserver,threading,subprocess,tempfile
from pathlib import Path
attempts=[]
class Proxy(socketserver.BaseRequestHandler):
    def handle(self):
        self.request.settimeout(4)
        hello=self.request.recv(64)
        if not hello.startswith(b'\x05'):return
        self.request.sendall(b'\x05\x00')
        try:req=self.request.recv(512)
        except OSError:return
        if req.endswith((18762).to_bytes(2,'big')):attempts.append('proxy')
        self.request.sendall(b'\x05\x05\x00\x01'+bytes(6))
class Origin(socketserver.BaseRequestHandler):
    def handle(self):
        attempts.append('direct')
with socketserver.ThreadingTCPServer(('127.0.0.1',18763),Proxy) as proxy, socketserver.ThreadingTCPServer(('127.0.0.1',18762),Origin) as origin,tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as tmp:
    for s in [proxy,origin]:threading.Thread(target=s.serve_forever,daemon=True).start()
    p=subprocess.run([Path(__file__).with_name('Vetra.exe').resolve(),'--proxy-test'],cwd=tmp,timeout=175)
    proxy.shutdown();origin.shutdown()
    print(p.returncode,attempts)
    assert p.returncode==0 and 'proxy' in attempts and 'direct' not in attempts
