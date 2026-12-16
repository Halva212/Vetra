"""Windows only. Run with Python 3 and psutil. Uses isolated profiles."""
import ctypes as C
from ctypes import wintypes as W
from pathlib import Path
from http.server import BaseHTTPRequestHandler,ThreadingHTTPServer
import sys,time,threading,subprocess,psutil,json,tempfile
U=C.windll.user32
ready=threading.Event()
class Page(BaseHTTPRequestHandler):
    def log_message(self,*a):pass
    def do_GET(self):
        if self.path=='/ready':
            self.send_response(204);self.end_headers();ready.set();return
        self.send_response(200);self.send_header('Content-type','text/html');self.end_headers()
        self.wfile.write(b'''<title>Local test</title><h1>Vetra benchmark</h1>
        <script>addEventListener('DOMContentLoaded',()=>fetch('/ready'))</script>''')
def window(pid,action):
    @C.WINFUNCTYPE(W.BOOL,W.HWND,W.LPARAM)
    def visit(h,_):
        p=W.DWORD()
        U.GetWindowThreadProcessId(h,C.byref(p))
        if p.value==pid and U.IsWindowVisible(h):
            name=C.create_unicode_buffer(128);U.GetClassNameW(h,name,128)
            if name.value in ('VetraFrame','MozillaWindowClass'):
                if action=='min':U.ShowWindowAsync(h,6)
                else:U.PostMessageW(h,16,0,0)
        return True
    U.EnumWindows(visit,0)
def sample(p):
    t=r=0
    for proc in [p]+p.children(recursive=True):
        try:
            a=proc.cpu_times();t+=a.user+a.system;r+=proc.memory_info().rss
        except psutil.Error:pass
    return t,r
def run(folder,cmd,bg):
    ready.clear()
    start=time.perf_counter()
    p=psutil.Popen(cmd,cwd=folder)
    try:
        if not ready.wait(150):raise RuntimeError('No page signal')
        ms=round(1000*(time.perf_counter()-start))
        if '-profile' in cmd:
            marker=cmd[cmd.index('-profile')+1]
            for proc in psutil.process_iter(['name','cmdline']):
                if proc.info['name']=='firefox.exe' and marker in (proc.info['cmdline'] or []):
                    if proc.pid!=p.pid:p=proc
        result=dict(start_ms=ms)
        if bg:
            window(p.pid,'min');time.sleep(5)
            t,_=sample(p);start=time.perf_counter();time.sleep(15)
            end,r=sample(p)
            result.update(cpu_ms=round((end-t)*1000),seconds=round(time.perf_counter()-start,1),rss_mib=round(r/1048576))
        return result
    finally:
        window(p.pid,'close')
        try:p.wait(15)
        except (psutil.TimeoutExpired,subprocess.TimeoutExpired):p.terminate()
        time.sleep(1)
with ThreadingHTTPServer(('127.0.0.1',18762),Page) as server,tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as tmp:
    threading.Thread(target=server.serve_forever,daemon=True).start()
    root=Path(tmp);ff=root/'ff';ff.mkdir()
    (ff/'user.js').write_text('user_pref("browser.shell.checkDefaultBrowser",false);\nuser_pref("browser.aboutwelcome.enabled",false);\nuser_pref("browser.startup.homepage_override.mstone","ignore");')
    commands={'Firefox':[r'C:\Program Files\Firefox Developer Edition\firefox.exe','-no-remote','-profile',str(ff),'http://127.0.0.1:18762/'],
              'Vetra':[str(Path(__file__).with_name('Vetra.exe').resolve()),'--bench']}
    if len(sys.argv)>1:commands['old']=[str(Path(sys.argv[1]).resolve())]
    for i in range(3):
        for key in list(commands)[::1 if i%2==0 else -1]:
            folder=root/key;folder.mkdir(exist_ok=True)
            print(json.dumps(dict(name=key,round=i,**run(folder,commands[key],i in (1,2)))),flush=True)
    server.shutdown()
