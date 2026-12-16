#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "import.hpp"
#include "defaults.hpp"
#include "updates.hpp"
#include <cassert>
#include <iostream>

int main(int argc,char** argv){
    using namespace updates;
    assert(defaults::urlArgument(L"\"Vetra.exe\" --url \"https://example.org/a?x=1&b=2\"")==L"https://example.org/a?x=1&b=2");
    assert(defaults::urlArgument(L"Vetra.exe --url \"http://example.org/\"")==L"http://example.org/");
    assert(defaults::urlArgument(L"Vetra.exe --url file:///test").empty());
    assert(defaults::urlArgument(L"Vetra.exe --url \"https://example.org\" --tor").empty());
    W branch=L"Software\\VetraTest-"+std::to_wstring(GetCurrentProcessId());
    HKEY test=nullptr;
    DWORD disposition=0;
    require(RegCreateKeyExW(HKEY_CURRENT_USER,branch.c_str(),0,nullptr,REG_OPTION_NON_VOLATILE,KEY_ALL_ACCESS,nullptr,&test,&disposition)==ERROR_SUCCESS);
    require(disposition==REG_CREATED_NEW_KEY);
    bool registered=defaults::registerApp(L"C:\\Тест папка\\Vetra.exe",test);
    auto value=[&](LPCWSTR key,LPCWSTR entry){
        wchar_t buf[512]{};DWORD bytes=sizeof(buf);
        RegGetValueW(test,key,entry,RRF_RT_REG_SZ,nullptr,buf,&bytes);
        return W(buf);
    };
    W caps=value(L"Software\\RegisteredApplications",L"Vetra");
    auto command=value(L"Software\\Classes\\Vetra.URL\\shell\\open\\command",nullptr);
    bool paths=value((caps+L"\\URLAssociations").c_str(),L"http")==L"Vetra.URL" &&
               value((caps+L"\\URLAssociations").c_str(),L"https")==L"Vetra.URL";
    RegCloseKey(test);
    RegDeleteTreeW(HKEY_CURRENT_USER,branch.c_str());
    require(registered&&paths&&command==L"\"C:\\Тест папка\\Vetra.exe\" --url \"%1\"");
    std::cout<<"Protocol handler passed\n";
    if(argc==1)return 0;
    if(S(argv[1])=="signature"){
        auto signedDoc=verify(read("channel.json",16384));
        require(signedDoc.at("build").get<int>()==build);
        std::cout<<"Signed update channel verified\n";
        return 0;
    }
    auto folder=fs::absolute("obj")/("upgrade-"+std::to_string(GetCurrentProcessId()));
    require(fs::create_directory(folder));
    auto stage=stagePath(folder);
    fs::create_directory(stage);
    if(S(argv[1])=="online"){
        require(!check(stage,build));
        require(check(stage,build-1));
    }else{
        fs::copy_file("Vetra-Windows-x64.zip",stage/"update.zip");
        fs::copy_file(argv[1],stage/"ready.json");
    }
    require(cached(stage,build-1)&&!cached(stage,build));
    auto signedText=read(stage/"ready.json",16384);
    auto doc=J::parse(signedText);
    auto sig=doc.at("signature").get<S>();sig[0]=sig[0]=='A'?'B':'A';doc["signature"]=sig;
    write(stage/"ready.json",doc.dump());require(!cached(stage,build-1));
    write(stage/"ready.json",signedText);
    auto bytes=read(stage/"update.zip",maxZip);
    bytes[50]^=1;write(stage/"update.zip",bytes);
    require(!cached(stage,build-1));bytes[50]^=1;write(stage/"update.zip",bytes);
    std::cout<<"Signature, corruption and downgrade checks passed\n";
    std::vector<fs::path> profile={"library.json","vault.vtr","Web/Default/Cookies","TorWindow/library.json","shortcut-choice.txt"};
    for(auto& f:profile){fs::create_directories((folder/f).parent_path());write(folder/f,"user fixture");}
    write(folder/"Vetra.exe","old binary");write(folder/"README.md","old documentation");
    HANDLE busy=CreateFileW((folder/"Vetra.exe").c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
    require(busy!=INVALID_HANDLE_VALUE);
    bool failed=false;
    try{install(folder,stage,build-1);}catch(...){failed=true;}
    CloseHandle(busy);
    require(failed&&read(folder/"README.md",100)=="old documentation"&&read(folder/"Vetra.exe",100)=="old binary");
    install(folder,stage,build-1);
    require(read(folder/".vetra-previous/Vetra.exe",100)=="old binary");
    require(read(folder/"Vetra.exe",maxZip).starts_with("MZ"));
    require(fs::exists(folder/"tor/tor.exe"));
    for(auto& f:profile)require(read(folder/f,100)=="user fixture");
    std::cout<<"Rollback, installation and profile preservation passed\n";
}

