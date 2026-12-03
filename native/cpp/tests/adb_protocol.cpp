// SPDX-License-Identifier: GPL-3.0-only
#include "../device_provider.hpp"
#include <array>
#include <iostream>
#include <thread>
#include <chrono>
#include <map>
using namespace archivefs;
int main(int argc,char** argv){
    if(argc!=3&&argc!=4)return 99;
    AdbOptions options;options.port=static_cast<std::uint16_t>(std::stoi(argv[1]));options.io_timeout=std::chrono::milliseconds(1200);
    auto mode=std::string(argv[2]);options.root=mode=="root"||mode=="denied"||mode=="large-root";
    if(mode.starts_with("large-")||mode=="links")options.io_timeout=std::chrono::seconds(10);
    auto provider=make_adb_provider(options);
    try{
        if(mode=="short-read"){
            std::array<std::byte,9> bytes{};
            provider->read_exact("serial-1","/storage/short.bin",0,bytes);
            return 80;
        }
        if(mode.starts_with("large-")||mode=="links"||mode=="empty-shell"){
            const std::string parent=argc==4?argv[3]:"/storage";
            const auto started=std::chrono::steady_clock::now();
            const auto entries=provider->children("serial-1",parent);
            std::map<std::string,RemoteObject> by_name;
            for(const auto& entry:entries){
                if(entry.id!=parent+"/"+entry.name||!by_name.emplace(entry.name,entry).second)return 91;
            }
            auto check=[&](const std::string& name,bool directory,std::uint64_t size){
                const auto& entry=by_name.at(name);
                if(entry.directory!=directory||entry.size!=size||entry.revision.empty())throw std::runtime_error("Incorrect metadata for "+name);
            };
            if(mode=="large-sync"){
                if(entries.size()!=2000)return 90;
                for(unsigned i=0;i<2000;++i)check("file-"+std::to_string(i)+".bin",false,0x100000100ULL+i);
                if(provider->children("serial-1",parent).size()!=entries.size())return 89;
            }else if(mode=="links"){
                if(entries.size()!=94)return 88;
                check("file-0.bin",false,0x100000100ULL);
                for(unsigned i=0;i<96;++i){
                    const auto name="link-"+std::to_string(i);
                    if(i==7||i==31||i==32){if(by_name.contains(name))return 87;continue;}
                    check(name,i==63,i==63?0:0x100000100ULL+i);
                }
            }else if(mode=="empty-shell"){
                if(!entries.empty())return 86;
            }else{
                const bool failed=mode=="large-shell-error";
                if(entries.size()!=(failed?2005:2006))return 85;
                for(unsigned i=0;i<2000;++i){
                    const auto name="file-"+std::to_string(i)+".bin";
                    if(failed&&i==0){if(by_name.contains(name))return 84;continue;}
                    check(name,false,5);
                }
                for(const auto& name:{"中文 '文件\n😀.bin",".hidden","..hidden","linked-file"})check(name,false,5);
                check("dir",true,0);check("linked-dir",true,0);
            }
            std::cout<<mode<<": "<<entries.size()<<" entries in "
                <<std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-started).count()<<" ms\n";
            return 0;
        }
        if(mode=="cancel"){
            const auto started=std::chrono::steady_clock::now();
            std::jthread canceller([&]{std::this_thread::sleep_for(std::chrono::milliseconds(150));provider->cancel();});
            try{(void)provider->devices();return 93;}
            catch(const DeviceFailure& e){
                return e.code()==DeviceError::offline&&std::chrono::steady_clock::now()-started<std::chrono::milliseconds(900)?0:92;
            }
        }
        auto devices=provider->devices();
        if(mode=="empty")return devices.empty()?0:98;
        if(devices.size()!=2||devices.front().id!="serial-1"||devices.back().state!="offline")return 97;
        const std::string name="中文 '文件\n😀.bin";
        auto entries=provider->children("serial-1","/storage");
        if(entries.size()!=2||entries[0].name!=name||entries[0].size!=0x100000100ULL||!entries[1].directory)return 96;
        auto stat=provider->stat("serial-1",entries[0].id);
        if(stat.size!=entries[0].size||stat.revision!=entries[0].revision)return 95;
        std::array<std::byte,9> bytes{};provider->read_exact("serial-1",stat.id,0x100000003ULL,bytes);
        for(unsigned i=0;i<bytes.size();++i)if(bytes[i]!=std::byte(i*29))return 94;
        const auto changed_time=provider->stat("serial-1",entries[1].id);
        if(changed_time.revision!=entries[1].revision||changed_time.modified==entries[1].modified||changed_time.revision!="1 100")return 83;
        const auto replaced_directory=provider->stat("serial-1",entries[1].id);
        if(replaced_directory.revision==changed_time.revision||replaced_directory.revision!="1 101")return 82;
        const auto changed_file=provider->stat("serial-1",stat.id);
        if(changed_file.revision==stat.revision||changed_file.revision!="1 99 1700000003")return 81;
        std::cout<<"PASS "<<mode<<" directory identity and file revision\n";
        return 0;
    }catch(DeviceFailure const& e){
        std::cerr<<e.what()<<'\n';
        if(mode=="absent"&&e.code()==DeviceError::unavailable)return 0;
        if(mode=="denied"&&e.code()==DeviceError::permission)return 0;
        if(mode=="timeout"&&e.code()==DeviceError::timeout)return 0;
        if(mode=="short-read"&&e.code()==DeviceError::missing){std::cout<<"PASS short read reports missing\n";return 0;}
        return 1;
    }catch(std::exception const& e){std::cerr<<e.what()<<'\n';return 2;}
}
