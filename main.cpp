#define NOMINMAX
#include <windows.h>
#include <dwmapi.h>
#include <psapi.h>
#include <wrl.h>
#include <WebView2.h>
#include "import.hpp"
#include <map>
#include <thread>
#include <memory>

using namespace Microsoft::WRL;
using View=ICoreWebView2;
using Controller=ICoreWebView2Controller;
struct Tab{
    ComPtr<Controller> ctl;
    ComPtr<View> view;
    S url;
    bool sleeping=false;
};
HWND hwnd;
fs::path home;
ComPtr<ICoreWebView2Environment> env;
Tab ui;
std::map<int,Tab> tabs;
int current=0,panel=0,cpu=0;
bool sleepMode=true, importing=false;
bool smoke=false;
HANDLE job;
EventRegistrationToken token;
W wide(const S& s){
    W w(MultiByteToWideChar(CP_UTF8,0,s.data(),int(s.size()),nullptr,0),0);
    MultiByteToWideChar(CP_UTF8,0,s.data(),int(s.size()),w.data(),int(w.size()));
    return w;
}
S take(LPWSTR w){
    if(!w)return "";
    S s(WideCharToMultiByte(CP_UTF8,0,w,-1,nullptr,0,nullptr,nullptr),0);
    WideCharToMultiByte(CP_UTF8,0,w,-1,s.data(),int(s.size()),nullptr,nullptr);
    CoTaskMemFree(w);
    if(!s.empty())s.pop_back();
    return s;
}
S dump(const J& j){return j.dump(-1,' ',false,J::error_handler_t::replace);}
void send(J j){
    if(smoke)std::ofstream(home/"events.log",std::ios::app)<<dump(j)<<"\n";
    if(ui.view)ui.view->PostWebMessageAsJson(wide(dump(j)).c_str());
}
void error(S why){send({{"error",why}});}
void layout(){
    RECT r{};
    GetClientRect(hwnd,&r);
    if(ui.ctl)ui.ctl->put_Bounds(r);
    double scale=GetDpiForWindow(hwnd)/96.;
    r.left=LONG((52+panel)*scale+.5);
    r.top=LONG(86*scale+.5);
    for(auto& [id,t]:tabs){
        if(!t.ctl)continue;
        bool visible=current==id;
        t.ctl->put_IsVisible(visible);
        if(visible)t.ctl->put_Bounds(r);
        ComPtr<ICoreWebView2_3> v;
        if(SUCCEEDED(t.view.As(&v))){
            if(visible||!sleepMode){
                if(t.sleeping){
                    HRESULT resumed=v->Resume();
                    if(smoke)send({{"resumed",SUCCEEDED(resumed)!=0}});
                }
                t.sleeping=false;
            }else if(!t.sleeping){
                t.sleeping=SUCCEEDED(v->TrySuspend(Callback<ICoreWebView2TrySuspendCompletedHandler>(
                    [id](HRESULT,BOOL ok){
                        if(tabs.count(id)){
                            auto& t=tabs.at(id);
                            t.sleeping=ok;
                            if(smoke)send({{"suspended",bool(ok)}});
                            if(ok&&(current==id||!sleepMode))layout();
                        }
                        return S_OK;
                    }).Get()));
            }
        }
    }
}
void meter(){
    ComPtr<ICoreWebView2Environment8> e;
    ComPtr<ICoreWebView2ProcessInfoCollection> list;
    if(!env||FAILED(env.As(&e))||FAILED(e->GetProcessInfos(&list)))return;
    UINT32 n=0;list->get_Count(&n);
    size_t ram=0;
    int limited=0;
    for(UINT32 i=0;i<n;++i){
        ComPtr<ICoreWebView2ProcessInfo> info;
        if(FAILED(list->GetValueAtIndex(i,&info)))continue;
        INT32 pid=0;info->get_ProcessId(&pid);
        HANDLE h=OpenProcess(PROCESS_QUERY_INFORMATION|PROCESS_VM_READ,FALSE,pid);
        if(!h)continue;
        PROCESS_MEMORY_COUNTERS pm{};
        if(GetProcessMemoryInfo(h,&pm,sizeof pm))ram+=pm.WorkingSetSize;
        CloseHandle(h);
        if(cpu&&job){
            HANDLE target=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION|PROCESS_SET_QUOTA|PROCESS_TERMINATE,FALSE,pid);
            if(target){
                BOOL in=FALSE;
                if(IsProcessInJob(target,job,&in)&&(in||AssignProcessToJobObject(job,target)))++limited;
                CloseHandle(target);
            }
        }
    }
    send({{"ram",ram/1048576},{"limited",limited},{"count",n}});
}
void limit(int percent){
    JOBOBJECT_CPU_RATE_CONTROL_INFORMATION rate{};
    if(percent>0){
        rate.ControlFlags=JOB_OBJECT_CPU_RATE_CONTROL_ENABLE|JOB_OBJECT_CPU_RATE_CONTROL_HARD_CAP;
        rate.CpuRate=percent*100;
    }
    if(!SetInformationJobObject(job,JobObjectCpuRateControlInformation,&rate,sizeof rate)){
        error("Windows не применила лимит CPU");return;
    }
    cpu=percent;meter();
}
void report(int id,bool visit=false){
    if(!tabs.count(id))return;
    auto& t=tabs.at(id);
    LPWSTR a=nullptr,b=nullptr;
    t.view->get_Source(&a);t.view->get_DocumentTitle(&b);
    S url=take(a),title=take(b);
    BOOL back=FALSE,next=FALSE;
    t.view->get_CanGoBack(&back);t.view->get_CanGoForward(&next);
    if(web(url))send({{"id",id},{"url",url},{"title",title},{"back",bool(back)},{"next",bool(next)},{"visit",visit}});
}
void keys(Controller* c){
    c->add_AcceleratorKeyPressed(Callback<ICoreWebView2AcceleratorKeyPressedEventHandler>(
        [](Controller*,ICoreWebView2AcceleratorKeyPressedEventArgs* a){
            COREWEBVIEW2_KEY_EVENT_KIND k;UINT key;
            a->get_KeyEventKind(&k);a->get_VirtualKey(&key);
            if(k==COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN &&
              ((GetKeyState(VK_CONTROL)<0 && (key=='T'||key=='L'||key=='W'||key=='H'||key=='R'||key==VK_TAB))||key==VK_F5)){
                a->put_Handled(TRUE);PostMessage(hwnd,WM_APP,key,0);
            }
            return S_OK;
        }).Get(),&token);
}
void navigate(int id,S url){
    if(!web(url))return;
    auto [it,created]=tabs.try_emplace(id);
    auto& t=it->second;t.url=url;
    if(!created){if(t.view)t.view->Navigate(wide(url).c_str());return;}
    env->CreateCoreWebView2Controller(hwnd,Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
        [id](HRESULT hr,Controller* c){
            if(!tabs.count(id)){if(c)c->Close();return S_OK;}
            if(!c){tabs.erase(id);error("Не удалось открыть вкладку");return S_OK;}
            auto& t=tabs.at(id);
            t.ctl=c;c->get_CoreWebView2(&t.view);
            keys(c);
            ComPtr<ICoreWebView2Settings> settings;t.view->get_Settings(&settings);
            settings->put_IsWebMessageEnabled(FALSE);
            t.view->add_NavigationStarting(Callback<ICoreWebView2NavigationStartingEventHandler>(
                [id](View*,ICoreWebView2NavigationStartingEventArgs* a){
                    LPWSTR raw=nullptr;a->get_Uri(&raw);
                    S url=take(raw);
                    if(!web(url))a->put_Cancel(TRUE);
                    else send({{"loading",id}});
                    return S_OK;
                }).Get(),&token);
            t.view->add_SourceChanged(Callback<ICoreWebView2SourceChangedEventHandler>(
                [id](View*,auto*){report(id);return S_OK;}).Get(),&token);
            t.view->add_DocumentTitleChanged(Callback<ICoreWebView2DocumentTitleChangedEventHandler>(
                [id](View*,IUnknown*){report(id);return S_OK;}).Get(),&token);
            t.view->add_NavigationCompleted(Callback<ICoreWebView2NavigationCompletedEventHandler>(
                [id](View*,ICoreWebView2NavigationCompletedEventArgs* a){
                    BOOL ok=FALSE;a->get_IsSuccess(&ok);report(id,ok);
                    send({{"done",id}});layout();return S_OK;
                }).Get(),&token);
            t.view->add_NewWindowRequested(Callback<ICoreWebView2NewWindowRequestedEventHandler>(
                [](View*,ICoreWebView2NewWindowRequestedEventArgs* a){
                    a->put_Handled(TRUE);BOOL user=FALSE;a->get_IsUserInitiated(&user);
                    LPWSTR raw=nullptr;a->get_Uri(&raw);S url=take(raw);
                    if(user&&web(url))send({{"open",url}});
                    return S_OK;
                }).Get(),&token);
            layout();t.view->Navigate(wide(t.url).c_str());
            if(current==id)c->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
            return S_OK;
        }).Get());
}

fs::path local(bool roaming=false){
    return fs::path(_wgetenv(roaming?L"APPDATA":L"LOCALAPPDATA"));
}
void command(J j){
    S cmd=j.at("cmd");
    int id=j.value("id",0);
    View* v=tabs.count(id)?tabs.at(id).view.Get():nullptr;
    if(cmd=="ready"){
        if(smoke)SetTimer(hwnd,2,22000,nullptr);
        auto state=readJson(home/L"library.json");
        send({{"state",state.is_object()?state:J::object()}});
    }else if(cmd=="finish"&&smoke){
        PostMessage(hwnd,WM_CLOSE,0,0);
    }else if(cmd=="save"){
        auto tmp=home/L"library.tmp";
        std::ofstream out(tmp,std::ios::binary);
        out<<dump(j.at("state"));out.close();
        if(!out||!MoveFileExW(tmp.c_str(),(home/L"library.json").c_str(),MOVEFILE_REPLACE_EXISTING))
            error("Не удалось сохранить данные");
    }else if(cmd=="layout"){
        current=id;panel=j.value("panel",0);layout();
    }else if(cmd=="go")navigate(id,j.at("url"));
    else if(cmd=="close"&&tabs.count(id)){
        if(tabs[id].ctl)tabs[id].ctl->Close();
        tabs.erase(id);
    }else if(cmd=="focus")ui.ctl->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
    else if(cmd=="back"&&v)v->GoBack();
    else if(cmd=="next"&&v)v->GoForward();
    else if(cmd=="reload"&&v)v->Reload();
    else if(cmd=="stop"&&v)v->Stop();
    else if(cmd=="cpu")limit(j.at("value"));
    else if(cmd=="sleep"){sleepMode=j.at("value");layout();}
    else if(cmd=="import"&&!importing){
        importing=true;
        bool ff=j.value("ff",false);
        auto root=ff?local(true)/L"Mozilla/Firefox/Profiles":local()/L"Google/Chrome/User Data";
        std::thread([ff,root](){
            auto r=new J;
            try{*r={{"data",importProfiles(root,ff)}};}
            catch(...){*r={{"error","Ошибка чтения профиля"}};}
            if(!PostMessage(hwnd,WM_APP+1,0,(LPARAM)r))delete r;
        }).detach();
    }
}
HRESULT fail(){
    MessageBox(hwnd,L"Проверьте установку Microsoft Edge WebView2 Runtime.",L"Vetra",MB_ICONERROR);
    PostQuitMessage(1);return S_OK;
}
HRESULT setup(HRESULT,Controller* c){
    if(!c)return fail();
    ui.ctl=c;c->get_CoreWebView2(&ui.view);
    keys(c);layout();
    ComPtr<ICoreWebView2Settings> settings;ui.view->get_Settings(&settings);
    settings->put_AreDefaultContextMenusEnabled(FALSE);
    settings->put_AreDevToolsEnabled(FALSE);
    settings->put_IsZoomControlEnabled(FALSE);
    ComPtr<ICoreWebView2Settings3> keysSettings;
    if(SUCCEEDED(settings.As(&keysSettings)))keysSettings->put_AreBrowserAcceleratorKeysEnabled(FALSE);
    ui.view->add_NavigationStarting(Callback<ICoreWebView2NavigationStartingEventHandler>(
        [](View*,ICoreWebView2NavigationStartingEventArgs* a){
            static bool first=true;
            if(!first)a->put_Cancel(TRUE);
            first=false;return S_OK;
        }).Get(),&token);
    ui.view->add_WebMessageReceived(Callback<ICoreWebView2WebMessageReceivedEventHandler>(
        [](View*,ICoreWebView2WebMessageReceivedEventArgs* a){
            LPWSTR raw=nullptr;a->get_WebMessageAsJson(&raw);
            try{command(J::parse(take(raw)));}catch(...){error("Не удалось выполнить команду");}
            return S_OK;
        }).Get(),&token);
    auto h=FindResource(nullptr,MAKEINTRESOURCE(101),RT_RCDATA);
    S html((char*)LockResource(LoadResource(nullptr,h)),SizeofResource(nullptr,h));
    if(smoke)html+=R"(<script>
        host.addEventListener('message',({data:m})=>{
            if(m.state){post('cpu',{value:50});go('http://127.0.0.1:18761/')}
            if(m.done)setTimeout(()=>newTab(),600)
            if(m.suspended)setTimeout(()=>activate(tabs[0]),700)
            if(m.resumed){post('cpu',{value:0});setTimeout(()=>post('finish'),700)}
        })
    </script>)";
    ui.view->NavigateToString(wide(html).c_str());
    SetTimer(hwnd,1,2500,nullptr);return S_OK;
}
LRESULT CALLBACK proc(HWND h,UINT m,WPARAM w,LPARAM l){
    switch(m){
        case WM_GETMINMAXINFO:{
            auto dpi=GetDpiForWindow(h);
            ((MINMAXINFO*)l)->ptMinTrackSize={MulDiv(800,dpi,96),MulDiv(520,dpi,96)};
            return 0;
        }
        case WM_APP:send({{"key",int(w)}});return 0;
        case WM_APP+1:{std::unique_ptr<J> j((J*)l);importing=false;send(*j);return 0;}
        case WM_TIMER:if(w==2)DestroyWindow(h);else meter();return 0;
        case WM_SIZE:if(hwnd&&w!=SIZE_MINIMIZED)layout();return 0;
        case WM_DPICHANGED:{
            auto r=(RECT*)l;SetWindowPos(h,nullptr,r->left,r->top,r->right-r->left,r->bottom-r->top,SWP_NOZORDER);return 0;
        }
        case WM_DESTROY:PostQuitMessage(0);return 0;
    }
    return DefWindowProc(h,m,w,l);
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,LPWSTR args,int){
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    home=local()/L"Vetra";
    if(W(args)==L"--test-import"){
        J r=J::array({importProfiles("fixtures/Chrome",false),importProfiles("fixtures/Firefox",true)});
        std::ofstream("result.json")<<dump(r);return 0;
    }
    smoke=W(args)==L"--smoke";
    if(smoke)home=fs::absolute(L"obj/demo");
    fs::create_directories(home);
    auto mutex=CreateMutex(nullptr,FALSE,smoke?L"Local\\VetraDemo":L"Local\\VetraBrowser");
    if(GetLastError()==ERROR_ALREADY_EXISTS){
        auto h=FindWindow(L"VetraFrame",nullptr);ShowWindow(h,SW_RESTORE);SetForegroundWindow(h);return 0;
    }
    job=CreateJobObject(nullptr,nullptr);
    WNDCLASS wc{};wc.hInstance=instance;wc.lpfnWndProc=proc;wc.lpszClassName=L"VetraFrame";
    wc.hbrBackground=CreateSolidBrush(RGB(9,24,26));wc.hCursor=LoadCursor(nullptr,IDC_ARROW);
    wc.hIcon=LoadIcon(instance,MAKEINTRESOURCE(1));RegisterClass(&wc);
    hwnd=CreateWindow(wc.lpszClassName,L"Vetra",WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,CW_USEDEFAULT,CW_USEDEFAULT,1280,820,nullptr,nullptr,instance,nullptr);
    BOOL dark=TRUE;DwmSetWindowAttribute(hwnd,20,&dark,sizeof dark);
    COLORREF color=RGB(9,24,26);DwmSetWindowAttribute(hwnd,35,&color,sizeof color);
    ShowWindow(hwnd,smoke?SW_SHOWNOACTIVATE:SW_SHOW);
    if(smoke)SetTimer(hwnd,2,40000,nullptr);
    if(FAILED(CreateCoreWebView2EnvironmentWithOptions(nullptr,(home/L"Web").c_str(),nullptr,
        Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
            [](HRESULT,ICoreWebView2Environment* e){
                if(!e)return fail();
                env=e;
                if(FAILED(e->CreateCoreWebView2Controller(hwnd,Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(setup).Get())))return fail();
                return S_OK;
            }).Get())))fail();
    MSG msg{};
    while(GetMessage(&msg,nullptr,0,0)>0){TranslateMessage(&msg);DispatchMessage(&msg);}
    for(auto& [id,t]:tabs)if(t.ctl)t.ctl->Close();
    tabs.clear();
    if(ui.ctl)ui.ctl->Close();
    ui={};env.Reset();CloseHandle(job);CloseHandle(mutex);CoUninitialize();return int(msg.wParam);
}
