#pragma once
#include <vector>
#include <algorithm>
#include <cctype>
inline J parsePasswords(S& input){
    if(input.starts_with("\xef\xbb\xbf"))input.erase(0,3);
    J out=J::array();
    std::vector<S> fields,headers;
    S value;bool quoted=false,closed=false;
    size_t site=0,user=0,pass=0;
    auto column=[&](S name){
        auto it=std::find(headers.begin(),headers.end(),name);
        if(it==headers.end())throw std::runtime_error("header");
        return size_t(it-headers.begin());
    };
    for(size_t i=0;i<=input.size();++i){
        char c=i<input.size()?input[i]:'\n';
        if(quoted){
            if(c=='"'){
                if(i+1<input.size()&&input[i+1]=='"'){value+='"';++i;}
                else {quoted=false;closed=true;}
            }else value+=c;
            continue;
        }
        if(c==','||c=='\n'||c=='\r'){
            fields.push_back(std::move(value));value.clear();closed=false;
            if(c==',')continue;
            if(fields.size()==1&&fields.front().empty()){fields.clear();continue;}
            if(headers.empty()){
                headers.swap(fields);
                for(auto& h:headers)for(char& ch:h)ch=char(std::tolower((unsigned char)ch));
                site=column("url");user=column("username");pass=column("password");
            }else{
                if(fields.size()!=headers.size())throw std::runtime_error("row");
                if(!fields[site].empty()&&!fields[pass].empty())
                    out.push_back({{"site",fields[site]},{"login",fields[user]},{"password",fields[pass]}});
                fields.clear();
            }
        }else if(closed)throw std::runtime_error("quote");
        else if(c=='"'&&value.empty())quoted=true;
        else value+=c;
    }
    if(quoted||out.empty())throw std::runtime_error("empty");
    return out;
}
