// SPDX-License-Identifier: GPL-3.0-only
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <winnetwk.h>
extern "C" {
#include <npapi.h>
}
#include <cstddef>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <limits>
#include <map>
#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#ifndef ARCHIVEFS_NETWORK_TYPE
#error Define the assigned network type for this provider
#endif

namespace {
constexpr wchar_t provider_name[]=L"WinArchiveFSPro Namespace";
constexpr std::wstring_view canonical_hosts[]={L"\\\\afr$",L"\\\\afw$"};
constexpr std::size_t maximum_names=4096;
struct Resource {
    std::wstring remote;
    DWORD display=RESOURCEDISPLAYTYPE_SHARE;
    DWORD usage=RESOURCEUSAGE_CONNECTABLE;
};
struct Parsed {
    std::wstring host,share,system;
};
bool equal(std::wstring_view a,std::wstring_view b) {
    return a.size()==b.size() && a.size()<=32767 &&
        CompareStringOrdinal(a.data(),static_cast<int>(a.size()),
                             b.data(),static_cast<int>(b.size()),TRUE)==CSTR_EQUAL;
}
bool component(std::wstring_view s) {
    if(s.empty()||s.size()>255||s==L"."||s==L".."||s.back()==L'.'||s.back()==L' ')return false;
    return std::none_of(s.begin(),s.end(),[](wchar_t c){return c<32||wcschr(L"\\/:*?\"<>|",c)!=nullptr;});
}
bool parse(LPCWSTR input,Parsed& out) {
    if(!input)return false;
    std::wstring_view path(input);
    if(path.size()>32767||!path.starts_with(L"\\\\"))return false;
    auto end=path.find(L'\\',2);
    auto host=path.substr(0,end);
    for(auto candidate:canonical_hosts)
        if(equal(host,candidate)){out.host=candidate;break;}
    if(out.host.empty())return false;
    if(end==path.npos||end+1==path.size())return true;
    auto next=path.find(L'\\',end+1);
    auto share=path.substr(end+1,next==path.npos?path.npos:next-end-1);
    if(!component(share))return false;
    out.share=share;
    if(next!=path.npos&&next+1<path.size())out.system=path.substr(next);
    return true;
}
DWORD names(const std::wstring& host,std::vector<std::wstring>& result) {
    WIN32_FIND_DATAW data{};
    auto query=host+L"\\root\\*";
    HANDLE find=FindFirstFileExW(query.c_str(),FindExInfoBasic,&data,FindExSearchNameMatch,nullptr,0);
    if(find==INVALID_HANDLE_VALUE)return WN_NO_NETWORK;
    struct CloseFind {HANDLE handle;~CloseFind(){FindClose(handle);}} close{find};
    do {
        if((data.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)&&component(data.cFileName)){
            if(result.size()>=maximum_names)return ERROR_NOT_ENOUGH_MEMORY;
            result.emplace_back(data.cFileName);
        }
    }while(FindNextFileW(find,&data));
    if(GetLastError()!=ERROR_NO_MORE_FILES)return ERROR_BAD_NETPATH;
    if(std::none_of(result.begin(),result.end(),[](const auto& n){return equal(n,L"root");}))
        result.emplace_back(L"root");
    std::sort(result.begin(),result.end(),[](auto const& a,auto const& b){
        return CompareStringOrdinal(a.c_str(),-1,b.c_str(),-1,TRUE)==CSTR_LESS_THAN;
    });
    return WN_SUCCESS;
}
Resource server(std::wstring host){return {std::move(host),RESOURCEDISPLAYTYPE_SERVER,RESOURCEUSAGE_CONTAINER};}
std::size_t bytes(std::wstring_view s){return (s.size()+1)*sizeof(wchar_t);}
std::size_t size_for(Resource const& r){
    return sizeof(NETRESOURCEW)+bytes(provider_name)+(r.remote.empty()?0:bytes(r.remote));
}
LPWSTR append_string(std::byte*& cursor,std::wstring_view s){
    auto dest=reinterpret_cast<LPWSTR>(cursor);
    std::memcpy(cursor,s.data(),s.size()*sizeof(wchar_t));
    std::memset(cursor+s.size()*sizeof(wchar_t),0,sizeof(wchar_t));
    cursor+=bytes(s);return dest;
}
void pack_resource(NETRESOURCEW& nr,std::byte*& strings,Resource const& r){
    nr={};
    nr.dwScope=RESOURCE_GLOBALNET;
    nr.dwType=RESOURCETYPE_DISK;
    nr.dwDisplayType=r.display;
    nr.dwUsage=r.usage;
    nr.lpProvider=append_string(strings,provider_name);
    if(!r.remote.empty())nr.lpRemoteName=append_string(strings,r.remote);
}
DWORD pack_one(Resource const& r,std::wstring_view system,LPVOID buffer,LPDWORD size,LPWSTR* suffix) {
    if(!size)return ERROR_INVALID_PARAMETER;
    const auto needed=size_for(r)+(system.empty()?0:bytes(system));
    if(needed>std::numeric_limits<DWORD>::max())return ERROR_INVALID_PARAMETER;
    if(!buffer||*size<needed){*size=static_cast<DWORD>(needed);return WN_MORE_DATA;}
    auto strings=static_cast<std::byte*>(buffer)+sizeof(NETRESOURCEW);
    NETRESOURCEW nr{};pack_resource(nr,strings,r);
    if(suffix)*suffix=system.empty()?nullptr:append_string(strings,system);
    std::memcpy(buffer,&nr,sizeof(nr));return WN_SUCCESS;
}
struct Enumeration {std::vector<Resource> resources;std::size_t next=0;};
std::mutex enum_mutex;
std::map<std::uintptr_t,Enumeration> enumerations;
std::uintptr_t next_handle=1;
template<class F>DWORD protect(F&& fn)noexcept{
    try{return fn();}catch(const std::bad_alloc&){return ERROR_NOT_ENOUGH_MEMORY;}catch(...){return ERROR_GEN_FAILURE;}
}
bool type_valid(DWORD type){return type==RESOURCETYPE_ANY||type==RESOURCETYPE_DISK;}
bool accepted_usage(DWORD requested,DWORD actual){return !requested||(requested&actual)!=0;}
}

#if defined(_M_IX86)
#pragma comment(linker,"/EXPORT:NPGetCaps=_ArchiveFsNPGetCaps@4")
#pragma comment(linker,"/EXPORT:NPOpenEnum=_ArchiveFsNPOpenEnum@20")
#pragma comment(linker,"/EXPORT:NPEnumResource=_ArchiveFsNPEnumResource@16")
#pragma comment(linker,"/EXPORT:NPCloseEnum=_ArchiveFsNPCloseEnum@4")
#pragma comment(linker,"/EXPORT:NPGetResourceInformation=_ArchiveFsNPGetResourceInformation@16")
#pragma comment(linker,"/EXPORT:NPGetResourceParent=_ArchiveFsNPGetResourceParent@12")
#else
#pragma comment(linker,"/EXPORT:NPGetCaps=ArchiveFsNPGetCaps")
#pragma comment(linker,"/EXPORT:NPOpenEnum=ArchiveFsNPOpenEnum")
#pragma comment(linker,"/EXPORT:NPEnumResource=ArchiveFsNPEnumResource")
#pragma comment(linker,"/EXPORT:NPCloseEnum=ArchiveFsNPCloseEnum")
#pragma comment(linker,"/EXPORT:NPGetResourceInformation=ArchiveFsNPGetResourceInformation")
#pragma comment(linker,"/EXPORT:NPGetResourceParent=ArchiveFsNPGetResourceParent")
#endif

extern "C" DWORD APIENTRY ArchiveFsNPGetCaps(DWORD index) {
    switch(index){
    case WNNC_SPEC_VERSION:return WNNC_SPEC_VERSION51;
    case WNNC_NET_TYPE:return ARCHIVEFS_NETWORK_TYPE;
    case WNNC_START:return 1;
    case WNNC_ENUMERATION:return WNNC_ENUM_GLOBAL;
    case WNNC_DIALOG:return WNNC_DLG_GETRESOURCEINFORMATION|WNNC_DLG_GETRESOURCEPARENT;
    default:return 0;
    }
}
extern "C" DWORD APIENTRY ArchiveFsNPOpenEnum(DWORD scope,DWORD type,DWORD usage,LPNETRESOURCEW resource,LPHANDLE handle) {
    return protect([&]()->DWORD{
        if(!handle)return ERROR_INVALID_PARAMETER;*handle=nullptr;
        if(scope!=RESOURCE_GLOBALNET)return WN_NOT_SUPPORTED;
        if(!type_valid(type))return WN_BAD_DEV_TYPE;
        if(usage&~(RESOURCEUSAGE_CONNECTABLE|RESOURCEUSAGE_CONTAINER|RESOURCEUSAGE_ATTACHED))
            return WN_BAD_VALUE;
        const bool top=!resource||!resource->lpRemoteName;
        Enumeration e;
        if(top){
            if(accepted_usage(usage,RESOURCEUSAGE_CONTAINER)){
                for(auto host:canonical_hosts){
                    std::vector<std::wstring> shares;
                    if(names(std::wstring(host),shares)==WN_SUCCESS)e.resources.push_back(server(std::wstring(host)));
                }
            }
        }else{
            Parsed parsed;
            if(!parse(resource->lpRemoteName,parsed))return WN_BAD_NETNAME;
            if(!parsed.share.empty())return WN_NOT_CONTAINER;
            std::vector<std::wstring> shares;
            auto status=names(parsed.host,shares);if(status!=WN_SUCCESS)return status;
            if(accepted_usage(usage,RESOURCEUSAGE_CONNECTABLE))
                for(auto& share:shares)e.resources.push_back({parsed.host+L"\\"+share});
        }
        std::lock_guard lock(enum_mutex);
        if(enumerations.size()>=maximum_names)return ERROR_NOT_ENOUGH_MEMORY;
        if(next_handle==std::numeric_limits<std::uintptr_t>::max())return ERROR_NOT_ENOUGH_MEMORY;
        auto id=next_handle++;
        enumerations.emplace(id,std::move(e));*handle=reinterpret_cast<HANDLE>(id);
        return WN_SUCCESS;
    });
}
extern "C" DWORD APIENTRY ArchiveFsNPEnumResource(HANDLE handle,LPDWORD count,LPVOID buffer,LPDWORD size) {
    return protect([&]()->DWORD{
        if(!count||!size||!*count)return ERROR_INVALID_PARAMETER;
        std::lock_guard lock(enum_mutex);
        auto found=enumerations.find(reinterpret_cast<std::uintptr_t>(handle));
        if(found==enumerations.end())return WN_BAD_HANDLE;
        auto& e=found->second;
        if(e.next==e.resources.size()){*count=0;return WN_NO_MORE_ENTRIES;}
        auto limit=std::min<std::size_t>(*count,e.resources.size()-e.next);
        std::size_t total=0,n=0;
        while(n<limit){
            auto needed=size_for(e.resources[e.next+n]);
            if(needed>*size-total)break;
            total+=needed;++n;
        }
        if(!buffer||!n){*count=0;*size=static_cast<DWORD>(size_for(e.resources[e.next]));return WN_MORE_DATA;}
        auto head=static_cast<std::byte*>(buffer);
        auto strings=head+n*sizeof(NETRESOURCEW);
        for(std::size_t i=0;i<n;++i){
            NETRESOURCEW nr{};pack_resource(nr,strings,e.resources[e.next+i]);
            std::memcpy(head+i*sizeof(nr),&nr,sizeof(nr));
        }
        e.next+=n;*count=static_cast<DWORD>(n);return WN_SUCCESS;
    });
}
extern "C" DWORD APIENTRY ArchiveFsNPCloseEnum(HANDLE handle) {
    return protect([&]()->DWORD{
        std::lock_guard lock(enum_mutex);
        return enumerations.erase(reinterpret_cast<std::uintptr_t>(handle))?WN_SUCCESS:WN_BAD_HANDLE;
    });
}
extern "C" DWORD APIENTRY ArchiveFsNPGetResourceInformation(LPNETRESOURCEW resource,LPVOID buffer,LPDWORD size,LPWSTR* suffix) {
    return protect([&]()->DWORD{
        Parsed p;if(!resource||!parse(resource->lpRemoteName,p))return WN_BAD_NETNAME;
        if(!type_valid(resource->dwType))return WN_BAD_DEV_TYPE;
        std::vector<std::wstring> shares;
        auto status=names(p.host,shares);if(status!=WN_SUCCESS)return status;
        if(p.share.empty())return pack_one(server(p.host),{},buffer,size,suffix);
        auto it=std::find_if(shares.begin(),shares.end(),[&](auto const& s){return equal(s,p.share);});
        if(it==shares.end())return WN_BAD_NETNAME;
        return pack_one({p.host+L"\\"+*it},p.system,buffer,size,suffix);
    });
}
extern "C" DWORD APIENTRY ArchiveFsNPGetResourceParent(LPNETRESOURCEW resource,LPVOID buffer,LPDWORD size) {
    return protect([&]()->DWORD{
        Parsed p;if(!resource||!parse(resource->lpRemoteName,p))return WN_BAD_NETNAME;
        if(!type_valid(resource->dwType))return WN_BAD_DEV_TYPE;
        if(p.share.empty())return pack_one({{},RESOURCEDISPLAYTYPE_NETWORK,RESOURCEUSAGE_CONTAINER},{},buffer,size,nullptr);
        return pack_one(server(p.host),{},buffer,size,nullptr);
    });
}
