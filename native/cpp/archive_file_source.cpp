// SPDX-License-Identifier: GPL-3.0-only
#include "archive_file_source.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <limits>
#include <map>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#include <wincred.h>
#endif

namespace archivefs {
namespace fs=std::filesystem;
namespace {
void erase_secret(std::string& s)noexcept{
    volatile char* p=s.data();
    for(std::size_t i=0;i<s.size();++i)p[i]=0;
}
struct NumberedPart {std::u16string base;unsigned index,width;};
char16_t lower(char16_t c)noexcept{return c>=u'A'&&c<=u'Z'?static_cast<char16_t>(c+32):c;}
bool same_name(std::u16string_view a,std::u16string_view b){
#ifdef _WIN32
    return CompareStringOrdinal(reinterpret_cast<LPCWCH>(a.data()),static_cast<int>(a.size()),
        reinterpret_cast<LPCWCH>(b.data()),static_cast<int>(b.size()),TRUE)==CSTR_EQUAL;
#else
    return a==b;
#endif
}
std::optional<NumberedPart> numbered(std::u16string_view name){
    auto dot=name.rfind(u'.');
    if(dot==name.npos||name.size()-dot-1<3||name.size()-dot-1>5)return {};
    unsigned index=0;
    for(auto c:name.substr(dot+1)){if(c<u'0'||c>u'9')return {};index=index*10+static_cast<unsigned>(c-u'0');}
    if(!index)return {};
    auto base=name.substr(0,dot);
    auto extension=base.rfind(u'.');
    if(extension==base.npos)return {};
    auto ext=std::u16string(base.substr(extension));
    std::transform(ext.begin(),ext.end(),ext.begin(),lower);
    constexpr std::u16string_view allowed[]={u".zip",u".zipx",u".7z",u".tar",u".tgz",u".tbz",u".tbz2",u".txz",u".tzst",u".tlz",u".gz",u".bz2",u".xz",u".zst",u".lz4",u".lz",u".lzma",u".z",u".cpio",u".cab",u".iso",u".udf",u".squashfs",u".sqfs",u".sfs",u".dwarfs",u".erofs",u".ar",u".lha",u".lzh"};
    if(std::find(std::begin(allowed),std::end(allowed),ext)==std::end(allowed))return {};
    return NumberedPart{std::u16string(base),index,static_cast<unsigned>(name.size()-dot-1)};
}
std::u16string part_name(const NumberedPart& p,unsigned index){
    auto digits=std::to_string(index);std::u16string out=p.base+u".";
    if(digits.size()<p.width)out.append(p.width-digits.size(),u'0');
    for(char c:digits)out+=static_cast<char16_t>(c);
    return out;
}
std::string filename_utf8(const fs::path& path){
    auto name=path.filename().u8string();return {reinterpret_cast<const char*>(name.data()),name.size()};
}
class SplitSource final:public RandomAccessSource,public std::enable_shared_from_this<SplitSource>{
    class Session final:public ReadSession{
    public:
        explicit Session(std::shared_ptr<const SplitSource> owner):owner_(std::move(owner)){owner_->validate();}
        void read_exact(std::uint64_t offset,std::span<std::byte> bytes)const override{read_exact_progress(offset,bytes,{});}
        void read_exact_progress(std::uint64_t offset,std::span<std::byte> bytes,const SeekProgress& progress)const override{
            if(offset>owner_->size()||bytes.size()>owner_->size()-offset)throw std::out_of_range("Split archive read outside file");
            while(!bytes.empty()){
                auto i=static_cast<std::size_t>(std::upper_bound(owner_->ends_.begin(),owner_->ends_.end(),offset)-owner_->ends_.begin());
                auto start=i?owner_->ends_[i-1]:0;
                auto count=static_cast<std::size_t>(std::min<std::uint64_t>(bytes.size(),owner_->ends_[i]-offset));
                auto session=owner_->parts_[i]->begin_read();
                session->read_exact_progress(offset-start,bytes.first(count),progress?[&](std::uint64_t p){progress(start+p);}:SeekProgress{});
                session->finish();offset+=count;bytes=bytes.subspan(count);
            }
        }
        void finish()override{owner_->validate();}
    private:std::shared_ptr<const SplitSource> owner_;
    };
public:
    SplitSource(const fs::path& path,const NumberedPart& part,SourcePolicy policy):name_(filename_utf8(fs::path(part.base))){
        std::map<unsigned,fs::path> found;
        const auto directory=fs::absolute(path).parent_path();
        for(const auto& entry:fs::directory_iterator(directory)){
            auto p=numbered(entry.path().filename().u16string());
            if(!p||p->width!=part.width||!same_name(p->base,part.base))continue;
            if(p->index>4096||!entry.is_regular_file()||!found.emplace(p->index,entry.path()).second)
                throw std::runtime_error("Invalid or duplicate split archive part");
        }
        if(found.empty()||!found.contains(part.index)||!found.contains(1)||found.rbegin()->first!=found.size())
            throw std::runtime_error("Split archive has missing parts");
        std::uint64_t total=0;
        for(auto& [index,member]:found){
            (void)index;
            auto input=open_file_source(member,policy);
            if(!input->size()||input->size()>static_cast<std::uint64_t>(INT64_MAX)-total)
                throw std::length_error("Invalid split archive size");
            total+=input->size();ends_.push_back(total);parts_.push_back(std::move(input));
        }
        const auto next=static_cast<unsigned>(found.size()+1);
        // The numbering width belongs to the set; do not confuse a distinct
        // set with a different width with a newly added part.
        auto next_name=part_name(part,next);
        if(auto p=numbered(next_name);p&&p->width==part.width)next_=directory/fs::path(next_name);
        validate_path();
    }
    std::uint64_t size()const noexcept override{return ends_.back();}
    std::string filename()const override{return name_;}
    std::unique_ptr<ReadSession> begin_read()const override{return std::make_unique<Session>(shared_from_this());}
    void validate()const override{for(auto& p:parts_)p->validate();}
    void validate_path()const override{
        for(auto& p:parts_)p->validate_path();
        if(!next_.empty()&&fs::exists(next_))throw std::runtime_error("Split archive part set changed");
    }
    bool source_changed()const noexcept override{
        return std::any_of(parts_.begin(),parts_.end(),[](auto& p){return p->source_changed();});
    }
private:
    std::string name_;fs::path next_;
    std::vector<std::shared_ptr<RandomAccessSource>> parts_;
    std::vector<std::uint64_t> ends_;
};
#ifdef _WIN32
std::wstring credential_target(const fs::path& path){
    auto full=fs::absolute(first_archive_part(path)).lexically_normal().wstring();
    if(full.starts_with(L"\\\\?\\UNC\\"))full=L"\\\\"+full.substr(8);
    else if(full.starts_with(L"\\\\?\\"))full.erase(0,4);
    if(full.empty()||full.size()>32700)throw std::invalid_argument("Invalid archive credential path");
    const auto length=static_cast<int>(full.size());
    auto n=LCMapStringEx(LOCALE_NAME_INVARIANT,LCMAP_UPPERCASE,full.data(),length,nullptr,0,nullptr,nullptr,0);
    if(!n)throw std::system_error(static_cast<int>(GetLastError()),std::system_category(),"Normalize archive credential path");
    std::wstring normalized(static_cast<std::size_t>(n),L'\0');
    if(LCMapStringEx(LOCALE_NAME_INVARIANT,LCMAP_UPPERCASE,full.data(),length,normalized.data(),n,nullptr,nullptr,0)!=n)
        throw std::runtime_error("Cannot normalize archive credential path");
    return L"WinArchiveFSPro:archive:"+normalized;
}
ArchivePasswordPtr load_password(const std::wstring& target){
    PCREDENTIALW value=nullptr;
    if(!CredReadW(target.c_str(),CRED_TYPE_GENERIC,0,&value)){
        auto error=GetLastError();
        if(error==ERROR_NOT_FOUND)return {};
        throw std::system_error(static_cast<int>(error),std::system_category(),"Read archive credential");
    }
    struct Free{PCREDENTIALW value;~Free(){if(value->CredentialBlob)SecureZeroMemory(value->CredentialBlob,value->CredentialBlobSize);CredFree(value);}} free{value};
    if(!value->CredentialBlob||!value->CredentialBlobSize||value->CredentialBlobSize>1024)
        throw std::runtime_error("Invalid saved archive credential");
    return std::make_shared<ArchivePassword>(std::string(reinterpret_cast<const char*>(value->CredentialBlob),value->CredentialBlobSize));
}
#endif
class PasswordSource final:public RandomAccessSource{
public:
    PasswordSource(std::shared_ptr<RandomAccessSource> inner,ArchivePasswordPtr password
#ifdef _WIN32
        ,std::wstring target={}
#endif
    ):inner_(std::move(inner)),password_(std::move(password))
#ifdef _WIN32
        ,target_(std::move(target))
#endif
    {if(!inner_)throw std::invalid_argument("Missing archive source");}
    std::uint64_t size()const noexcept override{return inner_->size();}
    std::string filename()const override{return inner_->filename();}
    const char* archive_password()const noexcept override{return password_?password_->c_str():nullptr;}
    std::unique_ptr<ReadSession> begin_read()const override{check(false);return inner_->begin_read();}
    void validate()const override{check(false);inner_->validate();}
    void validate_path()const override{check(true);inner_->validate_path();}
    bool source_changed()const noexcept override{
#ifdef _WIN32
        if(!target_.empty()&&(invalid_.load()||now()>=next_check_.load()))return true;
#endif
        return inner_->source_changed();
    }
private:
    void check(bool force)const{
#ifdef _WIN32
        if(target_.empty())return;
        if(invalid_.load())throw std::runtime_error("Archive credential changed");
        if(!force&&now()<next_check_.load())return;
        std::lock_guard lock(mutex_);
        if(invalid_.load())throw std::runtime_error("Archive credential changed");
        if(!force&&now()<next_check_.load())return;
        auto current=load_password(target_);
        if(static_cast<bool>(current)!=static_cast<bool>(password_)||(current&&current->value()!=password_->value())){
            invalid_.store(true);throw std::runtime_error("Archive credential changed");
        }
        next_check_.store(now()+1000);
#else
        (void)force;
#endif
    }
    std::shared_ptr<RandomAccessSource> inner_;
    ArchivePasswordPtr password_;
#ifdef _WIN32
    using Clock=std::chrono::steady_clock;
    static std::int64_t now()noexcept{return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count();}
    std::wstring target_;
    mutable std::mutex mutex_;
    mutable std::atomic<std::int64_t> next_check_{0};
    mutable std::atomic<bool> invalid_{false};
#endif
};
}
ArchivePassword::ArchivePassword(std::string value):value_(std::move(value)){
    if(value_.empty()||value_.size()>1024||value_.find('\0')!=value_.npos){erase_secret(value_);throw std::invalid_argument("Invalid archive password length");}
}
ArchivePassword::~ArchivePassword(){erase_secret(value_);}
bool is_numbered_archive_name(std::u16string_view name){return numbered(name).has_value();}
fs::path first_archive_part(const fs::path& path){
    if(auto part=numbered(path.filename().u16string()))return path.parent_path()/fs::path(part_name(*part,1));
    return path;
}
std::shared_ptr<RandomAccessSource> with_archive_password(std::shared_ptr<RandomAccessSource> source,ArchivePasswordPtr password){
    if(!password)throw std::invalid_argument("Missing archive password");
    return std::make_shared<PasswordSource>(std::move(source),std::move(password));
}
std::shared_ptr<RandomAccessSource> open_archive_file_source(const fs::path& path,SourcePolicy policy,ArchivePasswordPtr password){
    auto part=numbered(path.filename().u16string());
    std::shared_ptr<RandomAccessSource> source=part?std::static_pointer_cast<RandomAccessSource>(std::make_shared<SplitSource>(path,*part,policy)):open_file_source(path,policy);
    if(password)return with_archive_password(std::move(source),std::move(password));
#ifdef _WIN32
    auto target=credential_target(path);
    auto saved=load_password(target);
    return std::make_shared<PasswordSource>(std::move(source),std::move(saved),std::move(target));
#else
    return source;
#endif
}
#ifdef _WIN32
void save_archive_password(const fs::path& path,const ArchivePassword& password){
    auto target=credential_target(path);
    CREDENTIALW credential{};credential.Type=CRED_TYPE_GENERIC;credential.TargetName=target.data();
    credential.CredentialBlobSize=static_cast<DWORD>(password.value().size());
    credential.CredentialBlob=reinterpret_cast<LPBYTE>(const_cast<char*>(password.value().data()));
    credential.Persist=CRED_PERSIST_LOCAL_MACHINE;
    if(!CredWriteW(&credential,0))throw std::system_error(static_cast<int>(GetLastError()),std::system_category(),"Save archive credential");
}
void forget_archive_password(const fs::path& path){
    auto target=credential_target(path);
    if(!CredDeleteW(target.c_str(),CRED_TYPE_GENERIC,0)&&GetLastError()!=ERROR_NOT_FOUND)
        throw std::system_error(static_cast<int>(GetLastError()),std::system_category(),"Remove archive credential");
}
#endif
}
