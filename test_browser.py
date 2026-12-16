"""Launch a short WebView2 test against a loopback-only test server."""
from http.server import BaseHTTPRequestHandler, HTTPServer
import json
from pathlib import Path
import subprocess
import threading
import tempfile

class Page(BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(200)
        self.send_header('Content-Type','text/html')
        self.end_headers()
        self.wfile.write(b'<title>Vetra test</title><p>Local test</p>')

with HTTPServer(('127.0.0.1',18761),Page) as server, tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as tmp:
    threading.Thread(target=server.serve_forever,daemon=True).start()
    subprocess.run([Path(__file__).with_name('Vetra.exe').resolve(),'--smoke'],
                   cwd=tmp,timeout=255,check=True)
    server.shutdown()
    events = [json.loads(line) for line in (Path(tmp)/'obj/demo/events.log').read_text(encoding='utf8').splitlines()]
    print(events)
    state=json.loads((Path(tmp)/'obj/demo/library.json').read_text(encoding='utf8'))
    assert [state[k] for k in ('cpu','cap','ramValue','unit')]==[37,7,1.5,'ГБ']
    assert [e['pageVisible'] for e in events if 'pageVisible' in e]==[True,True]
    assert any(e.get('visit') and e['url']=='http://127.0.0.1:18761/start' for e in events)
    assert any(e.get('visit') and e['url']=='http://127.0.0.1:18761/' for e in events)
    assert any(e.get('suspended') for e in events)
    assert any(e.get('limited',0)>0 for e in events)
    assert any(e.get('resumed') for e in events)
    assert [e['limited'] for e in events if 'limited' in e][-1]==0
    print('Search form, address bar, visible page, limits, background suspension and CPU job passed')
