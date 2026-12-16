#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "import.hpp"
#include "vault.hpp"
#include <cassert>
#include <iostream>

int main(){
    auto dir=fs::temp_directory_path()/("VetraTest-"+std::to_string(GetCurrentProcessId()));
    if(!fs::create_directory(dir))return 2;
    auto p=dir/"test.vtr";
    Vault v;v.init(p);
    auto run=[&](J j){return v.action(j);};
    auto rejected=[&](J j){
        try{run(j);return false;}catch(...){return true;}
    };
    S key="Мой длинный ключ 12345",other="A different passphrase",pwd="dummy-secret-value";
    run({{"op","create"},{"key",key}});
    run({{"op","add"},{"site","example.test"},{"login","tester"},{"password",pwd}});
    S csv="name,url,username,password,note\r\nTest,https://example.test,user,\"p,as\"\"s\",x\r\n";
    assert(v.importCsv(csv)==1&&v.importCsv(csv)==0);
    S firefox="\"url\",\"username\",\"password\",\"guid\"\n\"https://site.test\",\"name\",\"пароль\",\"1\"";
    assert(v.importCsv(firefox)==1);
    v.lock();
    assert(rejected({{"op","open"},{"key",other}}));
    auto closed=run({{"op","show"},{"index",0}});
    assert(!closed.contains("reveal")&&!closed.at("unlocked").get<bool>());
    run({{"op","open"},{"key",key}});
    assert(run({{"op","show"},{"index",1}}).at("reveal")=="p,as\"s");
    assert(run({{"op","show"},{"index",2}}).at("reveal")=="пароль");
    assert(run({{"op","show"},{"index",0}}).at("reveal")==pwd);
    run({{"op","change"},{"key",other}});v.lock();
    assert(rejected({{"op","open"},{"key",key}}));
    run({{"op","open"},{"key",other}});
    assert(run({{"op","show"},{"index",0}}).at("reveal")==pwd);
    v.lock();
    std::ifstream in(p,std::ios::binary);
    S raw((std::istreambuf_iterator<char>(in)),{});in.close();
    for(auto& text:{pwd,other,S("tester"),S("example.test")})assert(raw.find(text)==S::npos);
    raw.back()^=1;
    std::ofstream(p,std::ios::binary)<<raw;
    assert(rejected({{"op","open"},{"key",other}}));
    fs::remove(p);fs::remove(dir);
    std::cout<<"Vault checks passed\n";
}
