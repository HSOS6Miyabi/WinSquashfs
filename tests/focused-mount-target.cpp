// SPDX-License-Identifier: GPL-3.0-only
#include <windows.h>
#include <appmodel.h>
#include <filesystem>
#include <fstream>
#include <cwchar>
int wmain(int argc,wchar_t** argv){
    UINT32 length=0;
    if(GetCurrentPackageFullName(&length,nullptr)!=APPMODEL_ERROR_NO_PACKAGE)return 5;
    if(argc!=3||std::wcscmp(argv[1],L"--mount"))return 2;
    wchar_t path[32768]{};
    auto n=GetModuleFileNameW(nullptr,path,32768);
    if(!n||n>=32768)return 3;
    auto file=std::filesystem::path(path).parent_path()/L"mount-invocation.txt";
    std::ofstream out(file,std::ios::binary|std::ios::trunc);
    const wchar_t bom=0xfeff;
    out.write(reinterpret_cast<const char*>(&bom),sizeof(bom));
    out.write(reinterpret_cast<const char*>(argv[2]),std::wcslen(argv[2])*sizeof(wchar_t));
    return out?0:4;
}
