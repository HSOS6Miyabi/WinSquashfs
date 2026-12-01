// SPDX-License-Identifier: GPL-3.0-only
#include "udf_backend.hpp"
#include "archive_tree.hpp"
#include "udfread.h"
#include "blockinput.h"
#include <exception>
#include <limits>
#include <mutex>
#include <unordered_set>

namespace archivefs {
namespace {
constexpr std::uint64_t block_size=UDF_BLOCK_SIZE;
constexpr std::size_t entry_limit=1u<<20;
struct Input : udfread_block_input {
    explicit Input(std::shared_ptr<const RandomAccessSource> source):udfread_block_input{},source_(std::move(source)) {
        if(source_->size()/block_size>UINT32_MAX || source_->size()%block_size)
            throw std::runtime_error("invalid UDF image length");
        blocks_=static_cast<std::uint32_t>(source_->size()/block_size);
        size=[](udfread_block_input* p){return static_cast<Input*>(p)->blocks_;};
        read=[](udfread_block_input* p,std::uint32_t lba,void* buf,std::uint32_t blocks,int)->int {
            auto& self=*static_cast<Input*>(p);
            if(self.error_||!self.session_||!buf||lba>=self.blocks_||!blocks)return -1;
            auto n=std::min({blocks,self.blocks_-lba,static_cast<std::uint32_t>((1u<<20)/block_size)});
            try {
                if(++self.calls_>entry_limit || (self.bytes_+=n*block_size)>(512ull<<20))
                    throw std::runtime_error("UDF operation exceeds metadata or read limit");
                self.session_->read_exact(static_cast<std::uint64_t>(lba)*block_size,
                    {static_cast<std::byte*>(buf),static_cast<std::size_t>(n*block_size)});
                return static_cast<int>(n);
            } catch(...) {self.error_=std::current_exception();return -1;}
        };
    }
    void begin(){error_=nullptr;calls_=0;bytes_=0;session_=source_->begin_read();}
    void check()const{if(error_)std::rethrow_exception(error_);}
    void finish(){check();session_->finish();session_.reset();}
    void reset()noexcept{session_.reset();}
    std::shared_ptr<const RandomAccessSource> source_;
private:
    std::uint32_t blocks_=0;
    std::unique_ptr<ReadSession> session_;
    std::exception_ptr error_;
    std::uint64_t calls_=0,bytes_=0;
};

struct Scope {
    Input& input;
    explicit Scope(Input& in):input(in){input.begin();}
    ~Scope(){input.reset();}
    void finish(){input.finish();}
};
using Volume=std::unique_ptr<udfread,decltype(&udfread_close)>;
using Directory=std::unique_ptr<UDFDIR,decltype(&udfread_closedir)>;
using File=std::unique_ptr<UDFFILE,decltype(&udfread_file_close)>;

// UDF uses modified UTF-8 for names, including UTF-16 surrogate code units.
std::string display_name(std::string_view raw) {
    std::u16string units;
    for(std::size_t i=0;i<raw.size();) {
        auto c=static_cast<unsigned char>(raw[i++]);
        if(c<0x80){units.push_back(c);continue;}
        unsigned count=c>=0xe0&&c<0xf0?2:c>=0xc0&&c<0xe0?1:0;
        if(!count||i+count>raw.size())throw std::runtime_error("invalid UDF filename encoding");
        unsigned value=c&(count==2?0x0f:0x1f);
        for(unsigned j=0;j<count;++j){auto t=static_cast<unsigned char>(raw[i++]);if((t&0xc0)!=0x80)throw std::runtime_error("invalid UDF filename encoding");value=(value<<6)|(t&0x3f);}
        if((count==1&&value<0x80&&value!=0)||(count==2&&value<0x800))throw std::runtime_error("invalid UDF filename encoding");
        units.push_back(static_cast<char16_t>(value));
    }
    // Embedded NUL is represented as a literal escape to preserve a valid
    // Windows pathname; escape percent too so the mapping is unambiguous.
    std::u16string escaped;
    for(auto c:units){
        if(c==0)escaped+=u"%00";
        else if(c==u'%')escaped+=u"%25";
        else escaped.push_back(c);
    }
    return to_utf8(escaped);
}

struct Node {FileInfo info; InodeId parent; std::string raw,name;std::vector<InodeId> children;};
class UdfBackend final:public ArchiveBackend {
public:
    explicit UdfBackend(std::shared_ptr<const RandomAccessSource> source):input_(std::move(source)),volume_(udfread_init(),udfread_close) {
        if(!volume_)throw std::bad_alloc();
        Scope scope(input_);
        if(udfread_open_input(volume_.get(),&input_)!=0){input_.check();throw std::runtime_error("cannot open UDF volume");}
        Directory root(udfread_opendir(volume_.get(),"/"),udfread_closedir);
        if(!root){input_.check();throw std::runtime_error("cannot open UDF root");}
        nodes_.push_back({{1,FileKind::directory,0,0},0,{},{},{}});
        index(root.get(),1,0);
        scope.finish();
    }
    ArchiveInfo info()const override{return {ArchiveFormat::udf,1,input_.source_->size(),65536,0};}
    FileInfo stat(InodeId id)const override{return node(id).info;}
    std::vector<DirectoryEntry> list(InodeId id)const override {
        auto& n=node(id);
        if(n.info.kind!=FileKind::directory)throw std::invalid_argument("not a UDF directory");
        std::vector<DirectoryEntry> entries;entries.reserve(n.children.size());
        for(auto child:n.children){auto& c=node(child);entries.push_back({c.name,c.info});}
        return entries;
    }
    void read_exact(InodeId id,std::uint64_t offset,std::span<std::byte> output)const override{
        const auto& n=node(id);
        if(n.info.kind!=FileKind::regular||offset>n.info.size||output.size()>n.info.size-offset)
            throw std::out_of_range("UDF read outside file");
        if(output.empty())return;
        std::lock_guard lock(mutex_);
        Scope scope(input_);
        std::vector<InodeId> parents;
        for(auto p=n.parent;p>1;p=node(p).parent)parents.push_back(p);
        Directory dir(udfread_opendir(volume_.get(),"/"),udfread_closedir);
        for(auto i=parents.rbegin();dir&&i!=parents.rend();++i)
            dir.reset(udfread_opendir_at(dir.get(),node(*i).raw.c_str()));
        if(!dir){input_.check();throw std::runtime_error("cannot reopen UDF directory");}
        File file(udfread_file_openat(dir.get(),n.raw.c_str()),udfread_file_close);
        if(!file||udfread_file_seek(file.get(),static_cast<std::int64_t>(offset),UDF_SEEK_SET)!=static_cast<std::int64_t>(offset)){
            input_.check();throw std::runtime_error("cannot seek UDF file");
        }
        while(!output.empty()){
            auto count=std::min(output.size(),std::size_t{1u<<20});
            auto got=udfread_file_read(file.get(),output.data(),count);
            input_.check();
            if(got<=0||static_cast<std::size_t>(got)>count)throw std::runtime_error("short UDF file read");
            output=output.subspan(static_cast<std::size_t>(got));
        }
        scope.finish();
    }
    void validate_source()const override{input_.source_->validate();}
    void validate_path()const override{input_.source_->validate_path();}
    bool source_changed()const noexcept override{return input_.source_->source_changed();}
private:
    const Node& node(InodeId id)const{
        if(!id||id>nodes_.size())throw std::out_of_range("unknown UDF inode");
        return nodes_[static_cast<std::size_t>(id-1)];
    }
    void index(UDFDIR* dir,InodeId parent,unsigned depth){
        if(depth>=128)throw std::runtime_error("UDF directory depth limit exceeded");
        udfread_dirent entry{};
        std::unordered_set<std::string> names;
        while(udfread_readdir(dir,&entry)){
            input_.check();
            if(!entry.d_name)throw std::runtime_error("invalid UDF directory entry");
            std::string raw(entry.d_name);
            if(raw=="."||raw=="..")continue;
            if(raw.empty()||!names.insert(raw).second||nodes_.size()>=entry_limit)
                throw std::runtime_error("invalid or excessive UDF directory entries");
            auto name=display_name(raw);
            InodeId id=nodes_.size()+1;
            FileInfo fi{id,FileKind::special,0,0};
            if(entry.d_type==UDF_DT_DIR){
                fi.kind=FileKind::directory;
                Directory child(udfread_opendir_at(dir,raw.c_str()),udfread_closedir);
                if(!child){input_.check();throw std::runtime_error("cannot read UDF subdirectory");}
                nodes_.push_back({fi,parent,std::move(raw),std::move(name),{}});
                nodes_[static_cast<std::size_t>(parent-1)].children.push_back(id);
                index(child.get(),id,depth+1);
            }else{
                if(entry.d_type==UDF_DT_REG){
                    File file(udfread_file_openat(dir,raw.c_str()),udfread_file_close);
                    auto length=file?udfread_file_size(file.get()):-1;
                    if(length<0||static_cast<std::uint64_t>(length)>static_cast<std::uint64_t>(UINT32_MAX)*block_size){
                        input_.check();throw std::runtime_error("invalid UDF file size");
                    }
                    fi.kind=FileKind::regular;fi.size=static_cast<std::uint64_t>(length);
                }
                nodes_.push_back({fi,parent,std::move(raw),std::move(name),{}});
                nodes_[static_cast<std::size_t>(parent-1)].children.push_back(id);
            }
        }
        input_.check();
    }
    mutable Input input_;
    Volume volume_;
    std::vector<Node> nodes_;
    mutable std::mutex mutex_;
};
}
std::shared_ptr<const ArchiveBackend> open_udf_backend(std::shared_ptr<const RandomAccessSource> source){
    return std::make_shared<UdfBackend>(std::move(source));
}
}
