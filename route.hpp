#pragma once
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib,"ws2_32.lib")

struct Route{
    HANDLE group=nullptr,process=nullptr;
    int port=0;
    ~Route(){if(group)CloseHandle(group);if(process)CloseHandle(process);}
    static fs::path executable(){
        wchar_t name[32768]{};
        GetModuleFileNameW(nullptr,name,32768);return name;
    }
    static bool launch(){
        auto exe=executable();
        W cmd=L"\""+exe.wstring()+L"\" --tor";
        STARTUPINFOW si{sizeof(si)};PROCESS_INFORMATION pi{};
        if(!CreateProcessW(exe.c_str(),cmd.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&si,&pi))return false;
        CloseHandle(pi.hThread);CloseHandle(pi.hProcess);return true;
    }
    bool start(const fs::path& data){
        auto exe=executable().parent_path()/L"tor"/L"tor.exe";
        if(!fs::is_regular_file(exe))return false;
        WSADATA info{};
        if(WSAStartup(MAKEWORD(2,2),&info))return false;
        SOCKET s=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);
        sockaddr_in a{};a.sin_family=AF_INET;a.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
        int n=sizeof(a);
        bool ok=bind(s,(sockaddr*)&a,n)==0&&getsockname(s,(sockaddr*)&a,&n)==0;
        closesocket(s);WSACleanup();
        if(!ok)return false;
        port=ntohs(a.sin_port);
        group=CreateJobObject(nullptr,nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION lim{};
        lim.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if(!group||!SetInformationJobObject(group,JobObjectExtendedLimitInformation,&lim,sizeof(lim)))return false;
        W cmd=L"\""+exe.wstring()+L"\" --DataDirectory \""+data.wstring()+L"\" --SocksPort 127.0.0.1:"+std::to_wstring(port)+L" --ClientOnly 1 --AvoidDiskWrites 1";
        STARTUPINFOW si{sizeof(si)};PROCESS_INFORMATION pi{};
        if(!CreateProcessW(exe.c_str(),cmd.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW|CREATE_SUSPENDED,nullptr,exe.parent_path().c_str(),&si,&pi))return false;
        process=pi.hProcess;
        ok=AssignProcessToJobObject(group,process)&&ResumeThread(pi.hThread)!=DWORD(-1);
        if(!ok)TerminateProcess(process,1);
        CloseHandle(pi.hThread);
        return ok;
    }
    bool configure(){
        W opts=L"--proxy-server=socks5://127.0.0.1:"+std::to_wstring(port)+
            L" --proxy-bypass-list=<-loopback> --disable-quic --force-webrtc-ip-handling-policy=disable_non_proxied_udp --host-resolver-rules=\"MAP * ~NOTFOUND, EXCLUDE 127.0.0.1\"";
        return SetEnvironmentVariableW(L"WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS",opts.c_str());
    }
};
