#pragma once
#include "csv.hpp"
#include <bcrypt.h>
#include <array>
#pragma comment(lib,"bcrypt.lib")

// VTR1 | 16-byte salt | 12-byte nonce | 16-byte tag | AES-GCM ciphertext
class Vault {
    using Bytes=std::array<unsigned char,32>;
    Bytes secret{};
    S salt;
    J entries=J::array();
    fs::path file;
    bool opened=false;
    static void check(NTSTATUS status){
        if(status<0)throw std::runtime_error("crypto");
    }
    static S random(int size){
        S bytes(size,0);
        check(BCryptGenRandom(nullptr,(PUCHAR)bytes.data(),size,BCRYPT_USE_SYSTEM_PREFERRED_RNG));
        return bytes;
    }
    struct Algorithm{
        BCRYPT_ALG_HANDLE h=nullptr;
        Algorithm(LPCWSTR name,ULONG flags=0){check(BCryptOpenAlgorithmProvider(&h,name,nullptr,flags));}
        ~Algorithm(){BCryptCloseAlgorithmProvider(h,0);}
    };
    static Bytes derive(const S& master,const S& value){
        Algorithm alg(BCRYPT_SHA256_ALGORITHM,BCRYPT_ALG_HANDLE_HMAC_FLAG);
        Bytes key{};
        check(BCryptDeriveKeyPBKDF2(alg.h,(PUCHAR)master.data(),ULONG(master.size()),
            (PUCHAR)value.data(),ULONG(value.size()),600000,key.data(),32,0));
        return key;
    }
    static S crypt(bool encrypt,const Bytes& key,S& data,S& nonce,S& tag){
        Algorithm a(BCRYPT_AES_ALGORITHM);
        check(BCryptSetProperty(a.h,BCRYPT_CHAINING_MODE,(PUCHAR)BCRYPT_CHAIN_MODE_GCM,sizeof(BCRYPT_CHAIN_MODE_GCM),0));
        BCRYPT_KEY_HANDLE k=nullptr;
        S out(data.size(),0);
        check(BCryptGenerateSymmetricKey(a.h,&k,nullptr,0,(PUCHAR)key.data(),32,0));
        BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO p;
        BCRYPT_INIT_AUTH_MODE_INFO(p);
        p.pbNonce=(PUCHAR)nonce.data();p.cbNonce=12;
        p.pbTag=(PUCHAR)tag.data();p.cbTag=16;
        ULONG written=0;
        auto fn=encrypt?BCryptEncrypt:BCryptDecrypt;
        auto status=fn(k,(PUCHAR)data.data(),ULONG(data.size()),&p,nullptr,0,(PUCHAR)out.data(),ULONG(out.size()),&written,0);
        BCryptDestroyKey(k);
        if(status<0)SecureZeroMemory(out.data(),out.size());
        check(status);
        return out;
    }
    void persist(const J& rows,const Bytes& key,const S& s){
        S nonce=random(12),tag(16,0),plain=rows.dump();
        if(plain.size()>8388608)throw std::runtime_error("size");
        S encrypted=crypt(true,key,plain,nonce,tag);
        SecureZeroMemory(plain.data(),plain.size());
        fs::path temp=file;temp+=L".tmp";
        std::ofstream out(temp,std::ios::binary);
        out<<"VTR1"<<s<<nonce<<tag<<encrypted;out.close();
        if(!out||!MoveFileExW(temp.c_str(),file.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))
            throw std::runtime_error("write");
    }
public:
    void init(fs::path p){file=p;}
    bool exists() const{return fs::exists(file);}
    void lock(){
        SecureZeroMemory(secret.data(),secret.size());
        for(auto& row:entries){
            auto& pwd=row.at("password").get_ref<S&>();SecureZeroMemory(pwd.data(),pwd.size());
        }
        entries.clear();opened=false;
    }
    ~Vault(){lock();}
    bool isOpen() const{return opened;}
    size_t importCsv(S& input){
        if(!opened)throw std::runtime_error("locked");
        auto rows=entries;
        std::set<std::pair<S,S>> known;
        for(auto& row:entries)known.emplace(row.at("site").get<S>(),row.at("login").get<S>());
        for(auto& row:parsePasswords(input))
            if(known.emplace(row.at("site").get<S>(),row.at("login").get<S>()).second)rows.push_back(std::move(row));
        auto count=rows.size()-entries.size();
        if(count){persist(rows,secret,salt);entries.swap(rows);}
        return count;
    }
    J action(J& msg){
        S op=msg.at("op");
        if(op=="lock")lock();
        else if(op=="open"||op=="create"||op=="change"){
            auto& master=msg.at("key").get_ref<S&>();
            if(op=="open"){
                lock();
                if(fs::file_size(file)>8388656)throw std::runtime_error("size");
                std::ifstream in(file,std::ios::binary);
                S raw((std::istreambuf_iterator<char>(in)),{});
                if(raw.size()<50||!raw.starts_with("VTR1"))throw std::runtime_error("format");
                salt=raw.substr(4,16);
                auto nonce=raw.substr(20,12),tag=raw.substr(32,16),data=raw.substr(48);
                auto key=derive(master,salt);
                auto plain=crypt(false,key,data,nonce,tag);
                entries=J::parse(plain);
                SecureZeroMemory(plain.data(),plain.size());
                secret=key;SecureZeroMemory(key.data(),key.size());opened=true;
            }else{
                if((op=="change"&&!opened)||(op=="create"&&exists())||master.size()<12)throw std::runtime_error("invalid");
                auto s=random(16);
                auto key=derive(master,s);
                persist(entries,key,s);secret=key;salt=s;opened=true;
                SecureZeroMemory(key.data(),key.size());
            }
            SecureZeroMemory(master.data(),master.size());
        }else if(opened){
            if(op=="show")return {{"reveal",entries.at(msg.at("index").get<size_t>()).at("password")}};
            if(op=="add"||op=="delete"){
                J rows=entries;
                if(op=="add"){
                    for(auto field:{"site","login","password"})if(!msg.at(field).is_string())throw std::runtime_error("format");
                    rows.push_back({{"site",msg.at("site")},{"login",msg.at("login")},{"password",msg.at("password")}});
                }else{
                    size_t i=msg.at("index");rows.at(i);rows.erase(i);
                }
                persist(rows,secret,salt);entries.swap(rows);
            }
        }
        J list=J::array();
        for(auto& row:entries)list.push_back({{"site",row.at("site")},{"login",row.at("login")}});
        return {{"vault",list},{"unlocked",opened},{"exists",exists()}};
    }
};
