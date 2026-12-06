// SPDX-License-Identifier: GPL-3.0-only
#include "remote_transport.hpp"
#include "remote_projection.hpp"
#include "remote_cache_profiles.hpp"
#ifdef ARCHIVEFS_WITH_WINFSP
#include "winfsp_native.hpp"
#include "remote_control.hpp"
#include <windows.h>
#include <winioctl.h>
#endif
#include <archive.h>
#include <archive_entry.h>
#include <random>
#include <atomic>
#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <iostream>
using namespace archivefs;
namespace {
std::string env(const char* key){auto value=std::getenv(key);return value?value:"";}
unsigned env_unsigned(const char* key,unsigned fallback){auto value=env(key);return value.empty()?fallback:static_cast<unsigned>(std::stoul(value));}
void check(bool value,const char* message){if(!value)throw std::runtime_error(message);}
RemoteInput bytes(std::string data){return [data=std::move(data)](std::uint64_t offset,std::span<std::byte> output){auto n=std::min(output.size(),data.size()-static_cast<std::size_t>(offset));std::memcpy(output.data(),data.data()+static_cast<std::size_t>(offset),n);return n;};}
std::string read(RemoteTransport& t,std::string_view path){
    auto info=t.stat(path);std::string value(static_cast<std::size_t>(info.size),'\0');
    t.read(path,0,std::as_writable_bytes(std::span(value)),info.revision);return value;
}
std::string make_archive(){
    std::string buffer(65536,'\0'),data(8192,'\0');std::size_t used=0;
    for(std::size_t i=0;i<data.size();++i)data[i]=static_cast<char>(i%251);
    std::unique_ptr<struct archive,decltype(&archive_write_free)> writer(archive_write_new(),archive_write_free);
    check(static_cast<bool>(writer),"archive writer");
    check(archive_write_set_format_zip(writer.get())==ARCHIVE_OK,"ZIP format");
    check(archive_write_zip_set_compression_store(writer.get())==ARCHIVE_OK,"ZIP stored member");
    check(archive_write_open_memory(writer.get(),buffer.data(),buffer.size(),&used)==ARCHIVE_OK,"ZIP memory writer");
    std::unique_ptr<struct archive_entry,decltype(&archive_entry_free)> entry(archive_entry_new(),archive_entry_free);
    check(static_cast<bool>(entry),"ZIP entry");
    archive_entry_set_pathname(entry.get(),"member.bin");archive_entry_set_filetype(entry.get(),AE_IFREG);
    archive_entry_set_perm(entry.get(),0644);archive_entry_set_size(entry.get(),static_cast<la_int64_t>(data.size()));
    check(archive_write_header(writer.get(),entry.get())==ARCHIVE_OK,"ZIP header");
    check(archive_write_data(writer.get(),data.data(),data.size())==static_cast<la_ssize_t>(data.size()),"ZIP data");
    check(archive_write_close(writer.get())==ARCHIVE_OK,"ZIP close");
    buffer.resize(used);return buffer;
}
void test_archive(const RemoteConnection& c,const std::shared_ptr<RemoteTransport>& t){
    auto archive=make_archive();t->replace("/test-dir/archive.zip",archive.size(),bytes(archive),{},true);
    std::vector<std::string> parts;
    for(std::size_t offset=0;offset<archive.size();offset+=4096){
        auto index=std::to_string(parts.size()+1);
        auto path="/test-dir/split.zip."+std::string(3-index.size(),'0')+index;
        auto part=archive.substr(offset,4096);
        t->replace(path,part.size(),bytes(part),{},true);
        parts.push_back(std::move(path));
    }
    check(parts.size()==3,"three numbered volumes");
    auto cache=std::filesystem::temp_directory_path()/("archivefs-remote-archive-"+std::to_string(std::random_device{}()));
    auto opener=make_archive_source_opener({},1u<<20,4u<<20);
    auto pool=std::make_shared<ImagePool>([opener](const std::filesystem::path& path,SourcePolicy policy){return opener(open_file_source(path,policy));},ImagePool::Settings{},opener);
    auto raw=remote_projection(c.protocol,{c},cache,{},[&](RemoteConnection){return t;});
    auto root=namespace_projection();root->replace_routes({{to_utf16(remote_protocol_name(c.protocol)),raw}});
    auto view=remote_archive_projection(root,pool);
    auto prefix=u"\\"+to_utf16(remote_protocol_name(c.protocol))+u"\\test\\test-dir\\archive.zip";
    auto original=root->open(prefix);check(original&&!original->info.directory&&root->writable(original),"raw archive is a writable file");
    auto folder=view->open(prefix);check(folder&&folder->info.directory,"remote ZIP directory");
    auto children=view->list(folder);check(children.size()==1&&children[0]->name==u"member.bin","remote ZIP listing");
    auto file=view->open(prefix+u"\\member.bin");check(file&&file->info.size==8192,"remote ZIP member");
    std::array<std::byte,123> result{};
    check(view->read(file,7001,result)==result.size(),"remote ZIP random read");
    for(std::size_t i=0;i<result.size();++i)check(result[i]==static_cast<std::byte>((7001+i)%251),"remote ZIP contents");
    auto split_prefix=u"\\"+to_utf16(remote_protocol_name(c.protocol))+u"\\test\\test-dir\\split.zip.";
    for(auto volume:{u"001",u"002",u"003"}){
        auto member=view->open(split_prefix+volume+u"\\member.bin");
        check(member&&member->info.size==8192,"remote numbered ZIP member");
        for(std::uint64_t offset:{4030,8069,13}){
            check(view->read(member,offset,result)==result.size(),"remote numbered ZIP random read");
            for(std::size_t i=0;i<result.size();++i)check(result[i]==static_cast<std::byte>((offset+i)%251),"remote numbered ZIP content");
        }
    }
    check(!std::filesystem::exists(cache),"read-only archive does not stage data");
    for(const auto& path:parts)t->remove(path,false);
    std::cout<<"PASS numbered archive through "<<remote_protocol_name(c.protocol)<<"\n";
    t->remove("/test-dir/archive.zip",false);
}

void test_http_redirects(RemoteTransport& t){
    check(t.list("/").empty(),"redirected directory listing");
    t.replace("/redirect.bin",3,bytes("abc"),{},true);
    std::cout<<"PASS redirected directory listing and upload\n";
}

void test_blocked_http_redirects(RemoteTransport& t){
    auto blocked=[](auto operation){
        bool rejected=false;
        try{operation();}
        catch(const RemoteFailure& e){rejected=e.code()==RemoteError::protocol&&std::string_view(e.what())=="Cross-origin redirect blocked by connection settings";}
        check(rejected,"cross-origin redirect must be blocked");
    };
    blocked([&]{t.list("/");});
    blocked([&]{t.replace("/redirect.bin",3,bytes("abc"),{},true);});
    std::cout<<"PASS cross-origin redirect opt-out for listing and upload\n";
}

void test_s3_markers(RemoteTransport& t,std::string_view phase){
    if(phase=="strict-path"){
        check(t.list("/").empty(),"strict path-style bucket listing");
    }else if(phase=="create"){
        t.mkdir("/parent");
        check(t.stat("/parent").directory&&t.list("/parent").empty(),"new empty directory");
    }else if(phase=="write"){
        t.replace("/parent/a +%.txt",3,bytes("abc"),{},true);
        check(t.stat("/parent").directory&&read(t,"/parent/a +%.txt")=="abc","implicit prefix");
        t.mkdir("/parent/nested");
        check(t.list("/parent").size()==2,"file and nested directory listing");
    }else if(phase=="move"){
        t.mkdir("/other");
        t.rename("/parent/a +%.txt","/other/b.txt",false);
        check(read(t,"/other/b.txt")=="abc","move into empty directory");
    }else if(phase=="last-child"){
        t.remove("/other/b.txt",false);
        t.remove("/parent/nested",true);
        for(auto path:{"/parent","/other"})
            check(t.stat(path).directory&&t.list(path).empty(),"empty directory survives last-child removal");
    }else if(phase=="tree"){
        t.mkdir("/parent/tree");
        t.mkdir("/parent/tree/empty");
        t.replace("/parent/tree/data",4,bytes("tree"),{},true);
        t.rename("/parent/tree","/other/tree",false);
        check(t.stat("/parent").directory&&t.list("/parent").empty(),"source parent remains empty");
        check(t.copy("/other/tree","/parent/copied",false),"directory copy");
        check(t.stat("/parent/copied/empty").directory&&read(t,"/parent/copied/data")=="tree","copied empty child and file");
    }else if(phase=="cleanup"){
        for(auto path:{"/parent/copied","/other/tree"}){
            t.remove(std::string(path)+"/data",false);
            t.remove(std::string(path)+"/empty",true);
            check(t.list(path).empty(),"empty copied directory");
            t.remove(path,true);
        }
        t.remove("/parent",true);t.remove("/other",true);
        check(t.list("/").empty(),"all marker directories removed");
    }else if(phase=="legacy"){
        check(t.copy("/legacy","/copied",false),"copy redundant legacy markers");
        t.rename("/copied","/moved",false);
        check(t.stat("/moved/nested/empty").directory,"preserved necessary empty marker");
        check(read(t,"/moved/nested/file")=="legacy","copied legacy data");
    }else if(phase=="foreign"){
        t.replace("/foreign/a",1,bytes("x"),{},true);
        t.remove("/foreign/a",false);
        bool refused=false;
        try{t.remove("/foreign",true);}catch(const RemoteFailure& e){refused=e.code()==RemoteError::not_empty;}
        check(refused,"directory deletion must preserve nonempty slash object");
    }else if(phase=="conflict"){
        bool refused=false;
        try{t.replace("/blocked/a",1,bytes("x"),{},true);}
        catch(const RemoteFailure& e){refused=e.code()==RemoteError::conflict||e.code()==RemoteError::exists;}
        check(refused&&read(t,"/blocked/a")=="original","failed write does not replace existing object");
    }else throw std::invalid_argument("Unknown S3 marker test phase");
    std::cout<<"PASS S3 marker phase "<<phase<<'\n';
}
#ifdef ARCHIVEFS_WITH_WINFSP
// Count network data reads and completed conditional copy requests separately
// from the verification client.
struct CountingRemote final : RemoteTransport {
    std::shared_ptr<RemoteTransport> transport;
    std::atomic<unsigned> source_reads{0}, offloads{0};
    explicit CountingRemote(std::shared_ptr<RemoteTransport> t):transport(std::move(t)){}
    RemoteStat stat(std::string_view p)override{return transport->stat(p);}
    std::vector<RemoteStat> list(std::string_view p)override{return transport->list(p);}
    void read(std::string_view p,std::uint64_t o,std::span<std::byte> b,std::string_view r)override{
        if(p=="/offload-source")++source_reads;transport->read(p,o,b,r);
    }
    bool write_at(std::string_view p,std::uint64_t o,std::span<const std::byte> b,std::string_view r)override{return transport->write_at(p,o,b,r);}
    bool resize(std::string_view p,std::uint64_t n)override{return transport->resize(p,n);}
    bool supports_time_update(bool a,bool m)const noexcept override{return transport->supports_time_update(a,m);}
    bool set_times(std::string_view p,std::optional<std::int64_t> a,std::optional<std::int64_t> m)override{return transport->set_times(p,a,m);}
    void replace(std::string_view p,std::uint64_t n,const RemoteInput& in,std::string_view r,bool e)override{transport->replace(p,n,in,r,e);}
    void mkdir(std::string_view p)override{transport->mkdir(p);}
    void remove(std::string_view p,bool d)override{transport->remove(p,d);}
    void rename(std::string_view a,std::string_view b,bool r)override{transport->rename(a,b,r);}
    bool copy(std::string_view a,std::string_view b,bool r)override{return transport->copy(a,b,r);}
    bool supports_versioned_copy()const noexcept override{return transport->supports_versioned_copy();}
    bool copy_versioned(std::string_view a,std::string_view b,std::uint64_t n,std::string_view r,std::string_view d)override{
        bool result=transport->copy_versioned(a,b,n,r,d);if(result)++offloads;return result;
    }
};
void test_s3_mount(RemoteConnection c){
    namespace fs=std::filesystem;
    c.cache_mode="auto";c.cache_mib=8;c.read_cache_mib=1;c.metadata_seconds=0;
    auto cache=fs::temp_directory_path()/("archivefs-mounted-s3-"+std::to_string(std::random_device{}()));
    struct Cleanup{fs::path path;~Cleanup(){std::error_code ec;fs::remove_all(path,ec);}} cleanup{cache};
    auto remote=make_remote_transport(c);
    auto counted=std::make_shared<CountingRemote>(make_remote_transport(c));
    auto read_only=c;read_only.name="readonly";read_only.read_only=true;
    auto p=remote_projection(RemoteProtocol::s3,{c},cache/"write",{},[&](RemoteConnection){return counted;});
    auto read_projection=remote_projection(RemoteProtocol::s3,{read_only},cache/"read",{},[&](RemoteConnection){return counted;});
    check(p->writable_volume()&&!read_projection->writable_volume(),"remote volume writability classification");
    auto ns=namespace_projection();ns->replace_routes({{u"s3",p}});
    auto read_ns=namespace_projection();read_ns->replace_routes({{u"s3",read_projection}});
    NativeMount share(p,u"",u"\\\\afw$\\s3");
    NativeMount root(ns,u"",u"\\\\afw$\\root");
    NativeMount read_share(read_projection,u"",u"\\\\afr$\\s3");
    NativeMount read_root(read_ns,u"",u"\\\\afr$\\root");
    fs::path dir(L"\\\\afw$\\s3\\test"),alias(L"\\\\afw$\\root\\s3\\test");
    check(fs::is_directory(dir)&&fs::is_directory(alias),"S3 connection and namespace mounted");
    check(fs::create_directory(dir/L"empty"),"create empty S3 directory through WinFsp");
    check(remote->stat("/empty").directory&&remote->list("/empty").empty(),"empty S3 directory stored");
    struct Handle{
        HANDLE value;
        ~Handle(){if(value!=INVALID_HANDLE_VALUE)CloseHandle(value);}
        void close(){check(CloseHandle(value)!=0,"close S3 file");value=INVALID_HANDLE_VALUE;}
    };
    auto open=[](const fs::path& path,DWORD disposition){
        auto h=CreateFileW(path.c_str(),GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
                           nullptr,disposition,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(h==INVALID_HANDLE_VALUE)throw std::system_error(static_cast<int>(GetLastError()),std::system_category(),"Open S3 UNC file");
        return Handle{h};
    };
    auto seek=[](HANDLE file,LONGLONG offset){LARGE_INTEGER position{};position.QuadPart=offset;
        check(SetFilePointerEx(file,position,nullptr,FILE_BEGIN)!=0,"seek S3 UNC file");};
    auto file=open(dir/L"empty"/L"file +.txt",CREATE_NEW);
    DWORD done=0;
    check(WriteFile(file.value,"0123456789",10,&done,nullptr)&&done==10,"S3 mounted write");
    check(FlushFileBuffers(file.value)!=0,"S3 mounted flush");
    check(read(*remote,"/empty/file +.txt")=="0123456789","S3 uploaded bytes");
    {
        const fs::path ro(L"\\\\afr$\\root\\s3\\readonly\\empty");
        const auto existing=ro/L"file +.txt";
        constexpr DWORD sharing=FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE;
        auto attr=GetFileAttributesW(existing.c_str());
        check(attr!=INVALID_FILE_ATTRIBUTES&&(attr&FILE_ATTRIBUTE_READONLY),"read-only profile advertises read-only files");
        attr=GetFileAttributesW((alias/L"empty"/L"file +.txt").c_str());
        check(attr!=INVALID_FILE_ATTRIBUTES&&!(attr&FILE_ATTRIBUTE_READONLY),"writable profile advertises writable files");
        Handle read_handle{CreateFileW(existing.c_str(),GENERIC_READ,sharing,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr)};
        check(read_handle.value!=INVALID_HANDLE_VALUE,"open read-only profile for reading");
        char content[10]{};
        check(ReadFile(read_handle.value,content,10,&done,nullptr)&&done==10&&!std::memcmp(content,"0123456789",10),"read-only profile reads data");
        read_handle.close();
        Handle write_handle{CreateFileW(existing.c_str(),GENERIC_WRITE,sharing,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr)};
        check(write_handle.value==INVALID_HANDLE_VALUE,"deny writable open through read-only profile");
        Handle create_handle{CreateFileW((ro/L"forbidden.txt").c_str(),GENERIC_WRITE,sharing,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr)};
        check(create_handle.value==INVALID_HANDLE_VALUE,"deny file creation through read-only profile");
        check(!CreateDirectoryW((ro/L"forbidden-directory").c_str(),nullptr),"deny directory creation through read-only profile");
        check(!DeleteFileW(existing.c_str()),"deny deletion through read-only profile");
        check(!MoveFileExW(existing.c_str(),(ro/L"forbidden-rename.txt").c_str(),0),"deny rename through read-only profile");
        check(read(*remote,"/empty/file +.txt")=="0123456789","read-only operations preserve remote file");
        std::cout<<"PASS mixed read-only and writable profiles on one WinFsp namespace\n";
    }
    seek(file.value,3);
    check(WriteFile(file.value,"AB",2,&done,nullptr)&&done==2,"S3 mounted random write");
    seek(file.value,2);char data[4]{};
    check(ReadFile(file.value,data,4,&done,nullptr)&&done==4&&!std::memcmp(data,"2AB5",4),"S3 read pending write");
    seek(file.value,12);
    check(WriteFile(file.value,"X",1,&done,nullptr)&&done==1,"S3 extend with zero-filled gap");
    check(FlushFileBuffers(file.value)!=0,"S3 flush random writes");
    check(read(*remote,"/empty/file +.txt")==std::string("012AB56789\0\0X",13),"S3 random write and zero fill committed");
    seek(file.value,6);
    check(SetEndOfFile(file.value)!=0&&FlushFileBuffers(file.value)!=0,"S3 truncate and flush");
    file.close();
    check(read(*remote,"/empty/file +.txt")=="012AB5","S3 truncated data");
    fs::rename(alias/L"empty"/L"file +.txt",alias/L"empty"/L"moved.txt");
    check(read(*remote,"/empty/moved.txt")=="012AB5","S3 renamed data");
    check(fs::remove(dir/L"empty"/L"moved.txt"),"S3 mounted file deletion");
    check(fs::is_directory(dir/L"empty")&&fs::is_empty(dir/L"empty"),"S3 empty directory survives deletion");
    check(remote->stat("/empty").directory&&remote->list("/empty").empty(),"server preserves empty folder");
    check(fs::create_directory(dir/L"empty"/L"nested"),"S3 nested empty folder");
    fs::rename(dir/L"empty"/L"nested",dir/L"empty"/L"renamed");
    check(fs::is_directory(alias/L"empty"/L"renamed"),"S3 nested directory rename");
    check(fs::remove(dir/L"empty"/L"renamed"),"S3 nested directory deletion");
    check(fs::remove(dir/L"empty"),"S3 empty directory deletion");
    check(remote->list("/").empty(),"S3 mounted directory cleanup");
    // Test token transfer between two independently opened WinFsp handles.
    // Preallocation keeps the filesystem's cached destination size unchanged.
    const bool native_odx=env("ARCHIVEFS_TEST_NATIVE_ODX")=="1";
    const DWORD read_control=native_odx?FSCTL_OFFLOAD_READ:remote_offload_read_control;
    const DWORD write_control=native_odx?FSCTL_OFFLOAD_WRITE:remote_offload_write_control;
    std::string source_data(native_odx?1024*1024:4096,'A');
    remote->replace("/offload-source",source_data.size(),bytes(source_data),{},true);
    remote->replace("/offload-target",source_data.size(),bytes(std::string(source_data.size(),'Z')),{},true);
    {
        constexpr DWORD shares=FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE;
        Handle src{CreateFileW((dir/L"offload-source").c_str(),GENERIC_READ,shares,nullptr,OPEN_EXISTING,FILE_FLAG_NO_BUFFERING,nullptr)};
        Handle dst{CreateFileW((alias/L"offload-target").c_str(),GENERIC_READ|GENERIC_WRITE,shares,nullptr,OPEN_EXISTING,FILE_FLAG_NO_BUFFERING,nullptr)};
        check(src.value!=INVALID_HANDLE_VALUE&&dst.value!=INVALID_HANDLE_VALUE,"offload handles");
        RemoteOffloadReadInput request;request.length=source_data.size();
        RemoteOffloadReadOutput ticket;
        check(DeviceIoControl(src.value,read_control,&request,sizeof(request),&ticket,sizeof(ticket),&done,nullptr)!=0&&
              done==sizeof(ticket)&&ticket.length==source_data.size(),"issue offload token");
        RemoteOffloadWriteInput write;write.length=ticket.length;write.token=ticket.token;
        RemoteOffloadWriteOutput result;
        auto bad=write;bad.token[0]^=1;
        check(!DeviceIoControl(dst.value,write_control,&bad,sizeof(bad),&result,sizeof(result),&done,nullptr),"reject unknown token");
        check(!DeviceIoControl(src.value,write_control,&write,sizeof(write),&result,sizeof(result),&done,nullptr),"reject write on read-only handle");
        check(DeviceIoControl(dst.value,write_control,&write,sizeof(write),&result,sizeof(result),&done,nullptr)!=0&&
              done==sizeof(result)&&result.length==source_data.size(),"transfer offload token");
        check(read(*remote,"/offload-target")==source_data,"offload bytes committed");
    }
    check(counted->offloads==1&&counted->source_reads==0,"offload performed without downloading source");
    if(native_odx){
        std::cout<<"PASS standard FSCTL_OFFLOAD_READ/WRITE and server-side copy"<<std::endl;
        struct Trace {std::int32_t fields[16];std::int64_t ranges[4];std::uint32_t events[64][2];};
        struct CopyStats {std::uint64_t offloads;std::uint64_t source_reads;};
        static_assert(sizeof(Trace)==608);
        auto snapshot=[&](const char* label,const fs::path& source){
            if(env("ARCHIVEFS_TEST_ODX_TRACE")!="1")return;
            Trace trace{};
            Handle handle{CreateFileW(source.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr)};
            check(handle.value!=INVALID_HANDLE_VALUE,"trace source handle");
            constexpr DWORD query=CTL_CODE(FILE_DEVICE_FILE_SYSTEM,0xB01,METHOD_BUFFERED,FILE_READ_DATA);
            check(DeviceIoControl(handle.value,query,nullptr,0,&trace,sizeof(trace),&done,nullptr)&&done==sizeof(trace),"query test driver trace");
            std::cout<<label<<": sequence="<<trace.fields[0]<<" read/write="<<trace.fields[1]<<"/"<<trace.fields[2]
                <<" forwarded="<<trace.fields[3]<<"/"<<trace.fields[4]<<" completed="<<trace.fields[5]<<"/"<<trace.fields[6]
                <<" rejection="<<trace.fields[7]<<"/"<<trace.fields[8]<<" lengths="<<trace.ranges[0]<<"/"<<trace.ranges[1]
                <<" file sizes="<<trace.ranges[2]<<"/"<<trace.ranges[3]<<std::endl;
            const auto n=static_cast<std::uint32_t>(trace.fields[0]);
            for(auto i=n>64?n-64:0u;i<n;++i)std::cout<<"FSCTL "<<std::hex<<trace.events[i%64][0]<<" status "<<trace.events[i%64][1]<<std::dec<<'\n';
            FILE_REMOTE_PROTOCOL_INFO protocol{};
            if(GetFileInformationByHandleEx(handle.value,FileRemoteProtocolInfo,&protocol,sizeof(protocol)))
                std::cout<<"Remote protocol="<<protocol.Protocol<<", flags="<<protocol.Flags<<std::endl;
            else std::cout<<"FileRemoteProtocolInfo error="<<GetLastError()<<std::endl;
        };
        auto verify_copy=[&](const char* label,const fs::path& source,const fs::path& target){
            snapshot((std::string("Before ")+label).c_str(),source);
            const auto before=counted->offloads.load();
            const auto reads=counted->source_reads.load();
            check(CopyFileW(source.c_str(),target.c_str(),TRUE)!=0,label);
            CopyStats result{
                static_cast<std::uint64_t>(counted->offloads.load()-before),
                static_cast<std::uint64_t>(counted->source_reads.load()-reads)};
            check(read(*remote,"/copyfile-target")==source_data,"Windows CopyFile copied bytes");
            std::cout<<label<<": conditional copies="<<result.offloads
                     <<", source data reads="<<result.source_reads<<'\n';
            snapshot((std::string("After ")+label).c_str(),source);
            check(DeleteFileW(target.c_str())!=0,"remove Windows copy target");
            return result;
        };

        NativeMount disk(p,u"",u"");
        auto mount_point=disk.mount_point();
        std::wstring drive(reinterpret_cast<const wchar_t*>(mount_point.data()),mount_point.size());
        auto local_dir=fs::path(drive+L"\\")/L"test";
        check(fs::is_directory(local_dir),"S3 drive mounted for ODX copy");
        auto disk_copy=verify_copy("Windows disk CopyFile",local_dir/L"offload-source",local_dir/L"copyfile-target");
        check(disk_copy.offloads>0&&disk_copy.source_reads==0,"Windows disk CopyFile used ODX");

        verify_copy("Windows UNC CopyFile",dir/L"offload-source",dir/L"copyfile-target");
        std::cout<<"PASS Windows CopyFile ODX on ArchiveFS disk and correct UNC copy behavior"<<std::endl;
    }
    remote->remove("/offload-source",false);remote->remove("/offload-target",false);
    std::cout<<"PASS WinFsp "<<(native_odx?"native ODX FSCTLs":"private offload controls")<<", token validation and access checks\n";
    std::cout<<"PASS actual WinFsp S3 UNC create/read/random-write/resize/flush/rename/delete and aliases\n";
}
#endif
}
int main(int argc,char** argv){
    try{
        if(argc!=2&&argc!=3)return 2;
        RemoteConnection c;c.name="test";c.protocol=parse_remote_protocol(argv[1]);c.endpoint=env("REMOTE_ENDPOINT");c.root=env("REMOTE_ROOT");c.username=env("REMOTE_USER");c.secret=env("REMOTE_SECRET");c.host_key=env("REMOTE_HOST_KEY");c.private_key=env("REMOTE_PRIVATE_KEY");c.bucket=env("REMOTE_BUCKET");c.region=env("REMOTE_REGION");c.ca_file=env("REMOTE_CA_FILE");c.shell_root=env("REMOTE_SHELL_ROOT");c.sudo=env("REMOTE_SUDO")=="1";c.ssh_helper=env("REMOTE_DISABLE_HELPER")!="1";c.s3_virtual_host=env("REMOTE_S3_VIRTUAL_HOST")=="1";c.s3_multipart_threshold_mib=env_unsigned("REMOTE_S3_MULTIPART_THRESHOLD_MIB",c.s3_multipart_threshold_mib);c.s3_part_mib=env_unsigned("REMOTE_S3_PART_MIB",c.s3_part_mib);
        if(env("REMOTE_ALLOW_CROSS_ORIGIN_REDIRECTS")=="0")c.allow_cross_origin_redirects=false;
        if(c.protocol==RemoteProtocol::sftp||c.protocol==RemoteProtocol::scp)
            check(probe_ssh_host_key(c)==c.host_key,"SSH host key");
        auto t=make_remote_transport(c);
        if(argc==3){
            auto phase=std::string_view(argv[2]);
            if((phase=="redirect"||phase=="redirect-blocked")&&(c.protocol==RemoteProtocol::dav||c.protocol==RemoteProtocol::s3)){
                if(phase=="redirect-blocked")test_blocked_http_redirects(*t);
                else test_http_redirects(*t);
                return 0;
            }
            if(c.protocol!=RemoteProtocol::s3)throw std::invalid_argument("S3 mode requires S3 connection");
#ifdef ARCHIVEFS_WITH_WINFSP
            if(phase=="winfsp"){test_s3_mount(c);return 0;}
#endif
            test_s3_markers(*t,phase);return 0;
        }
        check(t->list("/").empty(),"remote test directory not empty");
        archivefs::tests::test_remote_cache_profiles(c,std::filesystem::temp_directory_path());
        check(t->list("/").empty(),"cache profile test cleanup");
        t->mkdir("/test-dir");
        test_archive(c,t);
        t->replace("/test-dir/data",10,bytes("0123456789"),{},true);
        check(t->stat("/test-dir/data").size==10,"remote stat");
        std::array<std::byte,4> output{};t->read("/test-dir/data",3,output);
        check(!std::memcmp(output.data(),"3456",4),"remote positioned read");
        std::string payload="AB";
        bool direct=t->write_at("/test-dir/data",2,std::as_bytes(std::span(payload)),t->stat("/test-dir/data").revision);
        if(c.protocol==RemoteProtocol::sftp||c.protocol==RemoteProtocol::scp)check(direct,"SSH native random write");
        if(!direct)t->replace("/test-dir/data",10,bytes("01AB456789"),t->stat("/test-dir/data").revision);
        check(read(*t,"/test-dir/data")=="01AB456789","remote written data");
        if(c.protocol==RemoteProtocol::ftp||c.protocol==RemoteProtocol::ftps){
            check(t->write_at("/test-dir/data",10,std::as_bytes(std::span(payload)),t->stat("/test-dir/data").revision),"FTP direct append");
            check(read(*t,"/test-dir/data")=="01AB456789AB","FTP appended bytes");
        }
        {
            bool ssh=c.protocol==RemoteProtocol::sftp||c.protocol==RemoteProtocol::scp;
            bool ftp=c.protocol==RemoteProtocol::ftp||c.protocol==RemoteProtocol::ftps;
            auto cache=std::filesystem::temp_directory_path()/("archivefs-time-"+std::to_string(std::random_device{}()));
            auto projection=remote_projection(c.protocol,{c},cache,{},[&](RemoteConnection){return t;});
            auto ns=namespace_projection();ns->replace_routes({{u"remote",projection}});
            auto node=ns->open(u"\\remote\\test\\test-dir\\data");
            check(static_cast<bool>(node),"timestamp projection node");
            constexpr std::int64_t old_time=1709168523,new_time=1709254923;
            auto content=read(*t,"/test-dir/data");
            if(ssh||ftp){
                check(ns->set_times(node,ssh?std::optional<std::int64_t>(old_time):std::nullopt,new_time),"projected remote timestamp update");
                auto info=t->stat("/test-dir/data");
                check(info.modified==new_time,"server persisted modification time");
                if(ssh)check(info.accessed==old_time,"server persisted access time");
                check(ns->query_info(node).modified==new_time,"projection refreshed modification time");
                check(t->set_times("/test-dir/data",{},old_time),"modification-only timestamp update");
                auto next=t->stat("/test-dir/data");
                check(next.modified==old_time,"modification-only server timestamp");
                if(ssh)check(next.accessed==old_time,"modification-only update preserves access time");
                if(ftp)check(!t->set_times("/test-dir/data",new_time,{}),"FTP access time unsupported");
                check(read(*t,"/test-dir/data")==content,"timestamp update preserves contents");
            }else check(!ns->set_times(node,{},new_time),"unsupported timestamp update");
        }
        if(c.protocol==RemoteProtocol::sftp||c.protocol==RemoteProtocol::scp||c.protocol==RemoteProtocol::s3){
            check(t->copy("/test-dir/data","/test-dir/copy",false),"server-side copy");
            check(read(*t,"/test-dir/copy")==read(*t,"/test-dir/data"),"copied bytes");
            t->remove("/test-dir/copy",false);
            t->mkdir("/test-dir/nested");
            t->mkdir("/test-dir/nested/empty");
            t->replace("/test-dir/nested/payload.bin",4,bytes("tree"),{},true);
            auto cache=std::filesystem::temp_directory_path()/("archivefs-copy-tree-"+std::to_string(std::random_device{}()));
            auto projection=remote_projection(c.protocol,{c},cache,{},[&](RemoteConnection){return t;});
            auto source=projection->open(u"\\test\\test-dir");
            check(source&&source->info.directory,"directory copy source");
            bool overlapping=false;
            try{projection->server_copy(source,u"\\test\\test-dir\\nested\\bad",false);}
            catch(const std::invalid_argument&){overlapping=true;}
            check(overlapping,"reject recursive destination");
            check(projection->server_copy(source,u"\\test\\copy-tree",false),"server-side directory copy");
            check(t->stat("/copy-tree/nested/empty").directory,"empty remote directory preserved");
            check(read(*t,"/copy-tree/nested/payload.bin")=="tree","nested remote copied data");
            check(read(*t,"/copy-tree/data")==read(*t,"/test-dir/data"),"remote copied data and unchanged source");
            bool exists=false;
            try{projection->server_copy(source,u"\\test\\copy-tree",false);}
            catch(const RemoteFailure& e){exists=e.code()==RemoteError::exists;}
            check(exists,"existing directory is not overwritten");
            check(!std::filesystem::exists(cache),"directory copy did not create local staging files");
            for(auto path:{"/copy-tree","/test-dir"}){
                t->remove(std::string(path)+"/nested/payload.bin",false);
                t->remove(std::string(path)+"/nested/empty",true);
                t->remove(std::string(path)+"/nested",true);
            }
            t->remove("/copy-tree/data",false);t->remove("/copy-tree",true);
            std::cout<<"PASS server-side directory copy, empty folders and collision handling\n";
        }
        t->rename("/test-dir/data","/test-dir/moved",false);
        check(!read(*t,"/test-dir/moved").empty(),"renamed content");
        t->remove("/test-dir/moved",false);t->remove("/test-dir",true);
        check(t->list("/").empty(),"remote deletion");
        if(c.protocol==RemoteProtocol::s3){
            auto cache=std::filesystem::temp_directory_path()/("archivefs-offload-"+std::to_string(std::random_device{}()));
            struct RemoveCache{std::filesystem::path path;~RemoveCache(){std::error_code ec;std::filesystem::remove_all(path,ec);}} cleanup{cache};
            t->replace("/offload-source",10,bytes("0123456789"),{},true);
            t->replace("/offload-target",0,{}, {},true);
            auto p=remote_projection(c.protocol,{c},cache,{},[&](RemoteConnection){return t;});
            auto ns=namespace_projection();ns->replace_routes({{u"s3",p}});
            auto source=p->open(u"\\test\\offload-source"),target=ns->open(u"\\s3\\test\\offload-target");
            check(source&&target,"offload file handles");
            check(!p->prepare_offload(source,1,9),"partial source is unsupported");
            auto ticket=p->prepare_offload(source,0,10);
            check(ticket&&ticket->length==10,"versioned offload ticket");
            check(!ns->write_offload(target,ticket,1,0,9),"partial target is unsupported");
            check(ns->write_offload(target,ticket,0,0,10),"versioned server-side file copy");
            check(read(*t,"/offload-target")=="0123456789"&&ns->query_info(target).size==10,"offload bytes and live destination metadata");
            std::array<std::byte,10> result{};check(ns->read(target,0,result)==10&&!std::memcmp(result.data(),"0123456789",10),"live handle sees offloaded bytes");
            check(!std::filesystem::exists(cache),"offload avoids local write cache");
            t->replace("/offload-sized",0,{}, {},true);
            auto sized=p->open(u"\\test\\offload-sized");
            check(static_cast<bool>(sized),"preallocated offload destination");
            p->resize(sized,10);
            check(p->query_info(sized).size==10,"destination preallocation");
            check(p->write_offload(sized,ticket,0,0,10),"offload into preallocated destination");
            p->flush(sized);
            check(read(*t,"/offload-sized")=="0123456789","flush preserves offloaded bytes");
            t->remove("/offload-sized",false);
            auto stale=p->prepare_offload(source,0,10);check(static_cast<bool>(stale),"second offload ticket");
            t->replace("/offload-source",10,bytes("abcdefghij"),t->stat("/offload-source").revision);
            bool conflict=false;
            try{(void)ns->write_offload(target,stale,0,0,10);}catch(const RemoteFailure& e){conflict=e.code()==RemoteError::conflict;}
            check(conflict&&read(*t,"/offload-target")=="0123456789","stale source cannot modify destination");
            auto fresh=p->prepare_offload(source,0,10);
            check(fresh&&ns->write_offload(target,fresh,0,0,10),"fresh source version copies");
            check(read(*t,"/offload-target")=="abcdefghij","fresh version bytes");
            t->remove("/offload-source",false);t->remove("/offload-target",false);
            std::cout<<"PASS versioned server-side offload and live handle coherence\n";
        }
        if(c.protocol==RemoteProtocol::s3){
            const std::uint64_t length=(static_cast<std::uint64_t>(c.s3_multipart_threshold_mib)<<20)+913;
            auto input=[](std::uint64_t offset,std::span<std::byte> out){
                for(std::size_t i=0;i<out.size();++i)out[i]=static_cast<std::byte>((offset+i)%251);
                return out.size();
            };
            t->mkdir("/source");
            t->mkdir("/source/empty");
            t->mkdir("/source/nested");
            t->replace("/source/nested/file +%.bin",length,input,{},true);
            auto original=t->stat("/source/nested/file +%.bin");
            check(original.size==length&&original.revision.find("-2\"")!=std::string::npos,"configured multipart upload");
            t->rename("/source","/destination",false);
            check(t->list("/").size()==1&&t->stat("/destination/empty").directory,"directory rename including empty marker");
            auto info=t->stat("/destination/nested/file +%.bin");check(info.size==length,"multipart copy size");
            for(auto offset:std::array<std::uint64_t,3>{0,length/2,length-100}){
                std::array<std::byte,100> out{},expected{};input(offset,expected);
                t->read("/destination/nested/file +%.bin",offset,out,info.revision);check(out==expected,"multipart content");
            }
            t->remove("/destination/nested/file +%.bin",false);t->remove("/destination/nested",true);
            t->remove("/destination/empty",true);t->remove("/destination",true);
            check(t->list("/").empty(),"multipart rename cleanup");
        }
        std::cout<<"PASS actual "<<argv[1]<<" server operations\n";return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
