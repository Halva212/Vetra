#pragma once
#include <winsqlite/winsqlite3.h>
#include <set>
#include <vector>
#include <fstream>
#include <filesystem>
#include <json.hpp>

namespace fs=std::filesystem;
using J=nlohmann::json;
using S=std::string;
using W=std::wstring;

J readJson(fs::path p){
    std::ifstream in(p,std::ios::binary);
    return J::parse(in,nullptr,false);
}
bool web(const S& url){
    return url.starts_with("https://") || url.starts_with("http://");
}
J importProfiles(fs::path root,bool firefox){
    J result={{"marks",J::array()},{"history",J::array()},{"errors",0}};
    std::set<S> seen;
    auto add=[&](S key,S url,S title){
        if(web(url)&&seen.insert(key+url).second && result[key].size()<10000)
            result[key].push_back({{"url",url},{"title",title.empty()?url:title}});
    };
    auto query=[&](fs::path p,S key,const char* sql){
        sqlite3* db=nullptr;
        auto name=p.u8string();
        int rc=sqlite3_open_v2(reinterpret_cast<const char*>(name.c_str()),&db,SQLITE_OPEN_READONLY,nullptr);
        sqlite3_stmt* stmt=nullptr;
        if(!rc) rc=sqlite3_prepare_v2(db,sql,-1,&stmt,nullptr);
        if(!rc){
            while((rc=sqlite3_step(stmt))==SQLITE_ROW){
                auto col=[&](int i)->S{auto t=sqlite3_column_text(stmt,i);return t?(const char*)t:"";};
                add(key,col(0),col(1));
            }
        }
        if(rc!=SQLITE_DONE) result["errors"]=result["errors"].get<int>()+1;
        sqlite3_finalize(stmt);
        sqlite3_close(db);
    };
    std::error_code ec;
    std::vector<fs::path> dirs;
    if(!firefox&&(fs::exists(root/"Bookmarks")||fs::exists(root/"History")))dirs.push_back(root);
    for(auto& d:fs::directory_iterator(root,ec))dirs.push_back(d.path());
    for(auto& dir:dirs){
        if(firefox){
            auto p=dir/"places.sqlite";
            if(!fs::exists(p))continue;
            query(p,"marks","SELECT p.url,b.title FROM moz_bookmarks b JOIN moz_places p ON b.fk=p.id WHERE b.type=1 ORDER BY b.dateAdded DESC LIMIT 10000");
            query(p,"history","SELECT url,title FROM moz_places WHERE last_visit_date IS NOT NULL AND hidden=0 ORDER BY last_visit_date DESC LIMIT 10000");
        }else if(dir==root||dir.filename()==L"Default"||dir.filename().wstring().starts_with(L"Profile ")){
            if(fs::exists(dir/"Bookmarks")){
                auto doc=readJson(dir/"Bookmarks");
                auto walk=[&](auto& self,const J& node)->void{
                    if(!node.is_object())return;
                    if(node.contains("url"))add("marks",node.at("url"),node.value("name",""));
                    if(node.contains("children"))for(auto& i:node.at("children"))self(self,i);
                };
                if(doc.contains("roots"))for(auto& i:doc["roots"])walk(walk,i);
                else result["errors"]=result["errors"].get<int>()+1;
            }
            if(fs::exists(dir/"History"))query(dir/"History","history","SELECT url,title FROM urls WHERE hidden=0 ORDER BY last_visit_time DESC LIMIT 10000");
        }
    }
    return result;
}
