#pragma once
#include <winhttp.h>
#include <wincrypt.h>
#include <bcrypt.h>
#include <array>
#include <vector>
#include <atomic>
#pragma comment(lib,"winhttp.lib")
#pragma comment(lib,"crypt32.lib")
#pragma comment(lib,"bcrypt.lib")
#include "update_key.hpp"

namespace updates {
constexpr int build=4;
constexpr size_t maxZip=96*1024*1024;
inline void require(bool b){if(!b)throw std::runtime_error("update");}
inline S decode(const S& input){
    DWORD n=0;
    require(CryptStringToBinaryA(input.c_str(),DWORD(input.size()),CRYPT_STRING_BASE64,nullptr,&n,nullptr,nullptr));
    S out(n,0);
    require(CryptStringToBinaryA(input.c_str(),DWORD(input.size()),CRYPT_STRING_BASE64,(BYTE*)out.data(),&n,nullptr,nullptr));
    return out;
}
inline S hash(const S& data){
    S result(32,0);
    BCRYPT_ALG_HANDLE alg=nullptr;
    require(BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0)>=0);
    auto rc=BCryptHash(alg,nullptr,0,(PUCHAR)data.data(),ULONG(data.size()),(PUCHAR)result.data(),32);
    BCryptCloseAlgorithmProvider(alg,0);
    require(rc>=0);
    return result;
}
inline S hexHash(const S& data){
    S hex;
    for(unsigned char c:hash(data)){
        const char* digits="0123456789abcdef";
        hex+=digits[c>>4];hex+=digits[c&15];
    }
    return hex;
}
inline J verify(const S& manifest,const S& publicKey=updateKey){
    auto envelope=J::parse(manifest);
    S payload=decode(envelope.at("payload")),sig=decode(envelope.at("signature")),blob=decode(publicKey);
    S digest=hash(payload);
    BCRYPT_ALG_HANDLE alg=nullptr;
    BCRYPT_KEY_HANDLE key=nullptr;
    require(BCryptOpenAlgorithmProvider(&alg,BCRYPT_RSA_ALGORITHM,nullptr,0)>=0);
    auto rc=BCryptImportKeyPair(alg,nullptr,BCRYPT_RSAPUBLIC_BLOB,&key,(PUCHAR)blob.data(),ULONG(blob.size()),0);
    if(rc>=0){
        BCRYPT_PKCS1_PADDING_INFO info{BCRYPT_SHA256_ALGORITHM};
        rc=BCryptVerifySignature(key,&info,(PUCHAR)digest.data(),32,(PUCHAR)sig.data(),ULONG(sig.size()),BCRYPT_PAD_PKCS1);
        BCryptDestroyKey(key);
    }
    BCryptCloseAlgorithmProvider(alg,0);
    require(rc>=0);
    auto doc=J::parse(payload);
    S tag=doc.at("tag");
    require(tag.size()>1&&tag.size()<40&&tag[0]=='v'&&tag.find_first_not_of("v0123456789.-")==S::npos);
    require(doc.at("build").is_number_integer()&&doc.at("sha256").get<S>().size()==64);
    return doc;
}

struct Http {
    HINTERNET h;
    explicit Http(HINTERNET value):h(value){require(h!=nullptr);}
    ~Http(){WinHttpCloseHandle(h);}
};
inline S get(const wchar_t* host,const W& path,size_t limit){
    Http session(WinHttpOpen(L"Vetra-Updater/1",WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,nullptr,nullptr,0));
    WinHttpSetTimeouts(session.h,10000,15000,20000,45000);
    Http conn(WinHttpConnect(session.h,host,INTERNET_DEFAULT_HTTPS_PORT,0));
    Http request(WinHttpOpenRequest(conn.h,L"GET",path.c_str(),nullptr,nullptr,nullptr,WINHTTP_FLAG_SECURE|WINHTTP_FLAG_REFRESH));
    DWORD policy=WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
    require(WinHttpSetOption(request.h,WINHTTP_OPTION_REDIRECT_POLICY,&policy,sizeof(policy)));
    require(WinHttpSendRequest(request.h,nullptr,0,nullptr,0,0,0)&&WinHttpReceiveResponse(request.h,nullptr));
    DWORD status=0,size=sizeof(status);
    require(WinHttpQueryHeaders(request.h,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,nullptr,&status,&size,nullptr)&&status==200);
    S result;
    char buf[32768];
    for(;;){
        DWORD bytes=0;
        require(WinHttpReadData(request.h,buf,sizeof(buf),&bytes));
        if(!bytes)return result;
        require(result.size()+bytes<=limit);
        result.append(buf,bytes);
    }
}
inline S read(const fs::path& file,size_t max){
    auto size=fs::file_size(file);require(size>0&&size<=max);
    S data(size,0);
    std::ifstream in(file,std::ios::binary);
    require(bool(in.read(data.data(),size)));return data;
}
inline void write(const fs::path& file,const S& data){
    auto tmp=file;tmp+=L".partial";
    std::ofstream out(tmp,std::ios::binary|std::ios::trunc);
    out.write(data.data(),data.size());out.close();require(bool(out));
    require(MoveFileExW(tmp.c_str(),file.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH));
}
inline bool newer(const J& doc,int version){return doc.at("build").get<int>()>version;}
inline bool cached(const fs::path& stage,int version){
    try{
        auto doc=verify(read(stage/L"ready.json",16384));
        return newer(doc,version)&&hexHash(read(stage/L"update.zip",maxZip))==doc.at("sha256").get<S>();
    }catch(...){return false;}
}
inline bool check(const fs::path& stage,int version=build){
    if(cached(stage,version))return true;
    S manifest=get(L"raw.githubusercontent.com",L"/Halva212/Vetra/main/channel.json",16384);
    auto doc=verify(manifest);
    if(!newer(doc,version))return false;
    S tag=doc.at("tag");
    auto data=get(L"github.com",L"/Halva212/Vetra/releases/download/"+W(tag.begin(),tag.end())+L"/Vetra-Windows-x64.zip",maxZip);
    require(hexHash(data)==doc.at("sha256").get<S>());
    fs::create_directories(stage);
    write(stage/L"update.zip",data);
    write(stage/L"ready.json",manifest);
    return true;
}
inline bool run(const fs::path& exe,const W& args,bool wait){
    W line=L"\""+exe.wstring()+L"\" "+args;
    STARTUPINFOW si{sizeof(si)};PROCESS_INFORMATION pi{};
    if(!CreateProcessW(exe.c_str(),line.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,
                       exe.parent_path().c_str(),&si,&pi))return false;
    CloseHandle(pi.hThread);
    DWORD code=0;
    if(wait){
        WaitForSingleObject(pi.hProcess,INFINITE);
        if(!GetExitCodeProcess(pi.hProcess,&code))code=1;
    }
    CloseHandle(pi.hProcess);return code==0;
}
inline bool normalDirectory(const fs::path& path){
    auto attr=GetFileAttributesW(path.c_str());
    return attr!=INVALID_FILE_ATTRIBUTES&&(attr&FILE_ATTRIBUTE_DIRECTORY)&&!(attr&FILE_ATTRIBUTE_REPARSE_POINT);
}
inline void install(const fs::path& dir,const fs::path& stage,int version=build){
    require(normalDirectory(stage)&&cached(stage,version));
    auto dest=stage/L"unpacked";
    auto previous=dir/L".vetra-previous";
    fs::create_directories(dest);fs::create_directories(previous);
    require(normalDirectory(dest)&&normalDirectory(previous));
    wchar_t system[MAX_PATH]{};
    require(GetSystemDirectoryW(system,MAX_PATH)!=0);
    auto archive=stage/L"update.zip";
    HANDLE hold=CreateFileW(archive.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
    require(hold!=INVALID_HANDLE_VALUE);
    bool ok=false;
    try{
        ok=cached(stage,version)&&run(fs::path(system)/L"tar.exe",L"-xf \""+archive.wstring()+L"\" -C \""+dest.wstring()+L"\"",true);
    }catch(...){CloseHandle(hold);throw;}
    CloseHandle(hold);require(ok);
    const auto source=dest/L"Vetra";
    require(normalDirectory(source));
    const std::vector<fs::path> files={
        L"README.md",L"preview.png",L"JSON-LICENSE.txt",L"WebView2-LICENSE.txt",
        L"docs/conjure.txt",L"docs/libevent.txt",L"docs/lyrebird.txt",L"docs/openssl.txt",
        L"docs/tor.txt",L"docs/zlib.txt",L"tor/tor.exe",L"Vetra.exe"};
    for(auto& path:files){
        auto target=dir/path,backup=previous/path;
        fs::create_directories(target.parent_path());fs::create_directories(backup.parent_path());
        require(normalDirectory(target.parent_path())&&normalDirectory(backup.parent_path()));
        require(fs::is_regular_file(source/path)&&fs::file_size(source/path)>0);
        if(fs::exists(target))require(fs::is_regular_file(target)&&CopyFileW(target.c_str(),backup.c_str(),FALSE));
        else if(fs::exists(backup))fs::remove(backup);
    }
    size_t done=0;
    for(auto& path:files){
        if(!MoveFileExW((source/path).c_str(),(dir/path).c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)){
            while(done){
                auto prev=files[--done];
                if(fs::exists(previous/prev))CopyFileW((previous/prev).c_str(),(dir/prev).c_str(),FALSE);
                else DeleteFileW((dir/prev).c_str());
            }
            throw std::runtime_error("rollback");
        }
        ++done;
    }
    DeleteFileW((stage/L"ready.json").c_str());
    DeleteFileW(archive.c_str());
}
inline fs::path stagePath(const fs::path& dir){return dir/L".vetra-update";}
inline void onExit(const fs::path& exe){
    auto dir=exe.parent_path();
    std::error_code ec;
    if(!fs::exists(stagePath(dir)/L"ready.json",ec))return;
    auto helper=dir/L".VetraApply.exe";
    if(CopyFileW(exe.c_str(),helper.c_str(),FALSE))
        run(helper,L"--apply-update "+std::to_wstring(GetCurrentProcessId()),false);
}
inline int apply(const fs::path& helper,DWORD pid){
    if(helper.filename()!=L".VetraApply.exe"||!pid)return 2;
    HANDLE parent=OpenProcess(SYNCHRONIZE,FALSE,pid);
    if(parent){
        auto result=WaitForSingleObject(parent,30000);
        CloseHandle(parent);
        if(result!=WAIT_OBJECT_0)return 3;
    }
    // Both names are held for the entire swap. A live session defers installation.
    HANDLE normal=CreateMutex(nullptr,FALSE,L"Local\\VetraBrowser");
    if(!normal||GetLastError()==ERROR_ALREADY_EXISTS)return 4;
    HANDLE torWindow=CreateMutex(nullptr,FALSE,L"Local\\VetraTor");
    if(!torWindow||GetLastError()==ERROR_ALREADY_EXISTS)return 4;
    auto dir=helper.parent_path();
    try{install(dir,stagePath(dir));return 0;}
    catch(...){return 1;}
}
}

