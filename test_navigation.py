"""Regression test for the normal Windows launch path, not --smoke or --bench.
Keeps all data under a temporary LOCALAPPDATA, skips an existing Vetra instance.
Optional --online uses only example.com; the default run is entirely local.
"""
import ctypes as C
from ctypes import wintypes as W
import json, os, subprocess, sys, tempfile, threading, time
from http.server import BaseHTTPRequestHandler,ThreadingHTTPServer
from pathlib import Path
from urllib.parse import urlparse

user=C.WinDLL('user32', use_last_error=True)
kernel=C.WinDLL('kernel32', use_last_error=True)
user.SetProcessDpiAwarenessContext(C.c_void_p(-4))
user.FindWindowW.restype=W.HWND
user.FindWindowW.argtypes=[W.LPCWSTR,W.LPCWSTR]
user.GetWindowThreadProcessId.argtypes=[W.HWND,C.POINTER(W.DWORD)]
user.GetWindowRect.argtypes=[W.HWND,C.POINTER(W.RECT)]
user.GetClientRect.argtypes=[W.HWND,C.POINTER(W.RECT)]
user.ClientToScreen.argtypes=[W.HWND,C.POINTER(W.POINT)]
user.ChildWindowFromPointEx.argtypes=[W.HWND,W.POINT,W.UINT]
user.ChildWindowFromPointEx.restype=W.HWND
user.PostMessageW.argtypes=[W.HWND,W.UINT,W.WPARAM,W.LPARAM]
kernel.OpenMutexW.restype=W.HANDLE
kernel.OpenMutexW.argtypes=[W.DWORD,W.BOOL,W.LPCWSTR]

def own_frame(pid):
    h=user.FindWindowW('VetraFrame','Vetra')
    result=W.DWORD()
    if h and user.GetWindowThreadProcessId(h,C.byref(result)) and result.value==pid:
        return h

user.GetWindow.argtypes=[W.HWND,W.UINT]
user.GetWindow.restype=W.HWND
user.IsWindowVisible.argtypes=[W.HWND]
user.GetClassNameW.argtypes=[W.HWND,W.LPWSTR,C.c_int]
def inspect_children(h):
    x=user.GetWindow(h,5)
    origin=W.POINT(0,0)
    user.ClientToScreen(h,C.byref(origin))
    while x:
        r=W.RECT()
        user.GetWindowRect(x,C.byref(r))
        name=C.create_unicode_buffer(256)
        user.GetClassNameW(x,name,256)
        print('child',name.value,user.IsWindowVisible(x),r.left-origin.x,r.top-origin.y,r.right-origin.x,r.bottom-origin.y,flush=True)
        x=user.GetWindow(x,2)

def panes(h):
    area=W.RECT()
    user.GetClientRect(h,C.byref(area))
    origin=W.POINT(0,0)
    user.ClientToScreen(h,C.byref(origin))
    def pane(x,y):
        w=user.ChildWindowFromPointEx(h,W.POINT(x,y),1)
        r=W.RECT()
        user.GetWindowRect(w,C.byref(r))
        return (r.left-origin.x,r.top-origin.y,r.right-origin.x,r.bottom-origin.y)
    return (pane(10,10),pane(area.right//2,area.bottom//2))

class Page(BaseHTTPRequestHandler):
    def log_message(self,*a):pass
    def do_GET(self):
        requests.append(self.path)
        self.send_response(200)
        self.send_header('Content-Type','text/html')
        self.send_header('Cache-Control','no-store')
        self.end_headers()
        self.wfile.write(b'<title>Vetra local navigation</title><body bgcolor="#2768ff">Page visible</body>')

def run(exe,urls):
    if kernel.OpenMutexW(0x00100000,False,r'Local\VetraBrowser') or C.get_last_error()!=2:
        raise RuntimeError('A regular instance is active. Close Vetra before running this test.')
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True,prefix='vetra-nav-') as tmp:
        folder=Path(tmp)/'Vetra'
        folder.mkdir()
        (folder/'default-browser-choice.txt').write_text('declined')
        (folder/'shortcut-choice.txt').write_text(str(exe),encoding='utf8')
        env=dict(os.environ,LOCALAPPDATA=tmp,APPDATA=tmp)
        si=subprocess.STARTUPINFO()
        si.dwFlags|=subprocess.STARTF_USESHOWWINDOW
        si.wShowWindow=4 # SW_SHOWNOACTIVATE
        def start(url):
            return subprocess.Popen([exe,'--url',url],env=env,cwd=tmp,startupinfo=si)
        started=time.monotonic()
        p=start(urls[0])
        try:
            print(exe.parent.name,flush=True)
            for i,url in enumerate(urls):
                if i:start(url).wait(timeout=6)
                limit=min(started+160,time.monotonic()+125)
                hit=None
                while time.monotonic()<limit:
                    if p.poll() is not None:raise Exception('Unexpected exit: '+str(p.returncode))
                    try:
                        data=json.loads((folder/'library.json').read_text(encoding='utf8'))
                        hit=next((x for x in data.get('history',[]) if urlparse(x['url']).hostname==urlparse(url).hostname and urlparse(x['url']).path==urlparse(url).path),None)
                        if hit:break
                    except (OSError,ValueError):pass
                    time.sleep(.1)
                time.sleep(.45)
                frame=own_frame(p.pid)
                assert frame,'test frame not found'
                inspect_children(frame)
                shell,content=panes(frame)
                print(url,'visited',bool(hit),'title',hit and hit['title'][:60],'panes',shell,content,'time',round(time.monotonic()-started,1),flush=True)
                observed.append((bool(hit),content[0]>0 and content[1]>0 and shell!=content))
        finally:
            h=own_frame(p.pid)
            if h:user.PostMessageW(h,16,0,0)
            try:p.wait(timeout=5)
            except subprocess.TimeoutExpired:p.terminate();p.wait(timeout=5)

requests=[]
observed=[]
exe=(Path(sys.argv[1]) if len(sys.argv)>1 and not sys.argv[1].startswith('-') else Path(__file__).with_name('Vetra.exe')).resolve()
with ThreadingHTTPServer(('127.0.0.1',0),Page) as server:
    threading.Thread(target=server.serve_forever,daemon=True).start()
    host='http://127.0.0.1:'+str(server.server_port)
    urls=[host+'/first',host+'/second']
    if '--online' in sys.argv:urls.append('https://example.com/')
    try:run(exe,urls)
    finally:server.shutdown()
    assert '/first' in requests and '/second' in requests,requests
assert all(loaded and visible for loaded,visible in observed),observed
