// SPDX-License-Identifier: GPL-3.0-only
#include "sevenzip_backend.hpp"
#include "archive_tree.hpp"
#include <windows.h>
#include <objidl.h>
#include <propidl.h>
#include <oleauto.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <map>
#include <mutex>
#include <optional>
#include <utility>

namespace archivefs {
namespace {
using U32=std::uint32_t;
using U64=std::uint64_t;
using I64=std::int64_t;
using I32=std::int32_t;
// ABI declarations for the independently installed 7-Zip format-handler API.
constexpr GUID iid(unsigned group,unsigned item){return {0x23170f69,0x40c1,0x278a,{0,0,0,static_cast<BYTE>(group),0,static_cast<BYTE>(item),0,0}};}
constexpr GUID cls(unsigned item){return {0x23170f69,0x40c1,0x278a,{0x10,0,0,1,0x10,static_cast<BYTE>(item),0,0}};}
constexpr GUID unknown{0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
constexpr auto seq_in_id=iid(3,1),seq_out_id=iid(3,2),in_id=iid(3,3),size_id=iid(3,6),
               password_id=iid(5,0x10),open_id=iid(6,0x10),volume_id=iid(6,0x30),
               extract_id=iid(6,0x20),archive_id=iid(6,0x60),progress_id=iid(0,5),memory_id=iid(6,9);
enum : PROPID {prop_path=3,prop_name=4,prop_dir=6,prop_size=7,prop_attrib=9,prop_mtime=12,
    prop_encrypted=15,prop_anti=21,prop_posix=53,prop_symlink=54,prop_altstream=63,prop_deleted=65,prop_error=71,prop_hardlink=90};
struct SequentialIn:IUnknown{virtual HRESULT STDMETHODCALLTYPE Read(void*,U32,U32*)noexcept=0;};
struct SequentialOut:IUnknown{virtual HRESULT STDMETHODCALLTYPE Write(const void*,U32,U32*)noexcept=0;};
struct InStream:SequentialIn{virtual HRESULT STDMETHODCALLTYPE Seek(I64,U32,U64*)noexcept=0;};
struct StreamSize:IUnknown{virtual HRESULT STDMETHODCALLTYPE GetSize(U64*)noexcept=0;};
struct Password:IUnknown{virtual HRESULT STDMETHODCALLTYPE CryptoGetTextPassword(BSTR*)noexcept=0;};
struct OpenCallbackApi:IUnknown{
    virtual HRESULT STDMETHODCALLTYPE SetTotal(const U64*,const U64*)noexcept=0;
    virtual HRESULT STDMETHODCALLTYPE SetCompleted(const U64*,const U64*)noexcept=0;
};
struct VolumeCallback:IUnknown{
    virtual HRESULT STDMETHODCALLTYPE GetProperty(PROPID,PROPVARIANT*)noexcept=0;
    virtual HRESULT STDMETHODCALLTYPE GetStream(const wchar_t*,InStream**)noexcept=0;
};
struct MemoryCallback:IUnknown{
    virtual HRESULT STDMETHODCALLTYPE RequestMemoryUse(U32,U32,U32,const wchar_t*,U64,U64*,U32*)noexcept=0;
};
struct Progress:IUnknown{
    virtual HRESULT STDMETHODCALLTYPE SetTotal(U64)noexcept=0;
    virtual HRESULT STDMETHODCALLTYPE SetCompleted(const U64*)noexcept=0;
};
struct ExtractCallbackApi:Progress{
    virtual HRESULT STDMETHODCALLTYPE GetStream(U32,SequentialOut**,I32)noexcept=0;
    virtual HRESULT STDMETHODCALLTYPE PrepareOperation(I32)noexcept=0;
    virtual HRESULT STDMETHODCALLTYPE SetOperationResult(I32)noexcept=0;
};
struct InArchive:IUnknown{
    virtual HRESULT STDMETHODCALLTYPE Open(InStream*,const U64*,OpenCallbackApi*)noexcept=0;
    virtual HRESULT STDMETHODCALLTYPE Close()noexcept=0;
    virtual HRESULT STDMETHODCALLTYPE GetNumberOfItems(U32*)noexcept=0;
    virtual HRESULT STDMETHODCALLTYPE GetProperty(U32,PROPID,PROPVARIANT*)noexcept=0;
    virtual HRESULT STDMETHODCALLTYPE Extract(const U32*,U32,I32,ExtractCallbackApi*)noexcept=0;
    virtual HRESULT STDMETHODCALLTYPE GetArchiveProperty(PROPID,PROPVARIANT*)noexcept=0;
    virtual HRESULT STDMETHODCALLTYPE GetNumberOfProperties(U32*)noexcept=0;
    virtual HRESULT STDMETHODCALLTYPE GetPropertyInfo(U32,BSTR*,PROPID*,VARTYPE*)noexcept=0;
    virtual HRESULT STDMETHODCALLTYPE GetNumberOfArchiveProperties(U32*)noexcept=0;
    virtual HRESULT STDMETHODCALLTYPE GetArchivePropertyInfo(U32,BSTR*,PROPID*,VARTYPE*)noexcept=0;
};
struct ComRelease{template<class T>void operator()(T* p)const noexcept{if(p)p->Release();}};
template<class T>using ComPtr=std::unique_ptr<T,ComRelease>;
class RefCount {
public:
    ULONG add()noexcept{return ++refs_;}
    template<class T>ULONG release(T* owner)noexcept{auto n=--refs_;if(!n)delete owner;return n;}
private:std::atomic<ULONG> refs_{1};
};
bool eq(REFGUID a,REFGUID b)noexcept{return InlineIsEqualGUID(a,b)!=0;}
void checked(HRESULT hr,const char* message){if(hr!=S_OK)throw std::runtime_error(message);}
struct Variant{PROPVARIANT value{};~Variant(){PropVariantClear(&value);}Variant()=default;Variant(const Variant&)=delete;};
std::u16string str(const Variant& p){
    if(p.value.vt==VT_EMPTY)return {};
    if(p.value.vt!=VT_BSTR)throw std::runtime_error("invalid archive text property");
    const auto w=p.value.bstrVal;
    return w?std::u16string(reinterpret_cast<const char16_t*>(w),SysStringLen(w)):std::u16string{};
}
U64 number(const Variant& p){
    switch(p.value.vt){case VT_EMPTY:return 0;case VT_UI4:return p.value.ulVal;case VT_UI8:return p.value.uhVal.QuadPart;
        default:throw std::runtime_error("invalid archive numeric property");}
}
bool boolean(const Variant& p){if(p.value.vt==VT_EMPTY)return false;if(p.value.vt!=VT_BOOL)throw std::runtime_error("invalid archive Boolean property");return p.value.boolVal!=VARIANT_FALSE;}
HRESULT password_value(const RandomAccessSource& source,BSTR* out)noexcept{
    if(!out)return E_POINTER;
    *out=nullptr;auto pass=source.archive_password();if(!pass)return E_ABORT;
    try{
        auto w=to_utf16(pass);
        *out=SysAllocStringLen(reinterpret_cast<const wchar_t*>(w.data()),static_cast<UINT>(w.size()));
        if(!w.empty())SecureZeroMemory(w.data(),w.size()*sizeof(char16_t));
        return *out?S_OK:E_OUTOFMEMORY;
    }catch(...){return E_FAIL;}
}
HRESULT memory_limit(U64 required,U64* allowed,U32* answer)noexcept{
    if(!allowed||!answer)return E_POINTER;
    constexpr U64 limit=sizeof(void*)==4?256ull<<20:1024ull<<20;
    *allowed=std::min(*allowed,limit);
    if(required>*allowed){*answer=(1u<<1)|(1u<<10);return E_ABORT;}
    *answer=1;return S_OK;
}
class Stream final:public InStream,public StreamSize {
public:
    explicit Stream(std::shared_ptr<const RandomAccessSource> source):source_(std::move(source)){}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out)noexcept override{
        if(!out)return E_POINTER;*out=nullptr;
        if(eq(id,unknown)||eq(id,seq_in_id)||eq(id,in_id))*out=static_cast<InStream*>(this);
        else if(eq(id,size_id))*out=static_cast<StreamSize*>(this);
        else return E_NOINTERFACE;AddRef();return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef()noexcept override{return refs_.add();}
    ULONG STDMETHODCALLTYPE Release()noexcept override{return refs_.release(this);}
    HRESULT STDMETHODCALLTYPE Read(void* data,U32 size,U32* count)noexcept override{
        if(count)*count=0;if(size&&!data)return E_POINTER;
        try{
            std::lock_guard lock(mutex_);
            auto n=static_cast<U32>(std::min<U64>(size,position_>=source_->size()?0:source_->size()-position_));
            if(n){source_->read_exact(position_,{static_cast<std::byte*>(data),n});position_+=n;}
            if(count)*count=n;return S_OK;
        }catch(...){return E_FAIL;}
    }
    HRESULT STDMETHODCALLTYPE Seek(I64 offset,U32 origin,U64* position)noexcept override{
        try{
            std::lock_guard lock(mutex_);
            U64 base=origin==0?0:origin==1?position_:origin==2?source_->size():UINT64_MAX;
            if(base==UINT64_MAX)return E_INVALIDARG;
            if(offset<0){auto delta=static_cast<U64>(-(offset+1))+1;if(delta>base)return HRESULT_FROM_WIN32(ERROR_NEGATIVE_SEEK);base-=delta;}
            else {if(static_cast<U64>(offset)>static_cast<U64>(INT64_MAX)-base)return E_INVALIDARG;base+=static_cast<U64>(offset);}
            position_=base;if(position)*position=base;return S_OK;
        }catch(...){return E_FAIL;}
    }
    HRESULT STDMETHODCALLTYPE GetSize(U64* size)noexcept override{if(!size)return E_POINTER;*size=source_->size();return S_OK;}
private:
    RefCount refs_;std::shared_ptr<const RandomAccessSource> source_;std::mutex mutex_;U64 position_=0;
};
class OpenCallback final:public OpenCallbackApi,public VolumeCallback,public Password,public MemoryCallback {
public:
    explicit OpenCallback(std::shared_ptr<const RandomAccessSource> source):source_(std::move(source)),current_(source_){}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out)noexcept override{
        if(!out)return E_POINTER;*out=nullptr;
        if(eq(id,unknown)||eq(id,open_id))*out=static_cast<OpenCallbackApi*>(this);
        else if(eq(id,volume_id))*out=static_cast<VolumeCallback*>(this);
        else if(eq(id,password_id))*out=static_cast<Password*>(this);
        else if(eq(id,memory_id))*out=static_cast<MemoryCallback*>(this);
        else return E_NOINTERFACE;AddRef();return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef()noexcept override{return refs_.add();}
    ULONG STDMETHODCALLTYPE Release()noexcept override{return refs_.release(this);}
    HRESULT STDMETHODCALLTYPE SetTotal(const U64*,const U64*)noexcept override{return S_OK;}
    HRESULT STDMETHODCALLTYPE SetCompleted(const U64*,const U64*)noexcept override{return S_OK;}
    HRESULT STDMETHODCALLTYPE CryptoGetTextPassword(BSTR* out)noexcept override{requested_=true;return password_value(*source_,out);}
    bool requested_password()const noexcept{return requested_.load();}
    HRESULT STDMETHODCALLTYPE RequestMemoryUse(U32,U32,U32,const wchar_t*,U64 required,U64* allowed,U32* answer)noexcept override{return memory_limit(required,allowed,answer);}
    HRESULT STDMETHODCALLTYPE GetProperty(PROPID id,PROPVARIANT* value)noexcept override{
        if(!value)return E_POINTER;*value={};
        try{
            if(id==prop_name){
                auto name=to_utf16(current_->filename());value->bstrVal=SysAllocStringLen(reinterpret_cast<const wchar_t*>(name.data()),static_cast<UINT>(name.size()));
                if(!value->bstrVal)return E_OUTOFMEMORY;value->vt=VT_BSTR;
            }else if(id==prop_size){value->vt=VT_UI8;value->uhVal.QuadPart=current_->size();}
            else if(id==prop_dir){value->vt=VT_BOOL;value->boolVal=VARIANT_FALSE;}
            return S_OK;
        }catch(...){return E_FAIL;}
    }
    HRESULT STDMETHODCALLTYPE GetStream(const wchar_t* name,InStream** out)noexcept override{
        if(!out)return E_POINTER;*out=nullptr;if(!name)return E_INVALIDARG;
        try{
            std::u16string_view path(reinterpret_cast<const char16_t*>(name));
            if(path.empty()||path.size()>255||path.find_first_of(u"/\\:")!=path.npos||path==u"."||path==u"..")return S_FALSE;
            auto part=source_->open_archive_volume(path);
            if(!part)return S_FALSE;
            current_=part;*out=new Stream(std::move(part));return S_OK;
        }catch(const std::bad_alloc&){return E_OUTOFMEMORY;}catch(...){return E_FAIL;}
    }
private:
    RefCount refs_;std::shared_ptr<const RandomAccessSource> source_,current_;
    std::atomic_bool requested_{false};
};
class RangeSink final:public SequentialOut {
public:
    RangeSink(U64 size,U64 offset,std::span<std::byte> output):size_(size),offset_(offset),output_(output){}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out)noexcept override{
        if(!out)return E_POINTER;*out=nullptr;
        if(!eq(id,unknown)&&!eq(id,seq_out_id))return E_NOINTERFACE;
        *out=static_cast<SequentialOut*>(this);AddRef();return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef()noexcept override{return refs_.add();}
    ULONG STDMETHODCALLTYPE Release()noexcept override{return refs_.release(this);}
    HRESULT STDMETHODCALLTYPE Write(const void* data,U32 count,U32* done)noexcept override{
        if(done)*done=0;if((count&&!data)||count>size_-position_)return E_FAIL;
        const auto begin=std::max(position_,offset_),end=std::min(position_+count,offset_+output_.size());
        if(end>begin)std::memcpy(output_.data()+static_cast<std::size_t>(begin-offset_),
            static_cast<const std::byte*>(data)+static_cast<std::size_t>(begin-position_),static_cast<std::size_t>(end-begin));
        position_+=count;if(done)*done=count;return S_OK;
    }
    bool complete()const noexcept{return position_==size_;}
private:
    RefCount refs_;U64 size_,offset_,position_=0;std::span<std::byte> output_;
};
class ExtractCallback final:public ExtractCallbackApi,public Password,public MemoryCallback{
public:
    ExtractCallback(std::shared_ptr<const RandomAccessSource> source,U32 index,RangeSink* sink,std::stop_token stop={}):
        source_(std::move(source)),index_(index),sink_(sink),stop_(stop){sink_->AddRef();}
    ~ExtractCallback(){sink_->Release();}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out)noexcept override{
        if(!out)return E_POINTER;*out=nullptr;
        if(eq(id,unknown)||eq(id,extract_id)||eq(id,progress_id))*out=static_cast<ExtractCallbackApi*>(this);
        else if(eq(id,password_id))*out=static_cast<Password*>(this);
        else if(eq(id,memory_id))*out=static_cast<MemoryCallback*>(this);
        else return E_NOINTERFACE;AddRef();return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef()noexcept override{return refs_.add();}
    ULONG STDMETHODCALLTYPE Release()noexcept override{return refs_.release(this);}
    HRESULT STDMETHODCALLTYPE SetTotal(U64)noexcept override{return stop_.stop_requested()?E_ABORT:S_OK;}
    HRESULT STDMETHODCALLTYPE SetCompleted(const U64*)noexcept override{return stop_.stop_requested()?E_ABORT:S_OK;}
    HRESULT STDMETHODCALLTYPE PrepareOperation(I32)noexcept override{return S_OK;}
    HRESULT STDMETHODCALLTYPE GetStream(U32 index,SequentialOut** out,I32 mode)noexcept override{
        if(!out)return E_POINTER;*out=nullptr;target_=index==index_&&mode==0;
        if(target_){sink_->AddRef();*out=sink_;}return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetOperationResult(I32 result)noexcept override{
        if(result!=0)error_=true;
        if(result==9)wrong_password_=true;
        if(target_)finished_=true;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE CryptoGetTextPassword(BSTR* out)noexcept override{requested_=true;return password_value(*source_,out);}
    bool password_failure()const noexcept{return wrong_password_||(requested_.load()&&!source_->archive_password());}
    HRESULT STDMETHODCALLTYPE RequestMemoryUse(U32,U32,U32,const wchar_t*,U64 required,U64* allowed,U32* answer)noexcept override{return memory_limit(required,allowed,answer);}
    bool good()const noexcept{return finished_&&!error_&&sink_->complete();}
private:
    RefCount refs_;std::shared_ptr<const RandomAccessSource> source_;U32 index_;RangeSink* sink_;std::stop_token stop_;bool target_=false,finished_=false,error_=false,wrong_password_=false;
    std::atomic_bool requested_{false};
};
std::wstring env(const wchar_t* name){
    auto n=GetEnvironmentVariableW(name,nullptr,0);if(!n)return {};
    std::wstring value(n,L'\0');auto got=GetEnvironmentVariableW(name,value.data(),n);if(!got||got>=n)return {};value.resize(got);return value;
}
class HandlerModule{
public:
    HandlerModule(){
        std::vector<std::filesystem::path> candidates;
        if(auto p=env(L"ARCHIVEFS_7ZIP_DLL");!p.empty()){
            std::filesystem::path path(p);if(!path.is_absolute())throw std::runtime_error("7-Zip DLL path must be absolute");
            candidates.push_back(std::move(path));
        }else for(auto variable:{L"ProgramFiles",L"ProgramFiles(x86)",L"ProgramW6432"}){
            if(auto base=env(variable);!base.empty())candidates.push_back(std::filesystem::path(base)/L"7-Zip"/L"7z.dll");
        }
        for(const auto& p:candidates){
            if(!p.is_absolute())continue;
            handle_=LoadLibraryExW(p.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
            if(handle_)break;
        }
        if(!handle_)throw std::runtime_error("Install a matching-architecture 7-Zip to read encrypted 7z/RAR or spanned ZIP/RAR archives");
    }
    ~HandlerModule(){FreeLibrary(handle_);}
    HandlerModule(const HandlerModule&)=delete;
    ComPtr<InArchive> create(unsigned type)const {
        using Create=HRESULT(WINAPI*)(const GUID*,const GUID*,void**);
        auto raw=GetProcAddress(handle_,"CreateObject");if(!raw)throw std::runtime_error("Invalid 7-Zip format-handler DLL");
        Create fn;static_assert(sizeof(fn)==sizeof(raw));std::memcpy(&fn,&raw,sizeof(fn));
        auto id=cls(type);void* object=nullptr;
        auto hr=fn(&id,&archive_id,&object);ComPtr<InArchive> result(static_cast<InArchive*>(object));
        checked(hr,"7-Zip format handler unavailable");if(!result)throw std::runtime_error("Missing 7-Zip archive handler");
        return result;
    }
private:HMODULE handle_=nullptr;
};
struct Node{
    FileInfo info{};std::map<std::string,InodeId,std::less<>> children;
    std::optional<U32> item;std::string link;bool hard=false,encrypted=false;
};
std::vector<std::string> path_parts(std::u16string_view path){
    if(path.empty()||path.size()>32767||path.front()==u'/'||path.front()==u'\\'||path.find(u'\0')!=path.npos)throw std::runtime_error("invalid 7-Zip entry path");
    std::vector<std::string> parts;
    std::size_t start=0;
    while(start<path.size()){
        auto end=path.find_first_of(u"/\\",start);if(end==path.npos)end=path.size();
        auto part=path.substr(start,end-start);
        if(part.empty()||part==u".."||part.find(u':')!=part.npos)throw std::runtime_error("unsafe 7-Zip entry path");
        if(part!=u".")parts.push_back(to_utf8(part));
        if(parts.size()>128)throw std::length_error("archive path depth limit exceeded");
        start=end+1;
    }
    if(parts.empty())throw std::runtime_error("empty 7-Zip entry path");
    return parts;
}
class Backend final:public ArchiveBackend{
public:
    Backend(std::shared_ptr<const RandomAccessSource> source,ArchiveFormat format,std::size_t cache_bytes):
        source_(std::move(source)),format_(format),reserved_(std::min(cache_bytes,std::size_t{32u<<20})){
        unsigned type=format_==ArchiveFormat::zip?1:format_==ArchiveFormat::seven_zip?7:3;
        if(format_==ArchiveFormat::rar){
            std::array<std::byte,8> signature{};source_->read_exact(0,signature);
            if(signature[6]==std::byte{1})type=0xcc;
        }
        archive_=module_.create(type);
        ComPtr<Stream> stream(new Stream(source_));ComPtr<OpenCallback> callback(new OpenCallback(source_));
        auto opened=archive_->Open(stream.get(),nullptr,callback.get());
        if(opened!=S_OK&&callback->requested_password()&&(opened==S_FALSE||opened==E_ABORT||opened==E_FAIL))
            throw ArchivePasswordError(source_->archive_password()!=nullptr);
        checked(opened,"Cannot open 7-Zip archive; check password and volume set");
        header_encrypted_=callback->requested_password();
        Variant errors;checked(archive_->GetArchiveProperty(prop_error,&errors.value),"Cannot query archive status");
        if(number(errors)&U64{1u<<2})throw ArchivePasswordError(source_->archive_password()!=nullptr);
        if(number(errors)&~U64{1u<<6})throw std::runtime_error("Incomplete or damaged archive volume set");
        U32 count=0;checked(archive_->GetNumberOfItems(&count),"Cannot enumerate archive");if(count>500000)throw std::length_error("archive item limit exceeded");
        nodes_.push_back({{1,FileKind::directory,0,0},{},{},{},false});
        for(U32 i=0;i<count;++i)insert(i);
        for(InodeId i=1;i<=nodes_.size();++i){
            auto& n=at(i);if(!n.hard)continue;
            auto target=resolve(n.link);auto& t=at(target);
            if(t.hard||t.info.kind!=FileKind::regular||!t.item)throw std::runtime_error("invalid hard link");
            n.item=t.item;n.info.size=t.info.size;n.link.clear();n.hard=false;n.encrypted=t.encrypted;
        }
        source_->validate();
    }
    ~Backend()override{if(archive_)archive_->Close();}
    ArchiveInfo info()const override{return {format_,1,source_->size(),256u<<10,0};}
    FileInfo stat(InodeId id)const override{return at(id).info;}
    std::vector<DirectoryEntry> list(InodeId id)const override{
        const auto& n=at(id);if(n.info.kind!=FileKind::directory)throw std::invalid_argument("not a directory");
        std::vector<DirectoryEntry> out;out.reserve(n.children.size());
        for(const auto& [name,child]:n.children)out.push_back({name,at(child).info});return out;
    }
    std::string read_link(InodeId id)const override{const auto& n=at(id);if(n.info.kind!=FileKind::symlink)throw std::invalid_argument("not a symbolic link");return n.link;}
    void read_exact(InodeId id,U64 offset,std::span<std::byte> output)const override{
        const auto& n=at(id);
        if(n.info.kind!=FileKind::regular||!n.item||offset>n.info.size||output.size()>n.info.size-offset)throw std::out_of_range("7-Zip read outside file");
        if(n.encrypted&&!source_->archive_password())throw ArchivePasswordError(false);
        if(output.empty())return;
        std::lock_guard lock(mutex_);source_->validate();
        if(cached_&&*cached_==*n.item){std::copy_n(data_.data()+static_cast<std::size_t>(offset),output.size(),output.data());return;}
        if(n.info.size<=reserved_){
            cached_.reset();data_.resize(static_cast<std::size_t>(n.info.size));
            extract(*n.item,n.info.size,0,data_,n.encrypted);cached_=*n.item;
            std::copy_n(data_.data()+static_cast<std::size_t>(offset),output.size(),output.data());
        }else extract(*n.item,n.info.size,offset,output,n.encrypted);
        source_->validate();
    }
    bool check_password(std::stop_token stop={})const override{
        if(header_encrypted_)return true;
        const Node* candidate=nullptr;
        bool encrypted=false;
        for(const auto& n:nodes_)if(n.encrypted){
            encrypted=true;
            if(n.item&&n.info.kind==FileKind::regular&&(!candidate||n.info.size<candidate->info.size))candidate=&n;
        }
        if(!encrypted)return false;
        if(!source_->archive_password())throw ArchivePasswordError(false);
        if(!candidate)throw std::runtime_error("No readable encrypted member to validate");
        std::lock_guard lock(mutex_);source_->validate();
        extract(*candidate->item,candidate->info.size,0,{},true,stop);
        source_->validate();return true;
    }
    void validate_source()const override{source_->validate();}
    void validate_path()const override{source_->validate_path();}
    bool source_changed()const noexcept override{return source_->source_changed();}
    std::size_t cache_reservation_bytes()const noexcept override{return reserved_;}
private:
    void property(U32 item,PROPID prop,Variant& value){checked(archive_->GetProperty(item,prop,&value.value),"Cannot read archive property");}
    Node& at(InodeId id){return const_cast<Node&>(std::as_const(*this).at(id));}
    const Node& at(InodeId id)const{if(!id||id>nodes_.size())throw std::out_of_range("unknown archive inode");return nodes_[static_cast<std::size_t>(id-1)];}
    InodeId resolve(std::string_view name)const{
        InodeId id=1;for(const auto& part:path_parts(to_utf16(name))){auto i=at(id).children.find(part);if(i==at(id).children.end())throw std::runtime_error("missing hard-link target");id=i->second;}return id;
    }
    void insert(U32 item){
        Variant anti,deleted,alt;property(item,prop_anti,anti);property(item,prop_deleted,deleted);property(item,prop_altstream,alt);
        if(boolean(anti)||boolean(deleted)||boolean(alt))return;
        Variant path,folder,size,mtime,symlink,hardlink,posix,attrib,encrypted;
        property(item,prop_path,path);property(item,prop_dir,folder);property(item,prop_size,size);
        property(item,prop_mtime,mtime);property(item,prop_symlink,symlink);property(item,prop_hardlink,hardlink);
        property(item,prop_posix,posix);property(item,prop_attrib,attrib);property(item,prop_encrypted,encrypted);
        auto parts=path_parts(str(path));
        auto link=to_utf8(str(symlink)),hard=to_utf8(str(hardlink));
        auto mode=number(posix)&0170000;
        auto kind=boolean(folder)?FileKind::directory:!link.empty()?FileKind::symlink:
            (mode&&mode!=0100000&&mode!=0120000)||(number(attrib)&FILE_ATTRIBUTE_REPARSE_POINT)?FileKind::special:FileKind::regular;
        if(link.size()>65536||hard.size()>65536||link.find('\0')!=link.npos||hard.find('\0')!=hard.npos)throw std::runtime_error("invalid archive link");
        InodeId id=1;
        for(std::size_t i=0;i<parts.size();++i){
            bool leaf=i+1==parts.size();auto& parent=at(id);
            if(parent.info.kind!=FileKind::directory)throw std::runtime_error("conflicting archive path");
            auto it=parent.children.find(parts[i]);
            if(it!=parent.children.end()){
                id=it->second;if(leaf&&(at(id).info.kind!=kind||at(id).item))throw std::runtime_error("duplicate archive path");
            }else{
                if(nodes_.size()>=500000||parts[i].size()>64u*1024u*1024u-name_bytes_)throw std::length_error("archive metadata limit exceeded");
                name_bytes_+=parts[i].size();auto child=static_cast<InodeId>(nodes_.size()+1);parent.children.emplace(parts[i],child);
                nodes_.push_back({{child,leaf?kind:FileKind::directory,0,0},{},{},{},false});id=child;
            }
        }
        I64 time=0;if(mtime.value.vt==VT_FILETIME){
            U64 ticks=(static_cast<U64>(mtime.value.filetime.dwHighDateTime)<<32)|mtime.value.filetime.dwLowDateTime;
            time=std::clamp<I64>(static_cast<I64>(ticks/10000000)-11644473600LL,-11644473600LL,253402300799LL);
        }
        auto& n=at(id);n.info={id,kind,kind==FileKind::regular?number(size):kind==FileKind::symlink?link.size():0,time};
        n.item=item;n.encrypted=boolean(encrypted);n.hard=kind==FileKind::regular&&!hard.empty();n.link=n.hard?std::move(hard):std::move(link);
    }
    void extract(U32 item,U64 size,U64 offset,std::span<std::byte> output,bool encrypted,std::stop_token stop={})const{
        ComPtr<RangeSink> sink(new RangeSink(size,offset,output));ComPtr<ExtractCallback> callback(new ExtractCallback(source_,item,sink.get(),stop));
        auto hr=archive_->Extract(&item,1,0,callback.get());
        if(stop.stop_requested())throw std::runtime_error("operation cancelled");
        if(callback->password_failure())throw ArchivePasswordError(source_->archive_password()!=nullptr);
        checked(hr,"7-Zip decode failed");
        if(!callback->good()){
            if(encrypted)throw ArchivePasswordError(source_->archive_password()!=nullptr);
            throw std::runtime_error("7-Zip data validation failed");
        }
    }
    std::shared_ptr<const RandomAccessSource> source_;
    ArchiveFormat format_;std::size_t reserved_,name_bytes_=0;bool header_encrypted_=false;
    HandlerModule module_;ComPtr<InArchive> archive_;std::vector<Node> nodes_;
    mutable std::mutex mutex_;mutable std::optional<U32> cached_;mutable std::vector<std::byte> data_;
};
}
std::shared_ptr<const ArchiveBackend> open_sevenzip_backend(std::shared_ptr<const RandomAccessSource> source,
    ArchiveFormat format,std::size_t cache_bytes){
    return std::make_shared<Backend>(std::move(source),format,cache_bytes);
}
}
