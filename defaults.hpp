#pragma once
#include <shellapi.h>
#include <shlobj.h>

namespace defaults {
inline bool registerApp(const W& exe,HKEY hive=HKEY_CURRENT_USER){
    const W root=L"Software\\Clients\\StartMenuInternet\\Vetra";
    const W caps=root+L"\\Capabilities";
    const W cls=L"Software\\Classes\\Vetra.URL";
    const W icon=L"\""+exe+L"\",0";
    const W open=L"\""+exe+L"\" --url \"%1\"";
    auto write=[&](const W& key,const wchar_t* name,const W& value){
        return RegSetKeyValueW(hive,key.c_str(),name,REG_SZ,value.c_str(),
                               DWORD((value.size()+1)*sizeof(wchar_t)))==ERROR_SUCCESS;
    };
    return write(cls,nullptr,L"Vetra URL")&&write(cls,L"URL Protocol",L"")&&
        write(cls+L"\\DefaultIcon",nullptr,icon)&&
        write(cls+L"\\shell\\open\\command",nullptr,open)&&
        write(root,nullptr,L"Vetra")&&write(root+L"\\DefaultIcon",nullptr,icon)&&
        write(root+L"\\shell\\open\\command",nullptr,L"\""+exe+L"\"")&&
        write(caps,L"ApplicationName",L"Vetra")&&
        write(caps,L"ApplicationDescription",L"Браузер Vetra")&&
        write(caps,L"ApplicationIcon",icon)&&
        write(caps+L"\\URLAssociations",L"http",L"Vetra.URL")&&
        write(caps+L"\\URLAssociations",L"https",L"Vetra.URL")&&
        write(caps+L"\\Startmenu",L"StartMenuInternet",L"Vetra")&&
        write(L"Software\\RegisteredApplications",L"Vetra",caps);
}
inline bool validUrl(const W& s){
    return s.size()<=32768&&(s.starts_with(L"https://")||s.starts_with(L"http://"))&&
        s.find_first_of(L"\r\n\t\"")==W::npos&&s.find(L'\0')==W::npos;
}
inline W urlArgument(LPCWSTR command){
    int n=0;auto args=CommandLineToArgvW(command,&n);
    if(!args)return {};
    W s=n==3&&W(args[1])==L"--url"?args[2]:n==2?args[1]:L"";
    LocalFree(args);
    return validUrl(s)?s:W{};
}
inline void offer(HWND owner,const fs::path& home,const fs::path& exe,bool manual=false){
    auto marker=home/L"default-browser-choice.txt";
    std::error_code ec;
    if(!manual&&fs::exists(marker,ec))return;
    if(!manual){
        int answer=MessageBoxW(owner,L"Сделать Vetra браузером по умолчанию?\n\nВ параметрах Windows выберите Vetra для ссылок HTTP и HTTPS. Позже это можно сделать в разделе «Настройки» браузера.",
                                 L"Vetra",MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2);
        if(answer!=IDYES){
            if(answer==IDNO)std::ofstream(marker)<<"declined";
            return;
        }
    }
    if(!registerApp(exe.wstring())){
        MessageBoxW(owner,L"Не удалось зарегистрировать Vetra для текущего пользователя.",L"Vetra",MB_ICONWARNING);
        return;
    }
    SHChangeNotify(SHCNE_ASSOCCHANGED,SHCNF_IDLIST,nullptr,nullptr);
    auto open=[&](LPCWSTR uri){return INT_PTR(ShellExecuteW(owner,L"open",uri,nullptr,nullptr,SW_SHOW))>32;};
    if(open(L"ms-settings:defaultapps?registeredAppUser=Vetra")||open(L"ms-settings:defaultapps"))
        std::ofstream(marker)<<"registered";
    else MessageBoxW(owner,L"Откройте «Параметры → Приложения → Приложения по умолчанию» и выберите Vetra.",L"Vetra",MB_OK);
}
}
