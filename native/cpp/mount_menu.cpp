// SPDX-License-Identifier: GPL-3.0-only
#include "windows_services.hpp"
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <system_error>

namespace archivefs {
namespace fs=std::filesystem;
namespace {
constexpr std::wstring_view mount_extensions[]={L".squashfs",L".sqfs",L".sfs",L".dwarfs",L".erofs",L".zip",L".zipx",L".7z",L".rar",L".tar",L".tgz",L".tbz",L".tbz2",L".txz",L".tzst",L".tlz",L".gz",L".bz2",L".xz",L".zst",L".lz4",L".lz",L".lzma",L".z",L".cpio",L".cab",L".iso",L".udf",L".ar",L".deb",L".lha",L".lzh"};
constexpr wchar_t mount_associations[]=L"Software\\Classes\\SystemFileAssociations";

struct RegistryKey {
    HKEY value=nullptr;
    RegistryKey()=default;
    RegistryKey(const RegistryKey&)=delete;
    RegistryKey& operator=(const RegistryKey&)=delete;
    ~RegistryKey(){if(value)RegCloseKey(value);}
};
struct ProcessHandle {
    HANDLE value=nullptr;
    ProcessHandle()=default;
    ProcessHandle(const ProcessHandle&)=delete;
    ProcessHandle& operator=(const ProcessHandle&)=delete;
    ~ProcessHandle(){if(value)CloseHandle(value);}
};
bool missing_key(LSTATUS rc){return rc==ERROR_FILE_NOT_FOUND||rc==ERROR_PATH_NOT_FOUND;}
void check_registry(LSTATUS rc,const char* action){
    if(rc!=ERROR_SUCCESS)throw std::system_error(static_cast<int>(rc),std::system_category(),action);
}
[[noreturn]] void fail(const char* action){
    throw std::system_error(static_cast<int>(GetLastError()),std::system_category(),action);
}
std::optional<std::wstring> registry_string(HKEY root,const wchar_t* subkey,const wchar_t* name){
    DWORD bytes=0;
    auto rc=RegGetValueW(root,subkey,name,RRF_RT_REG_SZ,nullptr,nullptr,&bytes);
    if(missing_key(rc)||rc==ERROR_UNSUPPORTED_TYPE)return std::nullopt;
    check_registry(rc,"read Explorer integration");
    if(!bytes||bytes>131072||bytes%sizeof(wchar_t))return std::nullopt;
    std::wstring result(bytes/sizeof(wchar_t),L'\0');
    rc=RegGetValueW(root,subkey,name,RRF_RT_REG_SZ,nullptr,result.data(),&bytes);
    if(missing_key(rc)||rc==ERROR_UNSUPPORTED_TYPE)return std::nullopt;
    check_registry(rc,"read Explorer integration");
    result.resize(bytes/sizeof(wchar_t));
    while(!result.empty()&&result.back()==L'\0')result.pop_back();
    return result;
}
std::wstring verb_key(std::wstring_view ext){return std::wstring(ext)+L"\\shell\\WinArchiveFSPro.Mount";}
std::wstring command_line(){return L"\""+(application_directory()/L"WinArchiveFSPro.exe").wstring()+L"\" --mount \"%1\"";}
void write_string(HKEY key,const wchar_t* name,const std::wstring& value){
    check_registry(RegSetValueExW(key,name,0,REG_SZ,reinterpret_cast<const BYTE*>(value.c_str()),
        static_cast<DWORD>((value.size()+1)*sizeof(wchar_t))),"write Explorer integration");
}
bool open_associations(RegistryKey& key,REGSAM access){
    auto rc=RegOpenKeyExW(HKEY_LOCAL_MACHINE,mount_associations,0,access|KEY_WOW64_64KEY,&key.value);
    if(missing_key(rc))return false;
    check_registry(rc,"open Explorer integration");
    return true;
}
void notify_explorer(){SHChangeNotify(SHCNE_ASSOCCHANGED,SHCNF_IDLIST,nullptr,nullptr);}
}

bool mount_menu_installation(){
    auto dir=registry_string(HKEY_LOCAL_MACHINE,L"Software\\WinArchiveFSPro",L"InstallDir");
    if(!dir||dir->empty())return false;
    std::error_code ec;
    return fs::equivalent(fs::path(*dir)/L"app",application_directory(),ec)&&!ec;
}

MountMenuState mount_menu_state(){
    RegistryKey root;
    if(!open_associations(root,KEY_READ))return MountMenuState::absent;
    auto expected=command_line();
    std::size_t present=0,complete=0;
    for(auto ext:mount_extensions){
        auto path=verb_key(ext);
        RegistryKey key;
        auto rc=RegOpenKeyExW(root.value,path.c_str(),0,KEY_READ,&key.value);
        if(missing_key(rc))continue;
        check_registry(rc,"read Mount command");
        ++present;
        auto actual=registry_string(key.value,L"command",nullptr);
        if(actual&&CompareStringOrdinal(actual->c_str(),-1,expected.c_str(),-1,TRUE)==CSTR_EQUAL)
            ++complete;
    }
    if(!present)return MountMenuState::absent;
    return complete==std::size(mount_extensions)?MountMenuState::registered:MountMenuState::incomplete;
}

void set_mount_menu(bool enable,bool chinese){
    if(!mount_menu_installation())throw std::runtime_error("Explorer integration requires the installed application");
    if(enable&&!fs::is_regular_file(application_directory()/L"WinArchiveFSPro.exe"))
        throw std::runtime_error("The graphical application is missing");
    RegistryKey root;
    if(enable){
        check_registry(RegCreateKeyExW(HKEY_LOCAL_MACHINE,mount_associations,0,nullptr,0,
            KEY_READ|KEY_WRITE|DELETE|KEY_WOW64_64KEY,nullptr,&root.value,nullptr),"open Explorer integration");
    }else if(!open_associations(root,KEY_READ|KEY_WRITE|DELETE))return;
    struct NotifyOnExit{~NotifyOnExit(){notify_explorer();}} notify;
    auto command=command_line();
    auto icon=L"\""+(application_directory()/L"Assets"/L"app-icon.ico").wstring()+L"\",0";
    for(auto ext:mount_extensions){
        auto path=verb_key(ext);
        if(!enable){
            auto rc=RegDeleteTreeW(root.value,path.c_str());
            if(!missing_key(rc))check_registry(rc,"delete Mount command");
            continue;
        }
        RegistryKey key,verb;
        check_registry(RegCreateKeyExW(root.value,path.c_str(),0,nullptr,0,KEY_WRITE,nullptr,&key.value,nullptr),
            "register Mount command");
        write_string(key.value,nullptr,chinese?L"挂载（WinArchiveFSPro）":L"Mount (WinArchiveFSPro)");
        write_string(key.value,L"Icon",icon);
        write_string(key.value,L"MultiSelectModel",L"Single");
        check_registry(RegCreateKeyExW(key.value,L"command",0,nullptr,0,KEY_WRITE,nullptr,&verb.value,nullptr),
            "register Mount command");
        write_string(verb.value,nullptr,command);
    }
    if(mount_menu_state()!=(enable?MountMenuState::registered:MountMenuState::absent))
        throw std::runtime_error("Explorer Mount command registration is incomplete");
}

void request_mount_menu(bool enable,bool chinese){
    if(!mount_menu_installation())throw std::runtime_error("Explorer integration requires the installed application");
    ProcessHandle token;
    if(!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&token.value))fail("OpenProcessToken");
    TOKEN_ELEVATION elevation{};DWORD bytes=0;
    if(!GetTokenInformation(token.value,TokenElevation,&elevation,sizeof(elevation),&bytes))fail("TokenElevation");
    if(elevation.TokenIsElevated){set_mount_menu(enable,chinese);return;}
    auto directory=application_directory();
    auto exe=directory/L"archivefs.exe";
    std::wstring arguments=chinese?L"--lang zh-CN mount-menu ":L"--lang en-US mount-menu ";
    arguments+=enable?L"enable":L"disable";
    SHELLEXECUTEINFOW info{};info.cbSize=sizeof(info);
    info.fMask=SEE_MASK_NOCLOSEPROCESS|SEE_MASK_NOASYNC|SEE_MASK_FLAG_NO_UI;
    info.lpVerb=L"runas";info.lpFile=exe.c_str();info.lpParameters=arguments.c_str();
    info.lpDirectory=directory.c_str();info.nShow=SW_HIDE;
    if(!ShellExecuteExW(&info))fail("update Explorer integration");
    ProcessHandle process;process.value=info.hProcess;
    if(!process.value)throw std::runtime_error("Explorer integration helper did not start");
    if(WaitForSingleObject(process.value,INFINITE)!=WAIT_OBJECT_0)fail("wait for Explorer integration");
    DWORD result=0;if(!GetExitCodeProcess(process.value,&result))fail("Explorer integration exit code");
    if(result||mount_menu_state()!=(enable?MountMenuState::registered:MountMenuState::absent))
        throw std::runtime_error("Could not update the Explorer Mount command");
}
}
