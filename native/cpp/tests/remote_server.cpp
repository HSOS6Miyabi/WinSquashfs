// SPDX-License-Identifier: GPL-3.0-only
#include "remote_transport.hpp"
#include "remote_projection.hpp"
#include <archive.h>
#include <archive_entry.h>
#include <random>
#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <iostream>
using namespace archivefs;
namespace {
std::string env(const char* key){auto value=std::getenv(key);return value?value:"";}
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
}
int main(int argc,char** argv){
    try{
        if(argc!=2)return 2;
        RemoteConnection c;c.name="test";c.protocol=parse_remote_protocol(argv[1]);c.endpoint=env("REMOTE_ENDPOINT");c.root=env("REMOTE_ROOT");c.username=env("REMOTE_USER");c.secret=env("REMOTE_SECRET");c.host_key=env("REMOTE_HOST_KEY");c.private_key=env("REMOTE_PRIVATE_KEY");c.bucket=env("REMOTE_BUCKET");c.ca_file=env("REMOTE_CA_FILE");c.shell_root=env("REMOTE_SHELL_ROOT");c.sudo=env("REMOTE_SUDO")=="1";c.ssh_helper=env("REMOTE_DISABLE_HELPER")!="1";
        if(c.protocol==RemoteProtocol::sftp||c.protocol==RemoteProtocol::scp)
            check(probe_ssh_host_key(c)==c.host_key,"SSH host key");
        auto t=make_remote_transport(c);
        check(t->list("/").empty(),"remote test directory not empty");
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
            constexpr std::uint64_t length=(64ULL<<20)+913;
            auto input=[](std::uint64_t offset,std::span<std::byte> out){
                for(std::size_t i=0;i<out.size();++i)out[i]=static_cast<std::byte>((offset+i)%251);
                return out.size();
            };
            t->mkdir("/source");
            t->mkdir("/source/empty");
            t->mkdir("/source/nested");
            t->replace("/source/nested/file +%.bin",length,input,{},true);
            auto original=t->stat("/source/nested/file +%.bin");
            check(original.size==length&&original.revision.find('-')!=std::string::npos,"multipart upload");
            t->rename("/source","/destination",false);
            check(t->list("/").size()==1&&t->stat("/destination/empty").directory,"directory rename including empty marker");
            auto info=t->stat("/destination/nested/file +%.bin");check(info.size==length,"multipart copy size");
            for(auto offset:std::array<std::uint64_t,3>{0,(16ULL<<20)-100,length-100}){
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
