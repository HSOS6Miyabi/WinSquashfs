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
struct SpannedSet {
    enum class Kind {zip,rar,part_rar};
    Kind kind;std::u16string base;unsigned width=0;
    std::u16string first()const{
        if(kind==Kind::zip)return base+u".zip";
        if(kind==Kind::rar)return base+u".rar";
        return base+u".part"+std::u16string(width-1,u'0')+u"1.rar";
    }
    bool accepts(std::u16string_view name)const{
        if(same_name(name,first()))return true;
        if(name.size()<=base.size()||!same_name(name.substr(0,base.size()),base))return false;
        auto tail=std::u16string(name.substr(base.size()));
        std::transform(tail.begin(),tail.end(),tail.begin(),lower);
        auto digits=[](std::u16string_view v){return !v.empty()&&std::all_of(v.begin(),v.end(),[](auto c){return c>=u'0'&&c<=u'9';});};
        if(kind==Kind::part_rar)
            return tail.size()==9+width&&tail.starts_with(u".part")&&tail.ends_with(u".rar")&&digits(std::u16string_view(tail).substr(5,width));
        if(kind==Kind::zip)return tail.size()>=4&&tail.size()<=7&&tail.starts_with(u".z")&&digits(std::u16string_view(tail).substr(2));
        return tail.size()==4&&tail[0]==u'.'&&tail[1]>=u'r'&&tail[1]<=u'z'&&digits(std::u16string_view(tail).substr(2));
    }
};
std::optional<SpannedSet> spanned_set(const fs::path& path,bool probe=true){
    auto name=path.filename().u16string(),folded=name;std::transform(folded.begin(),folded.end(),folded.begin(),lower);
    auto dot=folded.rfind(u'.');if(dot==folded.npos||!dot)return {};
    auto ext=std::u16string_view(folded).substr(dot);
    auto digits=[](std::u16string_view v){return !v.empty()&&std::all_of(v.begin(),v.end(),[](auto c){return c>=u'0'&&c<=u'9';});};
    if(ext==u".rar"){
        auto part=folded.rfind(u".part",dot);
        if(part!=folded.npos&&part&&dot>part+5&&dot-part-5<=5&&digits(std::u16string_view(folded).substr(part+5,dot-part-5)))
            return SpannedSet{SpannedSet::Kind::part_rar,name.substr(0,part),static_cast<unsigned>(dot-part-5)};
        return SpannedSet{SpannedSet::Kind::rar,name.substr(0,dot)};
    }
    if(ext==u".zip")return SpannedSet{SpannedSet::Kind::zip,name.substr(0,dot)};
    if(ext.size()>=4&&ext.size()<=7&&ext.starts_with(u".z")&&digits(ext.substr(2))){
        auto base=name.substr(0,dot);
        if(!probe||fs::exists(path.parent_path()/fs::path(base+u".zip")))return SpannedSet{SpannedSet::Kind::zip,base};
    }
    if(ext.size()==4&&ext[1]>=u'r'&&ext[1]<=u'z'&&digits(ext.substr(2)))
        return SpannedSet{SpannedSet::Kind::rar,name.substr(0,dot)};
    return {};
}
class VolumeSource final:public RandomAccessSource {
public:
    VolumeSource(std::shared_ptr<RandomAccessSource> primary,std::map<std::u16string,std::shared_ptr<RandomAccessSource>> parts,
        std::function<void()> validate_members={}):
        primary_(std::move(primary)),parts_(std::move(parts)),validate_members_(std::move(validate_members)){}
    std::uint64_t size()const noexcept override{return primary_->size();}
    std::string filename()const override{return primary_->filename();}
    std::unique_ptr<ReadSession> begin_read()const override{return primary_->begin_read();}
    bool has_archive_volumes()const noexcept override{return true;}
    std::shared_ptr<const RandomAccessSource> open_archive_volume(std::u16string_view name)const override{
        for(auto& [key,value]:parts_)if(same_name(key,name))return value;
        return {};
    }
    void validate()const override{primary_->validate();for(auto& p:parts_)p.second->validate();}
    void validate_path()const override{primary_->validate_path();for(auto& p:parts_)p.second->validate_path();if(validate_members_)validate_members_();}
    bool source_changed()const noexcept override{
        return primary_->source_changed()||std::any_of(parts_.begin(),parts_.end(),[](auto& p){return p.second->source_changed();});
    }
private:
    std::shared_ptr<RandomAccessSource> primary_;
    std::map<std::u16string,std::shared_ptr<RandomAccessSource>> parts_;
    std::function<void()> validate_members_;
};
std::shared_ptr<RandomAccessSource> open_volume_source(const fs::path& path,SourcePolicy policy) {
    auto primary=open_file_source(path,policy);
    auto set=spanned_set(path);
    if(!set)return primary;
    // Only the named volume family is accessible to a format handler.
    // Ordinary archives do not require enumeration of their parent directory.
    auto dir=fs::absolute(path).parent_path();
    auto next=set->kind==SpannedSet::Kind::zip?set->base+u".z01":
        set->kind==SpannedSet::Kind::rar?set->base+u".r00":
        set->base+u".part"+std::u16string(set->width-1,u'0')+u"2.rar";
    std::error_code ec;
    if(set->kind!=SpannedSet::Kind::part_rar&&!fs::exists(dir/fs::path(next),ec))return primary;
    std::map<std::u16string,std::shared_ptr<RandomAccessSource>> parts;
    for(const auto& entry:fs::directory_iterator(dir)){
        auto name=entry.path().filename().u16string();
        if(!set->accepts(name))continue;
        if(!fs::is_regular_file(entry.symlink_status()))throw std::runtime_error("Archive volume is not a regular file");
        if(parts.size()>=4096)throw std::length_error("Archive volume limit exceeded");
        auto part=same_name(name,path.filename().u16string())?primary:open_file_source(entry.path(),policy);
        parts.emplace(std::move(name),std::move(part));
    }
    return std::make_shared<VolumeSource>(std::move(primary),std::move(parts));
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
        for(auto& [index,member]:found){
            (void)index;
            add_part(open_file_source(member,policy));
        }
        const auto next=static_cast<unsigned>(found.size()+1);
        // The numbering width belongs to the set; do not confuse a distinct
        // set with a different width with a newly added part.
        auto next_name=part_name(part,next);
        if(auto p=numbered(next_name);p&&p->width==part.width)next_=directory/fs::path(next_name);
        validate_path();
    }
    SplitSource(std::u16string_view name,std::vector<std::shared_ptr<RandomAccessSource>> members,
        std::function<void()> validate_members):name_(filename_utf8(fs::path(name))),validate_members_(std::move(validate_members)){
        if(members.empty())throw std::invalid_argument("Missing split archive parts");
        for(auto& member:members)add_part(std::move(member));
        validate_path();
    }
    std::uint64_t size()const noexcept override{return ends_.back();}
    std::string filename()const override{return name_;}
    std::unique_ptr<ReadSession> begin_read()const override{return std::make_unique<Session>(shared_from_this());}
    void validate()const override{for(auto& p:parts_)p->validate();}
    void validate_path()const override{
        for(auto& p:parts_)p->validate_path();
        if(!next_.empty()&&fs::exists(next_))throw std::runtime_error("Split archive part set changed");
        if(validate_members_)validate_members_();
    }
    bool source_changed()const noexcept override{
        return std::any_of(parts_.begin(),parts_.end(),[](auto& p){return p->source_changed();});
    }
private:
    std::string name_;fs::path next_;
    std::vector<std::shared_ptr<RandomAccessSource>> parts_;
    std::vector<std::uint64_t> ends_;
    std::function<void()> validate_members_;
    void add_part(std::shared_ptr<RandomAccessSource> input){
        const auto total=ends_.empty()?0:ends_.back();
        if(!input||!input->size()||input->size()>static_cast<std::uint64_t>(INT64_MAX)-total)
            throw std::length_error("Invalid split archive size");
        ends_.push_back(total+input->size());parts_.push_back(std::move(input));
    }
};
#ifdef _WIN32
std::wstring credential_target(const fs::path& path){
    auto primary=path;
    if(auto part=numbered(path.filename().u16string()))primary=path.parent_path()/fs::path(part_name(*part,1));
    else if(auto set=spanned_set(path,false))primary=path.parent_path()/fs::path(set->first());
    auto full=fs::absolute(primary).lexically_normal().wstring();
    if(full.starts_with(L"\\\\?\\UNC\\"))full=L"\\\\"+full.substr(8);
    else if(full.starts_with(L"\\\\?\\"))full.erase(0,4);
    // Normalize aliases of the remote namespace lexically without opening
    // files through the WinFsp provider from inside a filesystem callback.
    if(full.starts_with(L"\\\\")){
        auto end=full.find(L'\\',2);
        if(end!=full.npos){
            auto host=std::u16string_view(reinterpret_cast<const char16_t*>(full.data()+2),end-2);
            if(same_name(host,u"$sfs")||same_name(host,u"sfs$")||same_name(host,u"sfs.localhost")){
                auto rest=full.substr(end+1);
                auto slash=rest.find(L'\\');
                auto first=std::u16string_view(reinterpret_cast<const char16_t*>(rest.data()),std::min(slash,rest.size()));
                if(slash!=rest.npos&&(same_name(first,u"root")||same_name(first,u"archives")))rest.erase(0,slash+1);
                auto protocol_end=rest.find(L'\\');
                auto protocol=std::u16string_view(reinterpret_cast<const char16_t*>(rest.data()),std::min(protocol_end,rest.size()));
                for(auto name:{u"dav",u"s3",u"ftp",u"ftps",u"sftp",u"scp"})
                    if(same_name(protocol,name)){full=L"\\\\$sfs\\"+rest;break;}
            }
        }
    }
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
    bool has_archive_volumes()const noexcept override{return inner_->has_archive_volumes();}
    std::shared_ptr<const RandomAccessSource> open_archive_volume(std::u16string_view name)const override{return inner_->open_archive_volume(name);}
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
bool is_numbered_archive_name(std::u16string_view name){
    if(numbered(name))return true;
    auto dot=name.rfind(u'.');if(dot==name.npos||dot==0)return false;
    auto ext=std::u16string(name.substr(dot));std::transform(ext.begin(),ext.end(),ext.begin(),lower);
    return ((ext.size()==4&&ext[1]>=u'r'&&ext[1]<=u'y')||(ext.size()>=4&&ext.size()<=7&&ext[1]==u'z'))&&std::all_of(ext.begin()+2,ext.end(),[](auto c){return c>=u'0'&&c<=u'9';});
}
bool may_have_archive_volumes(std::u16string_view name){
    return numbered(name).has_value()||spanned_set(fs::path(name),false).has_value();
}
ArchiveVolumePlan plan_archive_volumes(std::u16string_view name,const std::vector<std::u16string>& siblings){
    if(auto part=numbered(name)){
        std::map<unsigned,std::u16string> found;
        for(auto& sibling:siblings){
            auto candidate=numbered(sibling);
            if(!candidate||candidate->width!=part->width||!same_name(candidate->base,part->base))continue;
            if(candidate->index>4096||!found.emplace(candidate->index,sibling).second)
                throw std::runtime_error("Invalid or duplicate split archive part");
        }
        if(found.empty()||!found.contains(part->index)||!found.contains(1)||found.rbegin()->first!=found.size())
            throw std::runtime_error("Split archive has missing parts");
        ArchiveVolumePlan result{true,numbered(found.begin()->second)->base,{}};
        for(auto& [index,member]:found){(void)index;result.members.push_back(member);}
        return result;
    }
    if(auto set=spanned_set(fs::path(name),false)){
        std::vector<std::u16string> members;
        for(auto& sibling:siblings)if(set->accepts(sibling)){
            if(members.size()>=4096)throw std::length_error("Archive volume limit exceeded");
            if(std::any_of(members.begin(),members.end(),[&](auto& m){return same_name(m,sibling);}))
                throw std::runtime_error("Duplicate archive volume");
            members.push_back(sibling);
        }
        auto primary=std::find_if(members.begin(),members.end(),[&](auto& m){return same_name(m,set->first());});
        if(primary==members.end())throw std::runtime_error("Primary archive volume is missing");
        auto canonical=*primary;
        members.erase(primary);
        std::sort(members.begin(),members.end());
        members.insert(members.begin(),canonical);
        return {false,std::move(canonical),std::move(members)};
    }
    return {false,std::u16string(name),{std::u16string(name)}};
}
std::shared_ptr<RandomAccessSource> open_archive_volumes(const ArchiveVolumePlan& plan,
    const ArchiveVolumeOpener& open,std::function<void()> validate_members){
    if(plan.members.empty()||!open)throw std::invalid_argument("Missing archive volumes");
    if(plan.concatenated){
        std::vector<std::shared_ptr<RandomAccessSource>> members;
        members.reserve(plan.members.size());
        for(auto& name:plan.members)members.push_back(open(name));
        return std::make_shared<SplitSource>(plan.filename,std::move(members),std::move(validate_members));
    }
    auto primary=open(plan.members.front());
    if(!primary)throw std::runtime_error("Missing primary archive volume");
    if(plan.members.size()==1)return primary;
    std::map<std::u16string,std::shared_ptr<RandomAccessSource>> members;
    members.emplace(plan.members.front(),primary);
    for(std::size_t i=1;i<plan.members.size();++i){
        auto member=open(plan.members[i]);
        if(!member)throw std::runtime_error("Missing archive volume");
        members.emplace(plan.members[i],std::move(member));
    }
    return std::make_shared<VolumeSource>(std::move(primary),std::move(members),std::move(validate_members));
}
fs::path first_archive_part(const fs::path& path){
    if(auto part=numbered(path.filename().u16string()))return path.parent_path()/fs::path(part_name(*part,1));
    if(auto set=spanned_set(path)){
        auto name=path.filename().u16string(),first=set->first();
        std::transform(name.begin(),name.end(),name.begin(),lower);
        std::transform(first.begin(),first.end(),first.begin(),lower);
        if(name!=first)return path.parent_path()/fs::path(set->first());
    }
    return path;
}
std::shared_ptr<RandomAccessSource> with_archive_password(std::shared_ptr<RandomAccessSource> source,ArchivePasswordPtr password){
    if(!password)throw std::invalid_argument("Missing archive password");
    return std::make_shared<PasswordSource>(std::move(source),std::move(password));
}
std::shared_ptr<RandomAccessSource> open_archive_file_source(const fs::path& path,SourcePolicy policy,ArchivePasswordPtr password){
    auto part=numbered(path.filename().u16string());
    std::shared_ptr<RandomAccessSource> source=part?std::static_pointer_cast<RandomAccessSource>(std::make_shared<SplitSource>(path,*part,policy)):open_volume_source(first_archive_part(path),policy);
    if(password)return with_archive_password(std::move(source),std::move(password));
#ifdef _WIN32
    return with_saved_archive_password(path,std::move(source));
#else
    return source;
#endif
}
#ifdef _WIN32
std::shared_ptr<RandomAccessSource> with_saved_archive_password(const fs::path& path,std::shared_ptr<RandomAccessSource> source){
    auto target=credential_target(path);
    auto saved=load_password(target);
    return std::make_shared<PasswordSource>(std::move(source),std::move(saved),std::move(target));
}
void save_archive_password(const fs::path& path,const ArchivePassword& password,bool remember){
    auto target=credential_target(path);
    CREDENTIALW credential{};credential.Type=CRED_TYPE_GENERIC;credential.TargetName=target.data();
    credential.CredentialBlobSize=static_cast<DWORD>(password.value().size());
    credential.CredentialBlob=reinterpret_cast<LPBYTE>(const_cast<char*>(password.value().data()));
    credential.Persist=remember?CRED_PERSIST_LOCAL_MACHINE:CRED_PERSIST_SESSION;
    if(!CredWriteW(&credential,0))throw std::system_error(static_cast<int>(GetLastError()),std::system_category(),"Save archive credential");
}
void forget_archive_password(const fs::path& path){
    auto target=credential_target(path);
    if(!CredDeleteW(target.c_str(),CRED_TYPE_GENERIC,0)&&GetLastError()!=ERROR_NOT_FOUND)
        throw std::system_error(static_cast<int>(GetLastError()),std::system_category(),"Remove archive credential");
}
#endif
}
