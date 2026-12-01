// SPDX-License-Identifier: GPL-3.0-only
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {
constexpr CLSID MountClass={0x85452db8,0xbebe,0x4aa8,{0x8f,0xef,0x91,0xae,0x43,0x3c,0x5e,0x76}};
template<class T>struct Ptr {
    T* ptr=nullptr;
    Ptr()=default;
    Ptr(const Ptr&)=delete;
    Ptr& operator=(const Ptr&)=delete;
    ~Ptr(){if(ptr)ptr->Release();}
};
struct Module {HMODULE value=nullptr;~Module(){if(value)FreeLibrary(value);}};
struct Apartment {~Apartment(){CoUninitialize();}};
struct Text {PWSTR value=nullptr;~Text(){CoTaskMemFree(value);}};
void check(HRESULT hr,const char* action){
    if(FAILED(hr)){
        std::cerr<<action<<" HRESULT=0x"<<std::hex<<static_cast<unsigned long>(hr)<<'\n';
        throw std::runtime_error(action);
    }
}
void item_array(const wchar_t* path,Ptr<IShellItemArray>& items){
    Ptr<IShellItem> item;
    check(SHCreateItemFromParsingName(path,nullptr,IID_IShellItem,reinterpret_cast<void**>(&item.ptr)),"SHCreateItemFromParsingName");
    check(SHCreateShellItemArrayFromShellItem(item.ptr,IID_IShellItemArray,reinterpret_cast<void**>(&items.ptr)),"SHCreateShellItemArrayFromShellItem");
}
void state(IExplorerCommand* command,IShellItemArray* items,EXPCMDSTATE expected){
    EXPCMDSTATE actual=ECS_DISABLED;
    check(command->GetState(items,TRUE,&actual),"GetState");
    if(actual!=expected)throw std::runtime_error("Unexpected Explorer command state");
}
}

int wmain(int argc,wchar_t** argv){
    try{
        if(argc!=6)throw std::runtime_error("Usage: modern-mount-test dll|disabled|package|invoke DLL IMAGE FILE DIRECTORY");
        check(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED),"CoInitializeEx");Apartment apartment;
        std::wstring_view mode=argv[1];
        Module module;Ptr<IClassFactory> factory;Ptr<IExplorerCommand> command;
        if(mode==L"package"||mode==L"invoke"){
            check(CoCreateInstance(MountClass,nullptr,CLSCTX_LOCAL_SERVER|CLSCTX_INPROC_SERVER,IID_IExplorerCommand,
                  reinterpret_cast<void**>(&command.ptr)),"Activate registered MSIX Explorer command");
        }else if(mode==L"dll"||mode==L"disabled"){
            module.value=LoadLibraryW(argv[2]);if(!module.value)throw std::runtime_error("LoadLibraryW");
            using FactoryProc=HRESULT (WINAPI*)(REFCLSID,REFIID,void**);
            auto get=reinterpret_cast<FactoryProc>(GetProcAddress(module.value,"DllGetClassObject"));
            if(!get)throw std::runtime_error("DllGetClassObject export");
            check(get(MountClass,IID_IClassFactory,reinterpret_cast<void**>(&factory.ptr)),"DllGetClassObject");
            check(factory.ptr->CreateInstance(nullptr,IID_IExplorerCommand,reinterpret_cast<void**>(&command.ptr)),"CreateInstance");
        }else throw std::runtime_error("Unknown test mode");
        Ptr<IShellItemArray> image,other,directory;
        item_array(argv[3],image);item_array(argv[4],other);item_array(argv[5],directory);
        state(command.ptr,image.ptr,mode==L"disabled"?ECS_HIDDEN:ECS_ENABLED);
        state(command.ptr,other.ptr,ECS_HIDDEN);
        state(command.ptr,directory.ptr,ECS_HIDDEN);
        state(command.ptr,nullptr,ECS_HIDDEN);
        if(SUCCEEDED(command.ptr->Invoke(other.ptr,nullptr)))throw std::runtime_error("Unsupported file was accepted");
        if(mode==L"disabled"){
            if(SUCCEEDED(command.ptr->Invoke(image.ptr,nullptr)))throw std::runtime_error("Disabled command was invoked");
        }else{
            Text title,icon;
            check(command.ptr->GetTitle(image.ptr,&title.value),"GetTitle");
            check(command.ptr->GetIcon(image.ptr,&icon.value),"GetIcon");
            if(!title.value||!icon.value||std::wstring_view(title.value).find(L"WinArchiveFSPro")==std::wstring_view::npos||
                std::wstring_view(icon.value).find(L"app-icon.ico")==std::wstring_view::npos)throw std::runtime_error("Invalid command title or icon");
            GUID canonical{};check(command.ptr->GetCanonicalName(&canonical),"GetCanonicalName");
            if(!IsEqualGUID(canonical,MountClass))throw std::runtime_error("Wrong canonical command GUID");
            EXPCMDFLAGS flags{};check(command.ptr->GetFlags(&flags),"GetFlags");
            if(flags!=ECF_DEFAULT)throw std::runtime_error("Unexpected Explorer command flags");
            if(mode==L"invoke")check(command.ptr->Invoke(image.ptr,nullptr),"Invoke registered Mount command");
        }
        std::wcout<<L"PASS Windows 11 Explorer command "<<mode<<L'\n';
        return 0;
    }catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
