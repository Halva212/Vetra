#include <windows.h>
#include "shortcut.hpp"
#include <cassert>
#include <iostream>

int main(){
    namespace fs=std::filesystem;
    assert(SUCCEEDED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED)));
    auto folder=fs::temp_directory_path()/("Vetra-shortcut-"+std::to_string(GetCurrentProcessId()));
    assert(fs::create_directory(folder));
    auto link=folder/L"Vetra.lnk";
    auto exe=fs::absolute(L"Vetra.exe");
    int prompts=0;
    auto yes=[&](){++prompts;return IDYES;};
    assert(shortcut::offer(folder,folder,exe,[&](){++prompts;return IDNO;}));
    assert(shortcut::offer(folder,folder,exe,yes));
    assert(prompts==1&&!fs::exists(link));
    fs::remove(folder/"shortcut-choice.txt");
    assert(shortcut::offer(folder,folder,exe,yes));
    assert(prompts==2&&fs::exists(link));
    assert(shortcut::offer(folder,folder,folder/"other.exe",yes));
    assert(prompts==2);
    {
        shortcut::ComPtr<IShellLinkW> item;
        shortcut::ComPtr<IPersistFile> file;
        assert(SUCCEEDED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&item))));
        assert(SUCCEEDED(item.As(&file))&&SUCCEEDED(file->Load(link.c_str(),STGM_READ)));
        wchar_t value[MAX_PATH]{};
        int index=-1;
        assert(SUCCEEDED(item->GetPath(value,MAX_PATH,nullptr,SLGP_RAWPATH))&&fs::equivalent(exe,value));
        assert(SUCCEEDED(item->GetIconLocation(value,MAX_PATH,&index))&&index==0&&fs::equivalent(exe,value));
        assert(SUCCEEDED(item->GetWorkingDirectory(value,MAX_PATH))&&fs::equivalent(exe.parent_path(),value));
    }
    fs::remove(link);fs::remove(folder/"shortcut-choice.txt");fs::remove(folder);
    CoUninitialize();
    std::cout<<"Shortcut checks passed\n";
}
