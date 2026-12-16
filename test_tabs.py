"""Exercise eviction and reactivation on 32 local pages in a temporary profile."""
from http.server import BaseHTTPRequestHandler,ThreadingHTTPServer
import json,subprocess,tempfile,threading
from pathlib import Path
hits=[]
class Page(BaseHTTPRequestHandler):
    def log_message(self,*args):pass
    def do_GET(self):
        hits.append(self.path)
        self.send_response(200)
        self.send_header("Content-Type","text/html")
        self.send_header("Cache-Control","no-store")
        self.end_headers()
        self.wfile.write(b'<title>Local test</title>')

with ThreadingHTTPServer(('127.0.0.1',18764),Page) as server,tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as tmp:
    threading.Thread(target=server.serve_forever,daemon=True).start()
    try:
        subprocess.run([Path(__file__).with_name('Vetra.exe').resolve(),'--tabs-test'],cwd=tmp,timeout=240,check=True)
    finally:
        server.shutdown()
        print('Loaded',len(set(hits)-{'/favicon.ico'}),'pages. Page 1 requests',hits.count('/1'))
    stats=json.loads((Path(tmp)/'obj/tabs-test/results.json').read_text())
    print(stats)
    assert stats['controllers']==4 and stats['results']==[32,28,'http://127.0.0.1:18764/1',False]
    assert hits.count('/1')==2
