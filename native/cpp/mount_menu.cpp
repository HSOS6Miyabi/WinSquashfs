// SPDX-License-Identifier: GPL-3.0-only
#include "windows_services.hpp"
#include "mount_formats.hpp"
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <appmodel.h>
#include <cwchar>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <system_error>

namespace archivefs {
namespace fs=std::filesystem;
namespace {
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

std::wstring native_architecture(){
    USHORT process=0,native=0;
    using Query=BOOL (WINAPI*)(HANDLE,USHORT*,USHORT*);
    auto fn=reinterpret_cast<Query>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"),"IsWow64Process2"));
    if(fn&&fn(GetCurrentProcess(),&process,&native)){
        if(native==IMAGE_FILE_MACHINE_AMD64)return L"x64";
        if(native==IMAGE_FILE_MACHINE_ARM64)return L"arm64";
        return L"other";
    }
    SYSTEM_INFO info{};GetNativeSystemInfo(&info);
    if(info.wProcessorArchitecture==PROCESSOR_ARCHITECTURE_AMD64)return L"x64";
    if(info.wProcessorArchitecture==PROCESSOR_ARCHITECTURE_ARM64)return L"arm64";
    return L"other";
}
bool supports_modern_menu(){
    auto build=registry_string(HKEY_LOCAL_MACHINE,L"Software\\Microsoft\\Windows NT\\CurrentVersion",L"CurrentBuildNumber");
    if(!build)return false;
    wchar_t* end=nullptr;auto number=wcstoul(build->c_str(),&end,10);
    return end&&!*end&&number>=22000&&native_architecture()!=L"other";
}
std::optional<std::wstring> package_family(){
    return registry_string(HKEY_LOCAL_MACHINE,L"Software\\WinArchiveFSPro",L"ExplorerPackageFamily");
}
bool package_available(){
    return supports_modern_menu()&&fs::is_regular_file(application_directory()/(L"WinArchiveFSPro.Explorer-"+native_architecture()+L".msix"));
}
bool package_registered_for_user(){
    auto family=package_family();if(!family||family->empty())return false;
    UINT32 count=0,length=0;
    auto rc=GetPackagesByPackageFamily(family->c_str(),&count,nullptr,&length,nullptr);
    return (rc==ERROR_SUCCESS||rc==ERROR_INSUFFICIENT_BUFFER)&&count!=0;
}
void update_explorer_package(std::wstring_view operation){
    auto app=application_directory();
    auto script=app/L"modern-menu.ps1";
    if(!fs::is_regular_file(script))throw std::runtime_error("Explorer package registration script is missing");
    // Sysnative bypasses WOW64 redirection when the application is 32-bit.
    wchar_t windows[32768]{};
    auto count=GetWindowsDirectoryW(windows,static_cast<UINT>(std::size(windows)));
    if(!count||count>=std::size(windows))fail("GetWindowsDirectoryW");
    auto system=fs::path(windows)/L"System32";
    if(sizeof(void*)==4&&native_architecture()!=L"other")system=fs::path(windows)/L"Sysnative";
    auto powershell=system/L"WindowsPowerShell"/L"v1.0"/L"powershell.exe";
    auto command=L"\""+powershell.wstring()+L"\" -NoLogo -NoProfile -NonInteractive -ExecutionPolicy Bypass -File \""+
        script.wstring()+L"\" -Mode "+std::wstring(operation)+L" -Architecture "+native_architecture()+
        L" -RegistryView "+(sizeof(void*)==4?L"32":L"64");
    STARTUPINFOW si{};si.cb=sizeof(si);PROCESS_INFORMATION pi{};
    if(!CreateProcessW(powershell.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,
                       app.c_str(),&si,&pi))fail("start Explorer package registration");
    ProcessHandle process,thread;process.value=pi.hProcess;thread.value=pi.hThread;
    if(WaitForSingleObject(process.value,INFINITE)!=WAIT_OBJECT_0)fail("wait for Explorer package registration");
    DWORD result=0;
    if(!GetExitCodeProcess(process.value,&result))fail("Explorer package registration exit code");
    if(result)throw std::runtime_error("Windows 11 Explorer package registration failed (exit "+std::to_string(result)+")");
}

void notify_explorer(){SHChangeNotify(SHCNE_ASSOCCHANGED,SHCNF_IDLIST,nullptr,nullptr);}
}

bool mount_menu_installation(){
    auto dir=registry_string(HKEY_LOCAL_MACHINE,L"Software\\WinArchiveFSPro",L"InstallDir");
    if(!dir||dir->empty())return false;
    std::error_code ec;
    return fs::equivalent(fs::path(*dir)/L"app",application_directory(),ec)&&!ec;
}

namespace {
MountMenuState classic_mount_menu_state(){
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
}
MountMenuState mount_menu_state(){
    const auto classic=classic_mount_menu_state();
    if(classic==MountMenuState::absent)return package_family()?MountMenuState::incomplete:classic;
    if(classic==MountMenuState::incomplete)return classic;
    if(package_available()&&!package_registered_for_user())return MountMenuState::incomplete;
    if(!package_available()&&package_family())return MountMenuState::incomplete;
    return classic;
}

void set_mount_menu(bool enable,bool chinese){
    if(!mount_menu_installation())throw std::runtime_error("Explorer integration requires the installed application");
    if(enable&&!fs::is_regular_file(application_directory()/L"WinArchiveFSPro.exe"))
        throw std::runtime_error("The graphical application is missing");
    RegistryKey root;
    if(enable){
        check_registry(RegCreateKeyExW(HKEY_LOCAL_MACHINE,mount_associations,0,nullptr,0,
            KEY_READ|KEY_WRITE|DELETE|KEY_WOW64_64KEY,nullptr,&root.value,nullptr),"open Explorer integration");
    }else open_associations(root,KEY_READ|KEY_WRITE|DELETE);
    struct NotifyOnExit{~NotifyOnExit(){notify_explorer();}} notify;
    auto command=command_line();
    auto icon=L"\""+(application_directory()/L"Assets"/L"app-icon.ico").wstring()+L"\",0";
    if(root.value)for(auto ext:mount_extensions){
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
    const auto expected=enable?MountMenuState::registered:MountMenuState::absent;
    if(classic_mount_menu_state()!=expected)
        throw std::runtime_error("Explorer Mount command registration is incomplete");
    if(enable&&package_available()){
        try{
            update_explorer_package(L"enable");
            if(mount_menu_state()!=expected)throw std::runtime_error("Explorer package is not registered for the current user");
        }catch(const std::exception& error){throw MountMenuPackageError(error.what());}
    }else if(package_family()||(!enable&&package_available())){
        update_explorer_package(L"disable");
    }
    if(mount_menu_state()!=expected)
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
    if(result==3)throw MountMenuPackageError("The classic Mount command is registered, but the Windows 11 Explorer package could not be registered");
    if(result)throw std::runtime_error("Could not update the Explorer Mount command");
    if(enable&&package_available()&&!package_registered_for_user())
        update_explorer_package(L"register-user");
    if(mount_menu_state()!=(enable?MountMenuState::registered:MountMenuState::absent))
        throw std::runtime_error("Could not update the Explorer Mount command");
}
}
