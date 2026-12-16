#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dwmapi.h>
#include <psapi.h>
#include <wrl.h>
#include <WebView2.h>
#include "import.hpp"
#include "vault.hpp"
#include "route.hpp"
#include "shortcut.hpp"
#include "defaults.hpp"
#include "updates.hpp"
#include <commdlg.h>
#pragma comment(lib,"comdlg32.lib")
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
    bool audio=false;
};
HWND hwnd;
// WebView2 creates native child windows asynchronously, not in visual stacking order.
// Keep sites in a distinct clipped sibling above the full-window shell.
HWND pageHost;
HWND quickInput;
WNDPROC inputProc;
W pendingInput;
bool submitted=false;
bool shellReady=false;
S launchUrl;
std::vector<J> startupEvents;
S utf8(const W& w){
    S s(WideCharToMultiByte(CP_UTF8,0,w.data(),int(w.size()),nullptr,0,nullptr,nullptr),0);
    WideCharToMultiByte(CP_UTF8,0,w.data(),int(w.size()),s.data(),int(s.size()),nullptr,nullptr);
    return s;
}
W startupText(){
    W w(GetWindowTextLength(quickInput)+1,0);
    w.resize(GetWindowText(quickInput,w.data(),int(w.size())));return w;
}
LRESULT CALLBACK startupProc(HWND h,UINT m,WPARAM key,LPARAM l){
    if(m==WM_KEYDOWN&&key==VK_RETURN){
        pendingInput=startupText();submitted=!pendingInput.empty();
        if(submitted)SendMessage(h,EM_SETREADONLY,TRUE,0);
        return 0;
    }
    if(m==WM_CHAR&&key==VK_RETURN)return 0;
    return CallWindowProc(inputProc,h,m,key,l);
}
fs::path home;
ComPtr<ICoreWebView2Environment> env;
Tab ui;
std::map<int,Tab> tabs;
int current=0,panel=0,cpu=0;
bool monitorMemory=false;
bool sleepMode=true, importing=false;
bool smoke=false;
bool bench=false,tor=false,proxyTest=false,watch=false;
bool tabsTest=false;
bool regular(){return !tor&&!smoke&&!bench&&!proxyTest&&!tabsTest;}
std::atomic<bool> checking=false;
void checkUpdate(){
    if(!regular()||checking.exchange(true))return;
    auto stage=updates::stagePath(Route::executable().parent_path());
    auto target=hwnd;
    std::thread([stage,target](){
        int status=0;
        try{status=updates::check(stage)?2:1;}catch(...){}
        PostMessage(target,WM_APP+4,status,0);
    }).detach();
}
Route route;
Vault vault;
void timers(){
    if(cpu||monitorMemory||(watch&&!IsIconic(hwnd)))SetTimer(hwnd,1,2500,nullptr);
    else KillTimer(hwnd,1);
}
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
    if(!shellReady&&!launchUrl.empty()){startupEvents.push_back(std::move(j));return;}
    if(smoke)std::ofstream(home/"events.log",std::ios::app)<<dump(j)<<"\n";
    if(ui.view)ui.view->PostWebMessageAsJson(wide(dump(j)).c_str());
}
void error(S why){send({{"error",why}});}
void layout(){
    RECT r{};
    GetClientRect(hwnd,&r);
    if(ui.ctl)ui.ctl->put_Bounds(r);
    if(ui.ctl)ui.ctl->put_IsVisible(!IsIconic(hwnd));
    double scale=GetDpiForWindow(hwnd)/96.;
    const LONG left=LONG((52+panel)*scale+.5),top=LONG(86*scale+.5);
    const LONG width=std::max(0L,r.right-left),height=std::max(0L,r.bottom-top);
    const auto selected=tabs.find(current);
    const bool show=selected!=tabs.end()&&selected->second.ctl&&!IsIconic(hwnd)&&width&&height;
    if(pageHost){
        if(show)SetWindowPos(pageHost,HWND_TOP,left,top,width,height,SWP_NOACTIVATE|SWP_SHOWWINDOW);
        else ShowWindow(pageHost,SW_HIDE);
    }
    const RECT viewport{0,0,width,height};
    for(auto& [id,t]:tabs){
        if(!t.ctl)continue;
        bool visible=current==id&&(!IsIconic(hwnd)||!sleepMode);
        t.ctl->put_IsVisible(visible);
        ComPtr<ICoreWebView2_19> memory;
        if(SUCCEEDED(t.view.As(&memory)))memory->put_MemoryUsageTargetLevel(
            !visible&&sleepMode?COREWEBVIEW2_MEMORY_USAGE_TARGET_LEVEL_LOW:COREWEBVIEW2_MEMORY_USAGE_TARGET_LEVEL_NORMAL);
        if(visible&&show)t.ctl->put_Bounds(viewport);
        ComPtr<ICoreWebView2_3> v;
        if(SUCCEEDED(t.view.As(&v))){
            if(visible||!sleepMode||t.audio){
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
    MEMORYSTATUSEX memory{sizeof(memory)};
    GlobalMemoryStatusEx(&memory);
    send({{"ram",ram/1048576},{"physical",memory.ullTotalPhys/1048576},{"limited",limited},{"count",n}});
}
void limit(int percent){
    if(percent<0||percent>100)return;
    JOBOBJECT_CPU_RATE_CONTROL_INFORMATION rate{};
    if(percent>0){
        rate.ControlFlags=JOB_OBJECT_CPU_RATE_CONTROL_ENABLE|JOB_OBJECT_CPU_RATE_CONTROL_HARD_CAP;
        rate.CpuRate=percent*100;
    }
    if(!SetInformationJobObject(job,JobObjectCpuRateControlInformation,&rate,sizeof rate)){
        error("Windows не применила лимит CPU");return;
    }
    cpu=percent;timers();meter();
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
void tabFailed(int id){
    tabs.erase(id);
    layout();
    send({{"done",id},{"retryTab",true},{"error","Не удалось открыть вкладку. Нажмите F5, чтобы повторить."}});
}
void loadPage(int id,Tab& t){
    if(FAILED(t.view->Navigate(wide(t.url).c_str())))
        send({{"done",id},{"retryTab",true},{"error","Не удалось перейти по адресу. Проверьте ссылку и повторите."}});
}
void navigate(int id,S url){
    if(!web(url))return;
    auto [it,created]=tabs.try_emplace(id);
    auto& t=it->second;t.url=url;
    if(!created){if(t.view)loadPage(id,t);return;}
    HRESULT create=env->CreateCoreWebView2Controller(pageHost,Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
        [id](HRESULT hr,Controller* c){
            if(!tabs.count(id)){if(c)c->Close();return S_OK;}
            auto& t=tabs.at(id);
            if(FAILED(hr)||!c||FAILED(c->get_CoreWebView2(&t.view))||!t.view){
                if(c)c->Close();
                tabFailed(id);return S_OK;
            }
            t.ctl=c;
            keys(c);
            ComPtr<ICoreWebView2_8> audio;
            if(SUCCEEDED(t.view.As(&audio))){
                audio->add_IsDocumentPlayingAudioChanged(Callback<ICoreWebView2IsDocumentPlayingAudioChangedEventHandler>(
                    [id](View* sender,IUnknown*){
                        auto it=tabs.find(id);
                        if(it==tabs.end()||it->second.view.Get()!=sender)return S_OK;
                        ComPtr<ICoreWebView2_8> stream;
                        BOOL playing=FALSE;
                        if(SUCCEEDED(sender->QueryInterface(IID_PPV_ARGS(&stream))))stream->get_IsDocumentPlayingAudio(&playing);
                        it->second.audio=playing;
                        send({{"audioId",id},{"playing",bool(playing)}});
                        layout();return S_OK;
                    }).Get(),&token);
            }
            ComPtr<ICoreWebView2Settings> settings;t.view->get_Settings(&settings);
            settings->put_IsWebMessageEnabled(FALSE);
            ComPtr<ICoreWebView2Settings4> forms;
            if(SUCCEEDED(settings.As(&forms)))forms->put_IsPasswordAutosaveEnabled(FALSE);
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
                    send({{"done",id}});layout();
                    if(smoke&&current==id){
                        RECT r{};GetClientRect(hwnd,&r);
                        POINT center{r.right/2,r.bottom/2};
                        bool front=ChildWindowFromPointEx(hwnd,center,CWP_SKIPINVISIBLE)==pageHost;
                        MapWindowPoints(hwnd,pageHost,&center,1);
                        bool content=ChildWindowFromPointEx(pageHost,center,CWP_SKIPINVISIBLE)!=pageHost;
                        send({{"pageVisible",front&&content&&IsWindowVisible(pageHost)}});
                    }
                    if(proxyTest)PostQuitMessage(ok?5:0);
                    return S_OK;
                }).Get(),&token);
            t.view->add_NewWindowRequested(Callback<ICoreWebView2NewWindowRequestedEventHandler>(
                [](View*,ICoreWebView2NewWindowRequestedEventArgs* a){
                    a->put_Handled(TRUE);BOOL user=FALSE;a->get_IsUserInitiated(&user);
                    LPWSTR raw=nullptr;a->get_Uri(&raw);S url=take(raw);
                    if(user&&web(url))send({{"open",url}});
                    return S_OK;
                }).Get(),&token);
            layout();loadPage(id,t);
            if(current==id)c->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
            return S_OK;
        }).Get());
    if(FAILED(create))tabFailed(id);
}

fs::path local(bool roaming=false){
    return fs::path(_wgetenv(roaming?L"APPDATA":L"LOCALAPPDATA"));
}
struct Source{S name;fs::path root;bool ff=false;};
std::vector<Source> sources(){
    auto l=local(),r=local(true);
    return {{"Google Chrome",l/L"Google/Chrome/User Data"},{"Firefox / Developer Edition",r/L"Mozilla/Firefox/Profiles",true},
        {"Microsoft Edge",l/L"Microsoft/Edge/User Data"},{"Brave",l/L"BraveSoftware/Brave-Browser/User Data"},
        {"Яндекс Браузер",l/L"Yandex/YandexBrowser/User Data"},{"Vivaldi",l/L"Vivaldi/User Data"},
        {"Opera GX",r/L"Opera Software/Opera GX Stable"},{"Opera",r/L"Opera Software/Opera Stable"}};
}
void command(J j){
    S cmd=j.at("cmd");
    int id=j.value("id",0);
    View* v=tabs.count(id)?tabs.at(id).view.Get():nullptr;
    if(cmd=="ready"){
        shellReady=true;
        if(smoke)SetTimer(hwnd,2,120000,nullptr);
        auto state=readJson(home/L"library.json");
        if(quickInput){
            if(!submitted)pendingInput=startupText();
            DestroyWindow(quickInput);quickInput=nullptr;
            ui.ctl->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
        }
        send({{"state",state.is_object()?state:J::object()},{"tor",tor},{"bench",bench},{"proxyTest",proxyTest},
              {"pending",utf8(pendingInput)},{"submitted",submitted},{"initial",launchUrl}});
        for(auto& event:startupEvents)send(event);
        startupEvents.clear();
        if(regular()){
            SetTimer(hwnd,5,12000,nullptr);
            if(launchUrl.empty())PostMessage(hwnd,WM_APP+2,0,0);
        }
    }else if(cmd=="defaults"&&regular()){
        PostMessage(hwnd,WM_APP+3,0,0);
    }else if(cmd=="update"&&regular()){
        send({{"update","Проверяем обновления…"}});
        checkUpdate();
    }else if(cmd=="vault"){
        try{
            auto result=vault.action(j);
            if(j.at("op")=="lock")KillTimer(hwnd,3);
            else SetTimer(hwnd,3,120000,nullptr);
            send(result);
        }catch(...){send({{"vaultError",true}});}
    }else if(cmd=="tor"&&!tor){
        if(!Route::launch())error("Не удалось открыть Tor");
    }else if(cmd=="monitor"){
        monitorMemory=j.at("value");timers();
    }else if(cmd=="watch"){
        watch=j.at("value");timers();if(watch)meter();
    }else if(cmd=="testResults"&&tabsTest){
        std::ofstream(home/"results.json")<<dump(J{{"controllers",tabs.size()},{"results",j.at("results")}});
        PostMessage(hwnd,WM_CLOSE,0,0);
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
    else if(cmd=="discard"&&tabs.count(id)){
        auto& t=tabs.at(id);
        if(id!=current&&!t.audio&&t.ctl){
            t.ctl->Close();tabs.erase(id);
            send({{"discarded",id}});
        }else send({{"retained",id}});
    }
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
    else if(cmd=="csv"&&vault.isOpen())PostMessage(hwnd,WM_APP+6,0,0);
    else if(cmd=="detect"){
        J list=J::array();int i=0;
        for(auto& src:sources()){
            std::error_code ec;
            if(fs::is_directory(src.root,ec))list.push_back({{"index",i},{"name",src.name}});
            ++i;
        }
        send({{"sources",list}});
    }
    else if(cmd=="import"&&!importing){
        auto src=sources().at(j.at("index").get<size_t>());
        importing=true;
        bool ff=src.ff;
        auto root=src.root;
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
    ComPtr<ICoreWebView2Settings4> forms;
    if(SUCCEEDED(settings.As(&forms))){
        forms->put_IsPasswordAutosaveEnabled(FALSE);
        forms->put_IsGeneralAutofillEnabled(FALSE);
    }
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
    if(tabsTest)html+=R"(<script>
        let stage=0
        host.addEventListener('message',({data:m})=>{
            if(m.state){state.cap=4;go('http://127.0.0.1:18764/1')}
            if(m.done&&stage===0){
                if(tabs.length===2)tabs[1].protected=true
                if(tabs.length<32)newTab('http://127.0.0.1:18764/'+(tabs.length+1))
                else stage=1
            }
            if(stage===1&&tabs.filter(t=>t.rest).length===28){
                stage=2;activate(tabs[0])
            }else if(stage===2&&m.done===active.id){
                stage=3;setTimeout(()=>post('testResults',{results:[tabs.length,tabs.filter(t=>t.rest).length,active.url,tabs[1].rest||false]}),400)
            }
        })
    </script>)";
    if(smoke)html+=R"(<script>
        host.addEventListener('message',({data:m})=>{
            if(m.state){
                openPanel('cpu')
                $('#cpu').value=37;$('#cap').value=7;$('#ramValue').value=1.5;$('#unit').value='ГБ'
                $('#limits').requestSubmit()
                openPanel('cpu')
                $('#query').value='http://127.0.0.1:18761/start';$('#search').requestSubmit()
            }
            if(m.done&&active.url.endsWith('/start')){
                $('#url').value='http://127.0.0.1:18761/';$('#address').requestSubmit()
            }else if(m.done)setTimeout(()=>newTab(),600)
            if(m.suspended)setTimeout(()=>activate(tabs[0]),700)
            if(m.resumed){post('cpu',{value:0});setTimeout(()=>post('finish'),700)}
        })
    </script>)";
    ui.view->NavigateToString(wide(html).c_str());
    return S_OK;
}
LRESULT CALLBACK proc(HWND h,UINT m,WPARAM w,LPARAM l){
    switch(m){
        case WM_CTLCOLOREDIT:
            if((HWND)l==quickInput){
                static HBRUSH edit=CreateSolidBrush(RGB(17,43,44));
                SetTextColor((HDC)w,RGB(242,255,252));SetBkColor((HDC)w,RGB(17,43,44));
                return (LRESULT)edit;
            }
            break;
        case WM_GETMINMAXINFO:{
            auto dpi=GetDpiForWindow(h);
            ((MINMAXINFO*)l)->ptMinTrackSize={MulDiv(800,dpi,96),MulDiv(520,dpi,96)};
            return 0;
        }
        case WM_APP:send({{"key",int(w)}});return 0;
        case WM_APP+6:{
            if(!vault.isOpen())return 0;
            wchar_t path[32768]{};
            OPENFILENAMEW dialog{sizeof(dialog)};
            dialog.hwndOwner=h;dialog.lpstrFile=path;dialog.nMaxFile=32768;
            dialog.lpstrFilter=L"CSV (*.csv)\0*.csv\0";
            dialog.Flags=OFN_FILEMUSTEXIST|OFN_NOCHANGEDIR|OFN_DONTADDTORECENT;
            if(!GetOpenFileNameW(&dialog))return 0;
            S input;
            try{
                input=updates::read(path,8*1024*1024);
                auto n=vault.importCsv(input);
                J msg={{"op","status"}};
                auto result=vault.action(msg);result["importedPasswords"]=n;
                send(result);SetTimer(h,3,120000,nullptr);
            }catch(...){error("Проверьте CSV, размер до 8 МБ и разблокировку хранилища.");}
            SecureZeroMemory(input.data(),input.size());return 0;
        }
        case WM_APP+2:
            shortcut::prompt(h,home,Route::executable());
            defaults::offer(h,home,Route::executable());return 0;
        case WM_APP+3:defaults::offer(h,home,Route::executable(),true);return 0;
        case WM_APP+4:
            checking=false;
            send({{"update",w==2?"Обновление готово. Закройте Vetra и окно Tor для установки.":
                w==1?"Установлена последняя сборка.":"Обновление не проверено. Проверьте сеть и доступ к папке Vetra."}});
            return 0;
        case WM_COPYDATA:{
            auto data=(COPYDATASTRUCT*)l;
            if(!regular()||!data||data->dwData!=0x56545241||!data->lpData||
               data->cbData<2||data->cbData>65536||data->cbData%2)return FALSE;
            W url((wchar_t*)data->lpData,data->cbData/sizeof(wchar_t));
            if(!defaults::validUrl(url))return FALSE;
            J event={{"open",utf8(url)}};
            if(shellReady)send(event);else startupEvents.push_back(event);
            return TRUE;
        }
        case WM_APP+1:{std::unique_ptr<J> j((J*)l);importing=false;send(*j);return 0;}
        case WM_TIMER:
            if(w==2){if(proxyTest)PostQuitMessage(8);else DestroyWindow(h);}
            else if(w==3){KillTimer(h,3);vault.lock();send({{"locked",true}});}
            else if(w==4){if(route.process&&WaitForSingleObject(route.process,0)==WAIT_OBJECT_0)DestroyWindow(h);}
            else if(w==5){SetTimer(h,5,6*60*60*1000,nullptr);checkUpdate();}
            else meter();
            return 0;
        case WM_SIZE:
            if(hwnd){
                if(quickInput)MoveWindow(quickInput,(LOWORD(l)-460)/2,HIWORD(l)/3,460,38,TRUE);
                if(w==SIZE_MINIMIZED){vault.lock();send({{"locked",true}});}
                layout();timers();
            }
            return 0;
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
    if(W(args).starts_with(L"--apply-update "))
        return updates::apply(Route::executable(),wcstoul(args+15,nullptr,10));
    if(W(args)==L"--test-import"){
        J r=J::array({importProfiles("fixtures/Chrome",false),importProfiles("fixtures/Firefox",true)});
        std::ofstream("result.json")<<dump(r);return 0;
    }
    smoke=W(args)==L"--smoke";
    tabsTest=W(args)==L"--tabs-test";
    if(tabsTest)home=fs::absolute(L"obj/tabs-test");
    bench=W(args)==L"--bench";
    if(bench)launchUrl="http://127.0.0.1:18762/";
    else launchUrl=utf8(defaults::urlArgument(GetCommandLineW()));
    tor=W(args)==L"--tor";
    proxyTest=W(args)==L"--proxy-test";
    if(bench)home=fs::absolute(L"bench-data");
    if(tor)home/=L"TorWindow";
    if(proxyTest)home=fs::absolute(L"obj/proxy-test");
    if(smoke)home=fs::absolute(L"obj/demo");
    fs::create_directories(home);
    vault.init(home/L"vault.vtr");
    auto mutex=CreateMutex(nullptr,FALSE,tabsTest?L"Local\\VetraTestTabs":tor?L"Local\\VetraTor":bench?L"Local\\VetraBench":proxyTest?L"Local\\VetraProxyTest":smoke?L"Local\\VetraDemo":L"Local\\VetraBrowser");
    if(GetLastError()==ERROR_ALREADY_EXISTS){
        HWND h=nullptr;
        for(int i=0;i<80&&!h;i++){
            h=FindWindow(L"VetraFrame",tor?L"Vetra · Tor":L"Vetra");
            if(!h)Sleep(50);
        }
        if(h){
            if(regular()&&!launchUrl.empty()){
                auto url=wide(launchUrl);
                COPYDATASTRUCT data{0x56545241,DWORD(url.size()*sizeof(wchar_t)),url.data()};
                DWORD_PTR result=0;
                SendMessageTimeout(h,WM_COPYDATA,0,(LPARAM)&data,SMTO_ABORTIFHUNG,5000,&result);
            }
            if(IsIconic(h))ShowWindow(h,SW_RESTORE);
            SetForegroundWindow(h);
        }
        return 0;
    }
    if(regular())DeleteFileW((Route::executable().parent_path()/L".VetraApply.exe").c_str());
    if(tor||proxyTest){
        if(proxyTest)route.port=18763;
        else if(!route.start(home/L"Data")){
            MessageBox(nullptr,L"Нет доступа к tor\\tor.exe. Распакуйте весь архив Vetra.",L"Vetra",MB_ICONERROR);return 2;
        }
        if(!route.configure())return 3;
    }
    job=CreateJobObject(nullptr,nullptr);
    WNDCLASS wc{};wc.hInstance=instance;wc.lpfnWndProc=proc;wc.lpszClassName=L"VetraFrame";
    wc.hbrBackground=CreateSolidBrush(RGB(9,24,26));wc.hCursor=LoadCursor(nullptr,IDC_ARROW);
    wc.hIcon=LoadIcon(instance,MAKEINTRESOURCE(1));RegisterClass(&wc);
    hwnd=CreateWindow(wc.lpszClassName,L"Vetra",WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,CW_USEDEFAULT,CW_USEDEFAULT,1280,820,nullptr,nullptr,instance,nullptr);
    if(!hwnd)return 1;
    WNDCLASSW hostClass{};
    hostClass.hInstance=instance;hostClass.lpfnWndProc=DefWindowProcW;
    hostClass.lpszClassName=L"VetraPageHost";hostClass.hbrBackground=wc.hbrBackground;
    hostClass.hCursor=wc.hCursor;
    if(!RegisterClassW(&hostClass))return 1;
    pageHost=CreateWindowExW(WS_EX_CONTROLPARENT,hostClass.lpszClassName,L"",WS_CHILD|WS_CLIPCHILDREN|WS_CLIPSIBLINGS,
        0,0,0,0,hwnd,nullptr,instance,nullptr);
    if(!pageHost){
        MessageBoxW(hwnd,L"Не удалось создать область страницы.",L"Vetra",MB_ICONERROR);
        return 1;
    }
    BOOL dark=TRUE;DwmSetWindowAttribute(hwnd,20,&dark,sizeof dark);
    COLORREF color=RGB(9,24,26);DwmSetWindowAttribute(hwnd,35,&color,sizeof color);
    if(tor){SetWindowText(hwnd,L"Vetra · Tor");SetTimer(hwnd,4,3000,nullptr);}
    if(proxyTest)SetTimer(hwnd,2,150000,nullptr);
    ShowWindow(hwnd,(smoke||bench||proxyTest)?SW_SHOWNOACTIVATE:SW_SHOW);
    if(!smoke&&!proxyTest&&!tabsTest&&launchUrl.empty()){
        RECT r{};GetClientRect(hwnd,&r);
        quickInput=CreateWindowEx(0,L"EDIT",L"",WS_CHILD|WS_VISIBLE|ES_AUTOHSCROLL|WS_BORDER,
            (r.right-460)/2,r.bottom/3,460,38,hwnd,nullptr,instance,nullptr);
        SendMessage(quickInput,WM_SETFONT,(WPARAM)GetStockObject(DEFAULT_GUI_FONT),TRUE);
        SendMessage(quickInput,EM_SETMARGINS,EC_LEFTMARGIN,12);
        SendMessage(quickInput,0x1501,TRUE,(LPARAM)L"Vetra запускается. Введите адрес или запрос и нажмите Enter");
        inputProc=(WNDPROC)SetWindowLongPtr(quickInput,GWLP_WNDPROC,(LONG_PTR)startupProc);
        SetFocus(quickInput);
    }
    if(smoke)SetTimer(hwnd,2,120000,nullptr);
    if(FAILED(CreateCoreWebView2EnvironmentWithOptions(nullptr,(home/L"Web").c_str(),nullptr,
        Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
            [](HRESULT,ICoreWebView2Environment* e){
                if(!e)return fail();
                env=e;
                if(FAILED(e->CreateCoreWebView2Controller(hwnd,Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(setup).Get())))return fail();
                if(!launchUrl.empty()){current=1;navigate(1,launchUrl);}
                return S_OK;
            }).Get())))fail();
    MSG msg{};
    while(GetMessage(&msg,nullptr,0,0)>0){TranslateMessage(&msg);DispatchMessage(&msg);}
    for(auto& [id,t]:tabs)if(t.ctl)t.ctl->Close();
    tabs.clear();
    if(ui.ctl)ui.ctl->Close();
    ui={};env.Reset();CloseHandle(job);
    if((regular()||tor)&&!checking)updates::onExit(Route::executable());
    CloseHandle(mutex);CoUninitialize();return int(msg.wParam);
}

