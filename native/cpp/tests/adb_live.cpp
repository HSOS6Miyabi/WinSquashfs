// SPDX-License-Identifier: GPL-3.0-only
#include "../device_provider.hpp"
#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <future>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>
using namespace archivefs;
namespace {
void check(bool ok, const char* message) { if(!ok)throw std::runtime_error(message); }
constexpr std::uint64_t sparse_offset=0x100000003ULL;
constexpr std::string_view filename="中文 '文件\n😀.bin";
constexpr std::size_t payload_size=262144+37;
std::byte expected(std::uint64_t index) {
    return std::byte((index*29+(index>>8))&255);
}
}
int main(int argc,char** argv) {
    if(argc!=4&&argc!=5) {
        std::cerr<<"usage: adb_live_tests SERIAL DIRECTORY plain|root|shell [PORT]\n";
        return 2;
    }
    try {
        AdbOptions options;
        std::string mode=argv[3];
        check(mode=="plain"||mode=="root"||mode=="shell","Invalid access mode");
        options.root=mode=="root";
        if(argc==5) {
            auto port=std::stoi(argv[4]);
            check(port>0&&port<=65535,"Invalid port");
            options.port=static_cast<std::uint16_t>(port);
        }
        auto provider=make_adb_provider(options);
        std::string serial=argv[1], parent=argv[2];
        auto devices=provider->devices();
        check(std::any_of(devices.begin(),devices.end(),[&](const auto& d){return d.id==serial&&d.state=="device";}),"Requested device is not online");
        const auto large_path=parent+"/large";
        check(mode!="shell"||large_path.size()>1024,"Shell enumeration requires a path longer than 1024 bytes");
        const auto list_started=std::chrono::steady_clock::now();
        const auto large_entries=provider->children(serial,large_path);
        const auto list_elapsed=std::chrono::steady_clock::now()-list_started;
        check(large_entries.size()==2000,"Large directory entry count incorrect");
        std::array<bool,2000> listed{};
        for(const auto& entry:large_entries){
            check(entry.name.starts_with("file-")&&entry.name.ends_with(".bin"),"Large directory filename incorrect");
            const auto index_text=std::string_view(entry.name).substr(5,entry.name.size()-9);
            unsigned index=0;
            const auto parsed=std::from_chars(index_text.data(),index_text.data()+index_text.size(),index);
            check(parsed.ec==std::errc{}&&parsed.ptr==index_text.data()+index_text.size()&&index<listed.size(),"Large directory file index incorrect");
            check(!listed[index],"Duplicate large directory entry");listed[index]=true;
            check(entry.id==large_path+"/"+entry.name&&!entry.directory&&entry.size==5&&entry.modified>0&&!entry.revision.empty(),"Large directory metadata incorrect");
        }
        std::cout<<"PASS actual adbd 2000-file directory ("<<mode<<"): "
            <<std::chrono::duration<double,std::milli>(list_elapsed).count()<<" ms; path="<<large_path.size()<<" bytes\n";
        if(mode=="shell")return 0;
        auto entries=provider->children(serial,parent);
        auto lookup=[&](std::string_view name)->RemoteObject {
            auto found=std::find_if(entries.begin(),entries.end(),[&](const auto& o){return o.name==name;});
            check(found!=entries.end(),"Expected Unicode or sparse fixture is missing");
            auto stat=provider->stat(serial,found->id);
            check(stat.directory==found->directory&&stat.size==found->size&&stat.revision==found->revision,"Directory and stat metadata differ");
            return stat;
        };
        auto file=lookup(filename);
        check(!file.directory&&file.size==payload_size,"Unexpected data file size");
        check(lookup("空目录").directory,"Directory metadata incorrect");
        auto verify=[&](std::uint64_t offset,std::size_t count) {
            std::vector<std::byte> data(count);
            provider->read_exact(serial,file.id,offset,data);
            for(std::size_t i=0;i<count;++i)check(data[i]==expected(offset+i),"Data mismatch");
        };
        verify(0,1);verify(63,4097);verify(65533,65539);verify(payload_size-32,32);
        std::vector<std::future<void>> reads;
        for(unsigned i=0;i<8;++i)
            reads.push_back(std::async(std::launch::async,verify,i*7919+17,8192));
        for(auto& read:reads)read.get();
        auto sparse=lookup("sparse.bin");
        check(sparse.size==sparse_offset+9,"64-bit sparse file metadata incorrect");
        std::array<std::byte,12> data{};
        provider->read_exact(serial,sparse.id,sparse_offset-3,data);
        constexpr std::string_view tail="ADB-large";
        for(unsigned i=0;i<3;++i)check(data[i]==std::byte{0},"Sparse prefix incorrect");
        for(std::size_t i=0;i<tail.size();++i)check(data[i+3]==std::byte(tail[i]),"64-bit offset data incorrect");
        if(options.root) {
            auto private_dir=lookup("private");
            check(private_dir.directory,"Root fixture directory missing");
            auto private_entries=provider->children(serial,private_dir.id);
            auto marker=std::find_if(private_entries.begin(),private_entries.end(),[](const auto& o){return o.name=="marker.bin";});
            check(marker!=private_entries.end()&&!marker->directory,"Root-only fixture missing");
            constexpr std::string_view message="ArchiveFS-root-only";
            check(marker->size==message.size(),"Root-only fixture size incorrect");
            auto marker_stat=provider->stat(serial,marker->id);
            check(marker_stat.size==message.size(),"Root-only stat failed");
            std::array<std::byte,message.size()> bytes{};
            provider->read_exact(serial,marker->id,0,bytes);
            for(std::size_t i=0;i<message.size();++i)check(bytes[i]==std::byte(message[i]),"Root-only data mismatch");
            std::cout<<"PASS root-only directory enumeration, stat and file read\n";
        }
        std::cout<<"PASS actual adbd directory, stat, Unicode, concurrent reads and 64-bit file offset ("<<mode<<")\n";
        return 0;
    } catch(const std::exception& e) { std::cerr<<e.what()<<'\n';return 1; }
}
