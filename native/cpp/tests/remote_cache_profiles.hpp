// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "remote_projection.hpp"
#include <array>
#include <cstring>
#include <iostream>
#include <map>
#include <random>
#include <utility>

namespace archivefs::tests {
class CountedRemoteTransport final:public RemoteTransport{
public:
    explicit CountedRemoteTransport(std::shared_ptr<RemoteTransport> t):inner(std::move(t)){}
    unsigned reads=0,lists=0;
    std::string failed_upload;
    std::shared_ptr<RemoteTransport> inner;
    RemoteStat stat(std::string_view path)override{return inner->stat(path);}
    std::vector<RemoteStat> list(std::string_view path)override{++lists;return inner->list(path);}
    void read(std::string_view path,std::uint64_t offset,std::span<std::byte> out,std::string_view revision)override{
        ++reads;inner->read(path,offset,out,revision);
    }
    bool write_at(std::string_view path,std::uint64_t offset,std::span<const std::byte> data,std::string_view revision)override{
        return inner->write_at(path,offset,data,revision);
    }
    bool resize(std::string_view path,std::uint64_t size)override{return inner->resize(path,size);}
    void replace(std::string_view path,std::uint64_t size,const RemoteInput& input,std::string_view revision,bool exclusive)override{
        if(!failed_upload.empty()&&path==failed_upload)throw RemoteFailure(RemoteError::offline,"Test upload failure");
        inner->replace(path,size,input,revision,exclusive);
    }
    void mkdir(std::string_view path)override{inner->mkdir(path);}
    void remove(std::string_view path,bool directory)override{inner->remove(path,directory);}
    void rename(std::string_view from,std::string_view to,bool overwrite)override{inner->rename(from,to,overwrite);}
};
inline void cache_check(bool result,const char* message){if(!result)throw std::runtime_error(message);}
inline void test_remote_cache_profiles(RemoteConnection base,const std::filesystem::path& root){
    namespace fs=std::filesystem;
    constexpr std::uint64_t MiB=1ULL<<20;
    auto local=root/("profile-isolation-"+std::to_string(std::random_device{}()));
    struct Cleanup{fs::path path;~Cleanup(){std::error_code ec;fs::remove_all(path,ec);}} cleanup{local};
    auto server=make_remote_transport(base);
    constexpr std::string_view initial="0123456789";
    for(auto path:{"/cache-a.bin","/cache-a-second.bin","/cache-b.bin","/cache-direct.bin"})
        server->replace(path,initial.size(),[initial](std::uint64_t offset,std::span<std::byte> out){
            auto n=std::min(out.size(),initial.size()-static_cast<std::size_t>(offset));
            std::memcpy(out.data(),initial.data()+static_cast<std::size_t>(offset),n);return n;
        },{},true);
    auto a=base,b=base,direct=base;
    a.name="cache-a";a.cache_mode="writeback";a.cache_mib=1;a.read_cache_mib=0;a.metadata_seconds=0;
    b.name="cache-b";b.cache_mode="writeback";b.cache_mib=2;b.read_cache_mib=1;b.metadata_seconds=60;
    direct.name="cache-direct";direct.cache_mode="direct";direct.cache_mib=0;direct.read_cache_mib=0;direct.metadata_seconds=0;
    std::map<std::string,std::shared_ptr<CountedRemoteTransport>> transports;
    auto p=remote_projection(base.protocol,{a,b,direct},local,{},[&](RemoteConnection c){
        auto name=c.name;
        auto t=std::make_shared<CountedRemoteTransport>(make_remote_transport(std::move(c)));
        transports.emplace(name,t);return t;
    });
    auto first=p->open(u"\\cache-a\\cache-a.bin");
    auto second=p->open(u"\\cache-b\\cache-b.bin");
    auto third=p->open(u"\\cache-direct\\cache-direct.bin");
    cache_check(first&&second&&third,"all three independent profiles open");
    cache_check(static_cast<bool>(p->open(u"\\cache-a\\cache-a.bin")),"uncached profile lookup");
    cache_check(static_cast<bool>(p->open(u"\\cache-b\\cache-b.bin")),"cached profile lookup");
    auto ta=transports.at(a.name),tb=transports.at(b.name);
    cache_check(ta->lists==2&&tb->lists==1,"per-profile metadata cache lifetime");
    std::array<std::byte,4> result{};
    for(unsigned i=0;i<2;++i){
        cache_check(p->read(first,0,result)==4&&!std::memcmp(result.data(),"0123",4),"uncached read");
        cache_check(p->read(second,0,result)==4&&!std::memcmp(result.data(),"0123",4),"cached read");
    }
    cache_check(ta->reads==2&&tb->reads==1,"per-profile read cache enabled and disabled");
    p->resize(first,MiB);p->resize(second,2*MiB);
    auto check_limit=[&](const ProjectedNodePtr& node,std::uint64_t size){
        bool full=false;try{p->resize(node,size);}catch(const RemoteFailure& e){full=e.code()==RemoteError::no_space;}
        cache_check(full,"independent write cache capacity enforced");
    };
    check_limit(first,MiB+1);check_limit(second,2*MiB+1);
    constexpr std::string_view patch="AB";
    const auto data=std::as_bytes(std::span(patch.data(),patch.size()));
    cache_check(p->write(first,3,data,false,false)==2,"profile A cached write");
    cache_check(p->write(second,4,data,false,false)==2,"profile B cached write");
    cache_check(server->stat("/cache-a.bin").size==10&&server->stat("/cache-b.bin").size==10,"writeback stays local until flush");
    cache_check(p->read(first,2,result)==4&&!std::memcmp(result.data(),"2AB5",4),"read back staged profile A data");
    cache_check(p->read(second,3,result)==4&&!std::memcmp(result.data(),"3AB6",4),"read back staged profile B data");
    bool native=false;
    try{native=p->write(third,10,data,false,false)==2;}
    catch(const RemoteFailure& e){if(e.code()!=RemoteError::unsupported)throw;}
    cache_check(native==(base.protocol!=RemoteProtocol::s3),"direct policy chooses native append or rejects unsupported S3 write");
    cache_check(server->stat("/cache-direct.bin").size==(native?12u:10u),"direct profile server size");
    auto protocol_dir=local/fs::path(to_utf16(std::string(remote_protocol_name(base.protocol))));
    cache_check(!fs::exists(protocol_dir/"cache-direct"),"direct profile has no local write cache");
    p->flush(first);
    cache_check(server->stat("/cache-a.bin").size==MiB&&server->stat("/cache-b.bin").size==10,"flushing one connection does not flush another");
    p->flush(second);
    cache_check(server->stat("/cache-b.bin").size==2*MiB,"second profile flush");
    server->read("/cache-a.bin",2,result,server->stat("/cache-a.bin").revision);
    cache_check(!std::memcmp(result.data(),"2AB5",4),"committed first profile data");
    server->read("/cache-b.bin",3,result,server->stat("/cache-b.bin").revision);
    cache_check(!std::memcmp(result.data(),"3AB6",4),"committed second profile data");
    auto another=p->open(u"\\cache-a\\cache-a-second.bin");
    cache_check(static_cast<bool>(another),"second file in first connection");
    p->resize(first,0);p->resize(second,0);
    cache_check(p->write(first,0,data,false,false)==2,"stage first upload");
    cache_check(p->write(another,0,data,false,false)==2,"stage another upload");
    cache_check(p->write(second,0,data,false,false)==2,"stage independent connection upload");
    ta->failed_upload="/cache-a.bin";
    bool failed=false;try{p->flush({});}catch(const RemoteFailure& e){failed=e.code()==RemoteError::offline;}
    cache_check(failed,"aggregate flush reports upload failure");
    cache_check(server->stat("/cache-a.bin").size==MiB,"failed upload preserves remote content");
    server->read("/cache-a-second.bin",0,std::span(result).first(2),server->stat("/cache-a-second.bin").revision);
    cache_check(!std::memcmp(result.data(),"AB",2),"other file in same connection flushed");
    cache_check(server->stat("/cache-b.bin").size==2,"independent connection flushed");
    ta->failed_upload.clear();
    p->recover(first,false);
    cache_check(server->stat("/cache-a.bin").size==2,"failed upload remains recoverable");
    p->remove(first);p->remove(another);p->remove(second);p->remove(third);
    std::cout<<"PASS "<<remote_protocol_name(base.protocol)<<" independent cache policies, read and metadata caches, quotas and flushes\n";
}
}
