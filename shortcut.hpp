#pragma once
#include <shlobj.h>
#include <filesystem>
#include <fstream>
#include <wrl/client.h>
#pragma comment(lib,"uuid.lib")

namespace shortcut {
namespace fs=std::filesystem;
using Microsoft::WRL::ComPtr;

inline bool create(const fs::path& exe,const fs::path& link){
    ComPtr<IShellLinkW> item;
    ComPtr<IPersistFile> file;
    if(FAILED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&item))) ||
       FAILED(item->SetPath(exe.c_str())) ||
       FAILED(item->SetWorkingDirectory(exe.parent_path().c_str())) ||
       FAILED(item->SetIconLocation(exe.c_str(),0)) ||
       FAILED(item->SetDescription(L"Vetra")) ||
       FAILED(item.As(&file)))return false;
    auto tmp=link;
    tmp+=L".tmp.lnk";
    if(GetFileAttributesW(tmp.c_str())!=INVALID_FILE_ATTRIBUTES || FAILED(file->Save(tmp.c_str(),TRUE)))return false;
    if(MoveFileW(tmp.c_str(),link.c_str()))return true;
    DeleteFileW(tmp.c_str());
    return false;
}

template<class Ask>
inline bool offer(const fs::path& home,const fs::path& desktop,const fs::path& exe,Ask ask){
    auto link=desktop/L"Vetra.lnk";
    auto marker=home/L"shortcut-choice.txt";
    std::error_code ec;
    if(fs::exists(link,ec)||ec)return true;
    auto path=exe.u8string();
    std::string target(path.begin(),path.end()),previous;
    std::ifstream in(marker,std::ios::binary);
    std::getline(in,previous);in.close();
    if(previous==target)return true;
    int answer=ask();
    if(answer==IDYES&&!create(exe,link))return false;
    if(answer==IDYES||answer==IDNO)std::ofstream(marker,std::ios::binary)<<target;
    return true;
}

inline void prompt(HWND owner,const fs::path& home,const fs::path& exe){
    PWSTR raw=nullptr;
    if(FAILED(SHGetKnownFolderPath(FOLDERID_Desktop,0,nullptr,&raw)))return;
    fs::path desktop(raw);
    CoTaskMemFree(raw);
    if(!offer(home,desktop,exe,[owner](){
        return MessageBoxW(owner,L"Создать ярлык Vetra на рабочем столе?\n\nЯрлык будет запускать браузер из этой папки.",
                           L"Vetra",MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2);
    }))MessageBoxW(owner,L"Не удалось сохранить ярлык. Проверьте доступ к рабочему столу.",
                    L"Vetra",MB_OK|MB_ICONWARNING);
}
}
