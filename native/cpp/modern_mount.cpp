// SPDX-License-Identifier: GPL-3.0-only
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shobjidl.h>
#include <shellapi.h>
#include <appmodel.h>
#include <vector>
#include <cstddef>
#include <atomic>
#include <algorithm>
#include <filesystem>
#include <new>
#include <optional>
#include <string>
#include <string_view>
#include "mount_formats.hpp"

namespace {
constexpr CLSID MountClass={0x85452db8,0xbebe,0x4aa8,{0x8f,0xef,0x91,0xae,0x43,0x3c,0x5e,0x76}};
constexpr wchar_t product_key[]=L"Software\\WinArchiveFSPro";
namespace fs=std::filesystem;
std::atomic<long> objects{0},locks{0};

std::optional<std::wstring> read_string(std::wstring const& key,const wchar_t* name,DWORD view){
    DWORD bytes=0,flags=RRF_RT_REG_SZ|view;
    if(RegGetValueW(HKEY_LOCAL_MACHINE,key.c_str(),name,flags,nullptr,nullptr,&bytes)!=ERROR_SUCCESS||
       !bytes||bytes>131072||bytes%sizeof(wchar_t))return {};
    std::wstring value(bytes/sizeof(wchar_t),L'\0');
    if(RegGetValueW(HKEY_LOCAL_MACHINE,key.c_str(),name,flags,nullptr,value.data(),&bytes)!=ERROR_SUCCESS)return {};
    value.resize(bytes/sizeof(wchar_t));
    while(!value.empty()&&value.back()==L'\0')value.pop_back();
    if(value.empty()||value.find(L'\0')!=std::wstring::npos)return {};
    return value;
}
bool equal(std::wstring const& a,std::wstring const& b){
    return CompareStringOrdinal(a.c_str(),-1,b.c_str(),-1,TRUE)==CSTR_EQUAL;
}
std::optional<fs::path> installed_app(std::wstring_view extension={}){
    for(auto view:{RRF_SUBKEY_WOW6464KEY,RRF_SUBKEY_WOW6432KEY}){
        auto dir=read_string(product_key,L"InstallDir",view);
        if(!dir)continue;
        auto exe=fs::path(*dir)/L"app"/L"WinArchiveFSPro.exe";
        if(!exe.is_absolute()||exe.wstring().find(L'"')!=std::wstring::npos)continue;
        if(!extension.empty()){
            const auto key=L"Software\\Classes\\SystemFileAssociations\\"+std::wstring(extension)+L"\\shell\\WinArchiveFSPro.Mount\\command";
            auto registered=read_string(key,nullptr,RRF_SUBKEY_WOW6464KEY);
            if(!registered||!equal(*registered,L"\""+exe.wstring()+L"\" --mount \"%1\""))continue;
        }
        return exe;
    }
    return {};
}
std::wstring supported_extension(fs::path const& path){
    auto ext=path.extension().wstring();
    for(auto candidate:archivefs::mount_extensions)
        if(equal(ext,std::wstring(candidate)))return std::wstring(candidate);
    return {};
}
HRESULT launch(fs::path const& app,fs::path const& selection={}){
    std::wstring command=L"\""+app.wstring()+L"\"";
    if(!selection.empty()){
        auto path=selection.wstring();
        if(path.find(L'"')!=std::wstring::npos)return E_INVALIDARG;
        command+=L" --mount \""+path+L"\"";
    }
    if(command.size()>=32767)return HRESULT_FROM_WIN32(ERROR_FILENAME_EXCED_RANGE);
    auto cwd=app.parent_path();
    STARTUPINFOEXW si{};si.StartupInfo.cb=sizeof(STARTUPINFOW);
    PROCESS_INFORMATION pi{};
    DWORD flags=CREATE_SUSPENDED;
    UINT32 identity_length=0;
    const auto identity=GetCurrentPackageFullName(&identity_length,nullptr);
    std::vector<std::byte> attribute_storage;
    struct AttributeList{
        LPPROC_THREAD_ATTRIBUTE_LIST value=nullptr;
        ~AttributeList(){if(value)DeleteProcThreadAttributeList(value);}
    } attributes;
    DWORD policy=PROCESS_CREATION_DESKTOP_APP_BREAKAWAY_ENABLE_PROCESS_TREE;
    if(identity==ERROR_INSUFFICIENT_BUFFER){
        SIZE_T bytes=0;
        InitializeProcThreadAttributeList(nullptr,1,0,&bytes);
        if(!bytes)return HRESULT_FROM_WIN32(GetLastError());
        attribute_storage.resize(bytes);
        auto list=reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attribute_storage.data());
        if(!InitializeProcThreadAttributeList(list,1,0,&bytes))return HRESULT_FROM_WIN32(GetLastError());
        attributes.value=list;
        if(!UpdateProcThreadAttribute(list,0,PROC_THREAD_ATTRIBUTE_DESKTOP_APP_POLICY,
            &policy,sizeof(policy),nullptr,nullptr))return HRESULT_FROM_WIN32(GetLastError());
        si.StartupInfo.cb=sizeof(si);
        si.lpAttributeList=list;
        flags|=EXTENDED_STARTUPINFO_PRESENT;
    }else if(identity!=APPMODEL_ERROR_NO_PACKAGE){
        return HRESULT_FROM_WIN32(identity);
    }
    if(!CreateProcessW(app.c_str(),command.data(),nullptr,nullptr,FALSE,flags,nullptr,cwd.c_str(),&si.StartupInfo,&pi))
        return HRESULT_FROM_WIN32(GetLastError());
    // The separately installed application uses the normal Win32 filesystem,
    // registry, and WinFsp namespace, independently of the Shell package.
    UINT32 child_identity_length=0;
    auto child_identity=GetPackageFullName(pi.hProcess,&child_identity_length,nullptr);
    HRESULT hr=S_OK;
    if(child_identity!=APPMODEL_ERROR_NO_PACKAGE){
        hr=child_identity==ERROR_INSUFFICIENT_BUFFER?E_UNEXPECTED:HRESULT_FROM_WIN32(child_identity);
        TerminateProcess(pi.hProcess,1);
    }else if(ResumeThread(pi.hThread)==static_cast<DWORD>(-1)){
        hr=HRESULT_FROM_WIN32(GetLastError());
        TerminateProcess(pi.hProcess,1);
    }
    CloseHandle(pi.hThread);CloseHandle(pi.hProcess);return hr;
}
#ifndef ARCHIVEFS_EXPLORER_HOST
template<class T>struct ComPtr{
    T* ptr=nullptr;
    ~ComPtr(){if(ptr)ptr->Release();}
};
struct ShellString{
    PWSTR ptr=nullptr;
    ~ShellString(){CoTaskMemFree(ptr);}
};
std::optional<fs::path> selected_path(IShellItemArray* items,bool may_be_slow,bool& pending){
    pending=false;
    DWORD count=0;
    if(!items||FAILED(items->GetCount(&count))||count!=1)return {};
    ComPtr<IShellItem> item;
    if(FAILED(items->GetItemAt(0,&item.ptr))||!item.ptr)return {};
    SFGAOF attrs=0;
    if(FAILED(item.ptr->GetAttributes(SFGAO_FILESYSTEM|SFGAO_FOLDER,&attrs))||
       !(attrs&SFGAO_FILESYSTEM))return {};
    ShellString name;
    if(FAILED(item.ptr->GetDisplayName(SIGDN_FILESYSPATH,&name.ptr))||!name.ptr)return {};
    fs::path path(name.ptr);
    if(!path.is_absolute()||supported_extension(path).empty())return {};
    // ZIP and other archive handlers can expose a regular file as a Shell folder.
    // Distinguish those objects from actual filesystem directories.
    if(attrs&SFGAO_FOLDER){
        if(!may_be_slow){pending=true;return {};}
        DWORD attributes=GetFileAttributesW(path.c_str());
        if(attributes==INVALID_FILE_ATTRIBUTES||(attributes&FILE_ATTRIBUTE_DIRECTORY))return {};
    }
    return path;
}
HRESULT duplicate(std::wstring_view value,PWSTR* out){
    if(!out)return E_POINTER;*out=nullptr;
    auto bytes=(value.size()+1)*sizeof(wchar_t);
    auto p=static_cast<PWSTR>(CoTaskMemAlloc(bytes));
    if(!p)return E_OUTOFMEMORY;
    std::copy(value.begin(),value.end(),p);p[value.size()]=L'\0';*out=p;return S_OK;
}
bool chinese(){
    for(auto view:{RRF_SUBKEY_WOW6464KEY,RRF_SUBKEY_WOW6432KEY}){
        DWORD language=0,size=sizeof(language);
        if(RegGetValueW(HKEY_LOCAL_MACHINE,product_key,L"InstallerLanguage",RRF_RT_REG_DWORD|view,
            nullptr,&language,&size)==ERROR_SUCCESS)return language==2052;
    }
    return PRIMARYLANGID(GetUserDefaultUILanguage())==LANG_CHINESE;
}
class MountCommand final:public IExplorerCommand{
    std::atomic<ULONG> refs{1};
public:
    MountCommand(){++objects;}
    ~MountCommand(){--objects;}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid,void** out)override{
        if(!out)return E_POINTER;*out=nullptr;
        if(!IsEqualIID(iid,IID_IUnknown)&&!IsEqualIID(iid,IID_IExplorerCommand))return E_NOINTERFACE;
        *out=static_cast<IExplorerCommand*>(this);AddRef();return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef()override{return ++refs;}
    ULONG STDMETHODCALLTYPE Release()override{auto n=--refs;if(!n)delete this;return n;}
    HRESULT STDMETHODCALLTYPE GetTitle(IShellItemArray*,PWSTR* out)override{
        return duplicate(chinese()?L"挂载（WinArchiveFSPro）":L"Mount (WinArchiveFSPro)",out);
    }
    HRESULT STDMETHODCALLTYPE GetIcon(IShellItemArray*,PWSTR* out)override{
        if(!out)return E_POINTER;*out=nullptr;
        try{auto app=installed_app();if(!app)return E_FAIL;
            return duplicate(L"\""+(app->parent_path()/L"Assets"/L"app-icon.ico").wstring()+L"\",0",out);
        }catch(...){return E_FAIL;}
    }
    HRESULT STDMETHODCALLTYPE GetToolTip(IShellItemArray*,PWSTR* out)override{
        return duplicate(chinese()?L"将存档挂载为只读驱动器":L"Mount the archive as a read-only drive",out);
    }
    HRESULT STDMETHODCALLTYPE GetCanonicalName(GUID* out)override{
        if(!out)return E_POINTER;*out=MountClass;return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetState(IShellItemArray* items,BOOL may_be_slow,EXPCMDSTATE* state)override{
        if(!state)return E_POINTER;*state=ECS_HIDDEN;
        try{
            bool pending=false;
            auto path=selected_path(items,may_be_slow!=FALSE,pending);
            if(pending)return E_PENDING;
            if(path&&installed_app(supported_extension(*path)))*state=ECS_ENABLED;
        }catch(...){return E_FAIL;}
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Invoke(IShellItemArray* items,IBindCtx*)override{
        try{bool pending=false;auto path=selected_path(items,true,pending);if(!path)return E_INVALIDARG;
            auto app=installed_app(supported_extension(*path));
            return app?launch(*app,*path):HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
        }catch(...){return E_FAIL;}
    }
    HRESULT STDMETHODCALLTYPE GetFlags(EXPCMDFLAGS* flags)override{
        if(!flags)return E_POINTER;*flags=ECF_DEFAULT;return S_OK;
    }
    HRESULT STDMETHODCALLTYPE EnumSubCommands(IEnumExplorerCommand** out)override{
        if(!out)return E_POINTER;*out=nullptr;return E_NOTIMPL;
    }
};
class Factory final:public IClassFactory{
    std::atomic<ULONG> refs{1};
public:
    Factory(){++objects;}~Factory(){--objects;}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid,void** out)override{
        if(!out)return E_POINTER;*out=nullptr;
        if(!IsEqualIID(iid,IID_IUnknown)&&!IsEqualIID(iid,IID_IClassFactory))return E_NOINTERFACE;
        *out=static_cast<IClassFactory*>(this);AddRef();return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef()override{return ++refs;}
    ULONG STDMETHODCALLTYPE Release()override{auto n=--refs;if(!n)delete this;return n;}
    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown* outer,REFIID iid,void** out)override{
        if(!out)return E_POINTER;*out=nullptr;if(outer)return CLASS_E_NOAGGREGATION;
        auto p=new(std::nothrow) MountCommand;if(!p)return E_OUTOFMEMORY;
        auto hr=p->QueryInterface(iid,out);p->Release();return hr;
    }
    HRESULT STDMETHODCALLTYPE LockServer(BOOL lock)override{if(lock)++locks;else --locks;return S_OK;}
};
#endif
}

#ifdef ARCHIVEFS_EXPLORER_HOST
int WINAPI wWinMain(HINSTANCE,HINSTANCE,PWSTR,int){
    try{auto app=installed_app();return app&&SUCCEEDED(launch(*app))?0:1;}catch(...){return 1;}
}
#else
#ifdef _MSC_VER
#define EXPORT
#define DllCanUnloadNow ArchiveFsModernDllCanUnloadNow
#define DllGetClassObject ArchiveFsModernDllGetClassObject
#else
#define EXPORT __declspec(dllexport)
#endif
extern "C" EXPORT HRESULT WINAPI DllCanUnloadNow(){
    return objects.load()==0&&locks.load()==0?S_OK:S_FALSE;
}
extern "C" EXPORT HRESULT WINAPI DllGetClassObject(REFCLSID clsid,REFIID iid,void** out){
    if(!out)return E_POINTER;*out=nullptr;
    if(!IsEqualCLSID(clsid,MountClass))return CLASS_E_CLASSNOTAVAILABLE;
    auto p=new(std::nothrow) Factory;if(!p)return E_OUTOFMEMORY;
    auto hr=p->QueryInterface(iid,out);p->Release();return hr;
}
#endif
