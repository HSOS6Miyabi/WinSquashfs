// SPDX-License-Identifier: GPL-3.0-only
#include "remote_projection.hpp"
#include "remote_cache_profiles.hpp"
#include "archive_file_source.hpp"
#include "remote_control.hpp"
#include "remote_recovery.hpp"
#include "remote_unc_path.hpp"
#include "remote_ftp_timestamp.hpp"
#include <array>
#include <atomic>
#include <chrono>
#include <thread>
#include <cstring>
#include <iostream>
#ifdef ARCHIVEFS_WITH_WINFSP
#include "winfsp_native.hpp"
#include <windows.h>
#endif
using namespace archivefs;
namespace {
void check(bool b,const char* message){if(!b)throw std::runtime_error(message);}
class TimestampTransport final:public RemoteTransport{
public:
    explicit TimestampTransport(std::string revision):revision_(std::move(revision)){}
    std::atomic<unsigned> version{1};
    unsigned stats=0;
    RemoteStat stat(std::string_view path)override{
        if(path=="/")return {"",true,0,0,{}};
        if(path=="/timestamp.squashfs"){++stats;return {"timestamp.squashfs",false,32,version.load(),revision_};}
        throw RemoteFailure(RemoteError::missing,"Missing timestamp test file");
    }
    std::vector<RemoteStat> list(std::string_view path)override{
        check(path=="/","timestamp test listing");
        return {stat("/timestamp.squashfs")};
    }
    void read(std::string_view path,std::uint64_t offset,std::span<std::byte> out,std::string_view)override{
        check(path=="/timestamp.squashfs"&&offset<=32&&out.size()<=32-offset,"timestamp test read");
        std::fill(out.begin(),out.end(),static_cast<std::byte>(version.load()));
    }
    void replace(std::string_view,std::uint64_t,const RemoteInput&,std::string_view,bool)override{throw std::logic_error("unexpected replace");}
    void mkdir(std::string_view)override{throw std::logic_error("unexpected mkdir");}
    void remove(std::string_view,bool)override{throw std::logic_error("unexpected remove");}
    void rename(std::string_view,std::string_view,bool)override{throw std::logic_error("unexpected rename");}
    bool supports_versioned_copy()const noexcept override{return true;}
private:
    const std::string revision_;
};
class TimestampBackend final:public ArchiveBackend{
public:
    explicit TimestampBackend(std::shared_ptr<const RandomAccessSource> source):source_(std::move(source)){}
    ArchiveInfo info()const override{return {ArchiveFormat::squashfs,1,source_->size(),4096};}
    FileInfo stat(InodeId id)const override{
        if(id==1)return {1,FileKind::directory,0,0};
        if(id==2)return {2,FileKind::regular,source_->size(),0};
        throw std::out_of_range("timestamp test inode");
    }
    std::vector<DirectoryEntry> list(InodeId id)const override{
        check(id==1,"timestamp test directory");
        return {{"member.bin",stat(2)}};
    }
    void read_exact(InodeId id,std::uint64_t offset,std::span<std::byte> out)const override{
        check(id==2,"timestamp test member");
        source_->read_exact(offset,out);
    }
    void validate_source()const override{source_->validate();}
    void validate_path()const override{source_->validate_path();}
    bool source_changed()const noexcept override{return source_->source_changed();}
private:
    std::shared_ptr<const RandomAccessSource> source_;
};
void test_timestamp_generations(const std::filesystem::path& cache){
    for(const auto& revision:{std::string{},std::string{"stable"}}){
        auto transport=std::make_shared<TimestampTransport>(revision);
        RemoteConnection c;c.name="timestamp";c.endpoint="http://localhost";c.read_only=true;
        c.metadata_seconds=0;c.read_cache_mib=1;
        auto raw=remote_projection(RemoteProtocol::dav,{c},cache,{},[transport](RemoteConnection){return transport;});
        ArchiveSourceOpener opener=[](auto source){
            return std::make_shared<ArchiveTree>(std::make_shared<ArchiveReader>(
                std::make_shared<TimestampBackend>(std::move(source)),1024,32));
        };
        auto pool=std::make_shared<ImagePool>(
            [](const std::filesystem::path&,SourcePolicy)->std::shared_ptr<ArchiveTree>{throw std::logic_error("unexpected local archive");},
            ImagePool::Settings{},opener);
        auto view=remote_archive_projection(raw,pool);
        auto file=raw->open(u"\\timestamp\\timestamp.squashfs");
        const auto member_path=u"\\timestamp\\timestamp.squashfs\\member.bin";
        auto member=view->open(member_path);
        std::array<std::byte,4> bytes{};
        check(file&&member&&view->read(member,0,bytes)==bytes.size()&&bytes.front()==std::byte{1},"initial remote archive contents");
        check(raw->read(file,0,bytes)==bytes.size()&&bytes.front()==std::byte{1},"initial remote file contents");
        transport->version.store(2);
        bool stale=false;
        try{view->read(member,0,bytes);}catch(const RemoteFailure& e){stale=e.code()==RemoteError::conflict;}
        check(stale,"modified timestamp retires old archive generation");
        check(raw->read(file,0,bytes)==bytes.size()&&bytes.front()==std::byte{2},"updated raw remote contents");
        auto fresh=view->open(member_path);
        check(fresh&&view->read(fresh,0,bytes)==bytes.size()&&bytes.front()==std::byte{2},"reopened archive uses new remote data");
        // Opening from a new listing must also update the generation.
        transport->version.store(3);
        auto latest=view->open(member_path);
        check(latest&&view->read(latest,0,bytes)==bytes.size()&&bytes.front()==std::byte{3},"listing detects modified timestamp");
    }
    std::cout<<"PASS remote timestamp-based cache and archive generation invalidation\n";
}
void test_metadata_lifetime(const std::filesystem::path& cache){
    auto transport=std::make_shared<TimestampTransport>("\"stable\"");
    RemoteConnection c;c.name="metadata";c.endpoint="http://localhost";c.read_only=true;
    c.metadata_seconds=2;c.read_cache_mib=1;
    auto raw=remote_projection(RemoteProtocol::dav,{c},cache,{},[transport](RemoteConnection){return transport;});
    const auto path=u"\\metadata\\timestamp.squashfs";
    auto first=raw->open(path);
    check(first&&raw->query_info(first).modified==1,"initial cached metadata");
    const auto initial_stats=transport->stats;
    std::this_thread::sleep_for(std::chrono::milliseconds(1200));
    auto second=raw->open(path);
    check(second&&raw->query_info(second).modified==1&&transport->stats==initial_stats,"directory cache reused within lifetime");
    transport->version.store(2);
    std::this_thread::sleep_for(std::chrono::milliseconds(1000));
    check(raw->query_info(first).modified==2&&transport->stats>initial_stats,"cached lookup does not extend metadata lifetime");
    auto third=raw->open(path);
    check(third&&raw->query_info(third).modified==2,"refreshed metadata is visible");
    transport->version.store(3);
    check(static_cast<bool>(raw->prepare_offload(third,0,32)),"fresh metadata for server-side copy");
    auto reopened=raw->open(path);
    check(reopened&&raw->query_info(reopened).modified==3,"cached listing cannot replace newer server metadata");
    std::cout<<"PASS remote metadata lifetime and fresh metadata precedence\n";
}
class FlushProjection final:public Projection{
public:
    explicit FlushProjection(bool fail):fail_(fail){}
    unsigned calls=0;
    ProjectedNodePtr open(std::u16string_view)const override{return {};}
    std::vector<ProjectedNodePtr> list(const ProjectedNodePtr&)const override{return {};}
    std::uint64_t capacity()const override{return 0;}
    void flush(const ProjectedNodePtr&)override{
        ++calls;
        if(fail_)throw RemoteFailure(RemoteError::offline,"Test flush failure");
    }
private:
    bool fail_;
};
void test_namespace_flush(){
    auto first=std::make_shared<FlushProjection>(true),second=std::make_shared<FlushProjection>(false);
    auto ns=namespace_projection();ns->replace_routes({{u"a",first},{u"b",second}});
    bool failed=false;
    try{ns->flush({});}catch(const RemoteFailure& e){failed=e.code()==RemoteError::offline;}
    check(failed&&first->calls==1&&second->calls==1,"namespace flush attempts all routes");
}
#ifdef ARCHIVEFS_WITH_WINFSP
void mounted_test(const std::shared_ptr<Projection>& p,const std::shared_ptr<Projection>& n){
    NativeMount dav(p,u"",u"\\\\afw$\\dav");
    NativeMount root(n,u"",u"\\\\afw$\\root");
    namespace fs=std::filesystem;
    fs::path dir(L"\\\\afw$\\dav\\test");
    check(fs::is_directory(dir),"mounted connection directory");
    check(fs::is_directory(L"\\\\afw$\\root\\dav\\test"),"mounted namespace directory");
    check(fs::exists(dir/L"a.txt"),"mounted file exists");
    struct Handle{
        HANDLE value;
        ~Handle(){if(value!=INVALID_HANDLE_VALUE)CloseHandle(value);}
        void close(){check(CloseHandle(value)!=0,"close remote file");value=INVALID_HANDLE_VALUE;}
    };
    auto open=[](const fs::path& path,DWORD disposition){
        HANDLE h=CreateFileW(path.c_str(),GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,disposition,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(h==INVALID_HANDLE_VALUE)throw std::system_error(static_cast<int>(GetLastError()),std::system_category(),"Open mounted remote file");
        return Handle{h};
    };
    auto seek=[](HANDLE h,LONGLONG position){LARGE_INTEGER pos{};pos.QuadPart=position;check(SetFilePointerEx(h,pos,nullptr,FILE_BEGIN)!=0,"seek remote file");};
    auto file=open(dir/L"a.txt",OPEN_EXISTING);DWORD done=0;char data[4]{};
    seek(file.value,2);check(ReadFile(file.value,data,4,&done,nullptr)&&done==4&&!std::memcmp(data,"2345",4),"mounted positioned read");
    seek(file.value,3);check(WriteFile(file.value,"AB",2,&done,nullptr)&&done==2,"mounted positioned write");check(FlushFileBuffers(file.value)!=0,"mounted flush");
    seek(file.value,2);check(ReadFile(file.value,data,4,&done,nullptr)&&done==4&&!std::memcmp(data,"2AB5",4),"mounted read after write");
    seek(file.value,6);check(SetEndOfFile(file.value)!=0,"mounted truncate");check(FlushFileBuffers(file.value)!=0,"mounted truncate flush");file.close();
    check(fs::file_size(dir/L"a.txt")==6,"mounted truncated size");
    auto created=open(dir/L"b.txt",CREATE_NEW);check(WriteFile(created.value,"AB",2,&done,nullptr)&&done==2,"mounted create and write");check(FlushFileBuffers(created.value)!=0,"mounted new file flush");created.close();
    fs::rename(dir/L"b.txt",dir/L"c.txt");check(fs::exists(dir/L"c.txt"),"mounted rename");
    check(fs::remove(dir/L"c.txt"),"mounted deletion");
    auto source=open(dir/L"a.txt",OPEN_EXISTING);
    auto request=encode_remote_control(RemoteCommand::copy,u"\\test\\server-copy.txt");
    check(DeviceIoControl(source.value,remote_control_code,request.data(),static_cast<DWORD>(request.size()),nullptr,0,&done,nullptr)!=0,"mounted server-side copy");
    source.close();
    check(fs::file_size(dir/L"server-copy.txt")==6,"server copy size");
    check(fs::remove(dir/L"server-copy.txt"),"delete copied file");
    std::cout<<"PASS WinFsp mounted remote WebDAV read/write/flush/rename and namespace\n";
}
#endif
}
int main(int argc,char** argv){
    try{
        if(argc!=4)return 2;
        check(parse_ftp_timestamp("19700101000000")==0,"FTP epoch");
        check(parse_ftp_timestamp("20240229010203.123")==1709168523,"FTP leap day and fraction");
        check(!parse_ftp_timestamp("20230229010203")&&!parse_ftp_timestamp("20240229010203.bad"),"invalid FTP timestamps");
        check(parse_ftp_timestamp("16010101000000")==-11644473600LL&&parse_ftp_timestamp("99991231235959")==253402300799LL,"FTP calendar bounds");
        check(!parse_ftp_timestamp("19000229000000")&&!parse_ftp_timestamp("99991231235960"),"FTP invalid leap day and range");
        for(auto time:{-11644473600LL,-1LL,0LL,2147483648LL,4294967295LL,253402300799LL}){
            auto formatted=format_ftp_timestamp(time);
            if(parse_ftp_timestamp(formatted)!=time)throw std::runtime_error("FTP UTC timestamp round trip: "+std::to_string(time)+" -> "+formatted);
        }
        auto source_path=parse_remote_unc(L"\\\\afw$\\sftp\\NAS\\源\\a.bin");
        auto destination_path=parse_remote_unc(L"\\\\afw$\\root\\SFTP\\nas\\target");
        check(source_path&&destination_path&&server_paste_target(*destination_path,*source_path)==L"/target/a.bin","server paste path aliases");
        check(!parse_remote_unc(L"\\\\afw$\\ftp\\nas\\a.bin")&&!parse_remote_unc(L"\\\\afw$\\sftp\\nas\\..\\file"),"server paste path rejection");
        check(server_paste_target(*source_path,*destination_path).size()>0,"same connection path mapping");
        auto folder_path=parse_remote_unc(L"\\\\afw$\\sftp\\NAS\\folder");
        auto child_path=parse_remote_unc(L"\\\\afw$\\sftp\\NAS\\folder\\nested");
        check(folder_path&&child_path&&server_paste_target(*child_path,*folder_path).empty(),"reject paste into descendant");
        auto control=encode_remote_control(RemoteCommand::copy,u"\\test\\destination");
        check(decode_remote_control(control).destination==u"\\test\\destination","remote control encoding");
        control.pop_back();bool invalid=false;
        try{(void)decode_remote_control(control);}catch(const std::invalid_argument&){invalid=true;}
        check(invalid,"invalid control packet rejected");
        RemoteConnection c;c.name="test";c.endpoint=argv[1];c.root="/dav";c.cache_mib=8;c.read_cache_mib=0;c.metadata_seconds=0;
        auto mode=std::string_view(argv[3]);
        if(mode=="cache-profiles"){archivefs::tests::test_remote_cache_profiles(c,argv[2]);return 0;}
        if(mode=="writeback"||mode=="recover"||mode=="conflict"||mode=="lost-response")c.cache_mode="writeback";
        if(mode=="archives"){test_timestamp_generations(argv[2]);test_metadata_lifetime(argv[2]);test_namespace_flush();}
        if(mode=="archives"||mode=="archives-winfsp"){c.metadata_seconds=2;c.read_cache_mib=1;}
        auto p=remote_projection(RemoteProtocol::dav,{c},argv[2]);
        auto n=namespace_projection();n->replace_routes({{u"dav",p}});
#ifdef ARCHIVEFS_WITH_WINFSP
        if(std::string_view(argv[3])=="winfsp"){mounted_test(p,n);return 0;}
#endif
#ifdef _WIN32
        if(mode=="archives-spanned"){
            auto opener=make_archive_source_opener({},1u<<20,4u<<20);
            auto pool=std::make_shared<ImagePool>([opener](const std::filesystem::path& path,SourcePolicy policy){return opener(open_file_source(path,policy));},ImagePool::Settings{},opener);
            auto view=remote_archive_projection(n,pool);
            for(auto name:{u"spanned.zip",u"spanned.z01",u"spanned.z02"}){
                auto member=view->open(std::u16string(u"\\dav\\test\\")+name+u"\\member.bin");
                check(member&&member->info.size==200000,"remote spanned ZIP member");
                std::array<std::byte,200> data{};
                for(std::uint64_t offset:{65500,131000,199800}){
                    check(view->read(member,offset,data)==data.size(),"remote spanned ZIP random read");
                    for(std::size_t i=0;i<data.size();++i)check(data[i]==static_cast<std::byte>((offset+i)%251),"remote spanned ZIP contents");
                }
            }
            const std::string prefix="<!DOCTYPE HTML PUBLIC \"-//W3C//DTD HTML 4.0 Transitional//EN\">\n<";
            const std::string suffix="<P STYLE=\"margin-bottom: 0in\"><BR>\n</P>\n</BODY>\n</HTML>";
            for(auto name:{u"multi.part1.rar",u"multi.part2.rar",u"multi.part3.rar"}){
                auto member=view->open(std::u16string(u"\\dav\\test\\")+name+u"\\LibarchiveAddingTest.html");
                check(member&&member->info.size==20111,"remote spanned RAR member");
                for(const auto* expected:{&prefix,&suffix}){
                    auto offset=expected==&prefix?0:20111-expected->size();
                    std::vector<std::byte> data(expected->size());
                    check(view->read(member,offset,data)==data.size()&&!std::memcmp(data.data(),expected->data(),data.size()),"remote spanned RAR contents");
                }
            }
            check(!std::filesystem::exists(argv[2])||std::filesystem::is_empty(argv[2]),"remote spanned archives do not stage data");
            std::cout<<"PASS remote native ZIP and RAR spanning volumes\n";return 0;
        }
        if(mode=="archives-credentials"){
            auto opener=make_archive_source_opener({},1u<<20,4u<<20);
            auto pool=std::make_shared<ImagePool>([opener](const std::filesystem::path& path,SourcePolicy policy){return opener(open_archive_file_source(path,policy));},ImagePool::Settings{},opener);
            auto view=remote_archive_projection(n,pool);
            auto name=u"\\dav\\test\\encrypted.zip\\foo.txt";
            auto credential=std::filesystem::path(u"\\\\afw$\\root\\dav\\test\\encrypted.zip");
            auto alias=std::filesystem::path(u"\\\\afr$\\archives\\dav\\test\\encrypted.zip");
            forget_archive_password(credential);
            struct Cleanup{std::filesystem::path path;~Cleanup(){try{forget_archive_password(path);}catch(...){}}} cleanup{credential};
            std::array<std::byte,32> bytes{};
            bool locked=false;
            try{auto node=view->open(name);check(static_cast<bool>(node),"encrypted ZIP member metadata");view->read(node,0,bytes);}catch(const std::exception&){locked=true;}
            check(locked,"remote encrypted data is locked");
            save_archive_password(credential,ArchivePassword("12345678"));
            auto node=view->open(name);check(static_cast<bool>(node),"remote ZIP unlock");
            check(view->read(node,0,bytes)==bytes.size(),"remote decrypted random read");
            auto expected=bytes;
            forget_archive_password(alias);
            auto fresh=view->open(name);
            bool relocked=false;
            try{view->read(fresh,0,bytes);}catch(const std::exception&){relocked=true;}
            check(relocked,"forgotten remote password invalidates cached archive");
            bool retired=false;
            try{view->validate(node);view->read(node,0,bytes);}catch(const std::exception&){retired=true;}
            check(retired,"retired credential generation cannot read cached bytes");
            save_archive_password(alias,ArchivePassword("12345678"));
            auto reopened=view->open(name);
            check(view->read(reopened,0,bytes)==bytes.size()&&bytes==expected,"password aliases share a credential");
#ifdef ARCHIVEFS_WITH_WINFSP
            NativeMount mount(view,u"",u"\\\\afr$\\archives");
            HANDLE handle=CreateFileW(L"\\\\afr$\\archives\\dav\\test\\encrypted.zip\\foo.txt",GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
            check(handle!=INVALID_HANDLE_VALUE,"mounted encrypted archive");
            DWORD got=0;std::array<std::byte,32> actual{};
            bool ok=ReadFile(handle,actual.data(),static_cast<DWORD>(actual.size()),&got,nullptr)!=0;
            CloseHandle(handle);
            check(ok&&got==actual.size()&&actual==expected,"mounted remote decryption");
#endif
            std::cout<<"PASS remote archive credentials and cache invalidation\n";return 0;
        }
#endif
        if(mode=="copy-tree"||mode=="copy-tree-partial"||mode=="copy-tree-winfsp"){
            auto source=p->open(u"\\test\\source");
            check(source&&source->info.directory,"remote directory source");
            if(mode=="copy-tree-partial"){
                bool failed=false;
                try{p->server_copy(source,u"\\test\\copy-tree",false);}
                catch(const RemoteFailure& e){failed=e.code()==RemoteError::conflict;}
                check(failed,"WebDAV multistatus cannot report success");
                check(p->open(u"\\test\\source\\nested\\file.txt")!=nullptr,"source preserved on partial copy");
                return 0;
            }
#ifdef ARCHIVEFS_WITH_WINFSP
            if(mode=="copy-tree-winfsp"){
                NativeMount mount(p,u"",u"\\\\afw$\\dav");
                HANDLE h=CreateFileW(L"\\\\afw$\\dav\\test\\source",GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr);
                check(h!=INVALID_HANDLE_VALUE,"mounted source directory");
                auto command=encode_remote_control(RemoteCommand::copy,u"\\test\\copy-tree");
                DWORD transferred=0;
                auto ok=DeviceIoControl(h,remote_control_code,command.data(),static_cast<DWORD>(command.size()),nullptr,0,&transferred,nullptr)!=FALSE;
                CloseHandle(h);
                check(ok,"mounted recursive server copy");
            }else
#endif
                check(p->server_copy(source,u"\\test\\copy-tree",false),"WebDAV directory COPY");
            check(p->open(u"\\test\\copy-tree\\nested\\empty")!=nullptr,"empty copied directory");
            auto file=p->open(u"\\test\\copy-tree\\nested\\file.txt");
            std::array<std::byte,4> bytes{};
            check(file&&p->read(file,0,bytes)==4&&!std::memcmp(bytes.data(),"tree",4),"copied WebDAV data");
            check(p->open(u"\\test\\source\\nested\\file.txt")!=nullptr,"original directory preserved");
            bool collision=false;
            try{p->server_copy(source,u"\\test\\copy-tree",false);}
            catch(const RemoteFailure& e){collision=e.code()==RemoteError::exists;}
            check(collision,"directory collision");
            bool overlap=false;
            try{p->server_copy(source,u"\\test\\source\\nested\\copy",false);}
            catch(const std::invalid_argument&){overlap=true;}
            check(overlap,"directory recursion rejected");
            check(!std::filesystem::exists(argv[2])||std::filesystem::is_empty(argv[2]),"no local copy cache");
            std::cout<<"PASS WebDAV directory copy and collision checks\n";return 0;
        }
        if(mode=="archives"||mode=="archives-winfsp"){
            auto opener=make_archive_source_opener({},1u<<20,4u<<20);
            auto pool=std::make_shared<ImagePool>([opener](const std::filesystem::path& path,SourcePolicy policy){return opener(open_file_source(path,policy));},ImagePool::Settings{},opener);
            auto view=remote_archive_projection(n,pool);
            check(!view->writable_volume(),"archive view is read-only");
            check(remote_archive_unc_path(u"\\\\afw$\\root\\DAV\\test\\outer.zip")==u"\\\\afr$\\archives\\dav\\test\\outer.zip","remote archive path aliases");
            check(remote_archive_unc_path(u"\\\\afw$\\ftp\\test\\image.tar")==u"\\\\afr$\\archives\\ftp\\test\\image.tar","FTP archive path");
            check(!remote_archive_unc_path(u"\\\\afr$\\adb\\test\\outer.zip"),"device archive path unchanged");
            auto raw=n->open(u"\\dav\\test\\outer.zip");
            check(raw&&!raw->info.directory&&n->writable(raw),"raw remote archive remains writable");
            auto directory=view->open(u"\\dav\\test");
            auto children=view->list(directory);
            auto listed=std::find_if(children.begin(),children.end(),[](const auto& item){return item->name==u"outer.zip";});
            check(listed!=children.end()&&(*listed)->info.directory,"remote archive directory listing");
            auto outer=view->open(u"\\dav\\test\\outer.zip");check(outer&&outer->info.directory,"remote archive open");
            auto member=view->open(u"\\dav\\test\\outer.zip\\inner.tar.gz\\中文.txt");
            check(member&&!member->info.directory&&member->info.size==8192,"nested remote archive member");
            std::array<std::byte,123> bytes{};
            check(view->read(member,7011,bytes)==bytes.size(),"remote nested positioned read");
            for(std::size_t i=0;i<bytes.size();++i)check(bytes[i]==static_cast<std::byte>((7011+i)%251),"remote nested data");
            auto first=view->open(u"\\dav\\test\\split.zip.001\\member.bin");
            auto second=view->open(u"\\dav\\test\\split.zip.002\\member.bin");
            check(first&&second&&first->info.size==8192&&second->info.size==8192,"remote numbered volume aliases");
            for(auto& split:{first,second}){
                check(view->read(split,4030,bytes)==bytes.size(),"remote cross-volume read");
                for(std::size_t i=0;i<bytes.size();++i)check(bytes[i]==static_cast<std::byte>((4030+i)%251),"remote cross-volume data");
                check(view->read(split,8069,bytes)==bytes.size(),"remote last volume read");
                for(std::size_t i=0;i<bytes.size();++i)check(bytes[i]==static_cast<std::byte>((8069+i)%251),"remote last volume data");
            }
            bool gap=false;
            try{(void)view->open(u"\\dav\\test\\gap.zip.001\\member.bin");}catch(const std::exception&){gap=true;}
            check(gap,"remote missing split volume rejected");
            auto spanned=plan_archive_volumes(u"spanned.z02",{u"spanned.z02",u"spanned.zip",u"spanned.z01",u"unrelated.zip"});
            check(!spanned.concatenated&&spanned.members==std::vector<std::u16string>{u"spanned.zip",u"spanned.z01",u"spanned.z02"},"spanned ZIP volume selection");
            auto rar=plan_archive_volumes(u"multi.part02.rar",{u"multi.part03.rar",u"multi.part01.rar",u"multi.part02.rar"});
            check(!rar.concatenated&&rar.members==std::vector<std::u16string>{u"multi.part01.rar",u"multi.part02.rar",u"multi.part03.rar"},"spanned RAR volume selection");
            check(!std::filesystem::exists(argv[2])||std::filesystem::is_empty(argv[2]),"no remote archive staging files");
#ifdef ARCHIVEFS_WITH_WINFSP
            if(mode=="archives-winfsp"){
                NativeMount archive_mount(view,u"",u"\\\\afr$\\archives");
                auto path=L"\\\\afr$\\archives\\dav\\test\\outer.zip\\inner.tar.gz\\中文.txt";
                HANDLE file=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
                check(file!=INVALID_HANDLE_VALUE,"mounted remote archive member");
                LARGE_INTEGER pos{};pos.QuadPart=7011;DWORD done=0;std::array<std::byte,123> actual{};
                auto ok=SetFilePointerEx(file,pos,nullptr,FILE_BEGIN)&&ReadFile(file,actual.data(),static_cast<DWORD>(actual.size()),&done,nullptr);
                CloseHandle(file);
                check(view->read(member,7011,bytes)==bytes.size(),"nested comparison read");
                check(ok&&done==actual.size()&&actual==bytes,"mounted nested random read");
                auto split_path=L"\\\\afr$\\archives\\dav\\test\\split.zip.002\\member.bin";
                file=CreateFileW(split_path,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
                check(file!=INVALID_HANDLE_VALUE,"mounted remote numbered volume");
                pos.QuadPart=4030;done=0;
                ok=SetFilePointerEx(file,pos,nullptr,FILE_BEGIN)&&ReadFile(file,actual.data(),static_cast<DWORD>(actual.size()),&done,nullptr);
                CloseHandle(file);
                check(ok&&done==actual.size(),"mounted cross-volume read");
                for(std::size_t i=0;i<actual.size();++i)check(actual[i]==static_cast<std::byte>((4030+i)%251),"mounted cross-volume data");
                file=CreateFileW(path,GENERIC_WRITE,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
                if(file!=INVALID_HANDLE_VALUE){CloseHandle(file);throw std::runtime_error("Remote archive view accepted writes");}
            }
#endif
            // An update through the writable protocol view retires the cached generation.
            std::array<std::byte,1> bad{std::byte{0}};
            n->write(raw,0,bad,false,false);n->flush(raw);
            bool stale=false;try{view->read(member,0,bytes);}catch(const std::exception&){stale=true;}
            check(stale,"remote archive generation retired after raw write");
            auto part=n->open(u"\\dav\\test\\split.zip.002");
            check(static_cast<bool>(part),"raw numbered volume");
            n->write(part,0,bad,false,false);n->flush(part);
            stale=false;try{view->read(first,4030,bytes);}catch(const std::exception&){stale=true;}
            check(stale,"remote archive generation retired after volume update");
            std::cout<<"PASS remote archive projection, nested random read and generation invalidation\n";return 0;
        }
        if(mode=="recover"||mode=="conflict"||mode=="lost-response"){
            auto file=p->open(u"\\test\\a.txt");check(static_cast<bool>(file),"recover source");
            std::string x="AB";p->write(file,3,std::as_bytes(std::span(x)),false,false);
            if(mode=="lost-response"){
                bool failed=false;try{p->flush(file);}catch(const RemoteFailure&){failed=true;}
                check(failed,"upload response loss");
            }
            file.reset();n.reset();p.reset();
            p=remote_projection(RemoteProtocol::dav,{c},argv[2]);file=p->open(u"\\test\\a.txt");check(static_cast<bool>(file),"restored pending file");
            std::array<std::byte,4> b{};check(p->read(file,2,b)==4&&!std::memcmp(b.data(),"2AB5",4),"restored local data");
            bool blocked=false;try{p->flush(file);}catch(const RemoteFailure& e){blocked=e.code()==RemoteError::conflict;}
            check(blocked,"recovered file does not upload implicitly");
            if(mode=="conflict"){
                auto other=make_remote_transport(c);std::string changed="XXXXXXXXXX";
                other->replace("/a.txt",changed.size(),[&](std::uint64_t pos,std::span<std::byte> out){auto count=std::min(out.size(),changed.size()-static_cast<std::size_t>(pos));std::memcpy(out.data(),changed.data()+static_cast<std::size_t>(pos),count);return count;});
                bool conflict=false;try{p->recover(file,false);}catch(const RemoteFailure& e){conflict=e.code()==RemoteError::conflict;}
                check(conflict,"recovery preserves changed remote version");
                p->recover(file,true);
                check(p->read(file,0,b)==4&&!std::memcmp(b.data(),"XXXX",4),"discard pending upload");
            }else p->recover(file,false);
            std::cout<<"PASS persistent recovery, explicit retry and conflict handling\n";return 0;
        }
        auto top=n->open(u"\\");check(top&&n->list(top).size()==1,"namespace root");
        auto root=n->open(u"\\dav\\test");check(root&&n->list(root).size()==1,"connection directory");
        auto file=n->open(u"\\dav\\test\\a.txt");check(file&&n->query_info(file).size==10,"stat");
        std::array<std::byte,4> b{};check(n->read(file,2,b)==4&&!std::memcmp(b.data(),"2345",4),"range");
        std::string x="AB";check(n->write(file,3,std::as_bytes(std::span(x)),false,false)==2,"write");
        n->flush(file);check(n->read(file,2,b)==4&&!std::memcmp(b.data(),"2AB5",4),"updated");
        n->resize(file,6);n->flush(file);check(n->query_info(file).size==6,"truncate");
        auto created=n->create_file(u"\\dav\\test\\b.txt",false);n->write(created,0,std::as_bytes(std::span(x)),false,false);n->flush(created);
        n->rename(created,u"\\dav\\test\\c.txt",false);check(n->open(u"\\dav\\test\\c.txt")!=nullptr,"rename");
        n->remove(created);check(n->open(u"\\dav\\test\\c.txt")==nullptr,"delete");
        std::cout<<"PASS remote WebDAV range, writes, cached truncation, create, rename, delete and namespace\n";
        return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
