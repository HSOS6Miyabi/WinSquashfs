// SPDX-License-Identifier: GPL-3.0-only
#include "remote_transport.hpp"
#include <iostream>
#include <map>
#include <utility>

using namespace archivefs;
namespace {
void check(bool condition,const char* message){if(!condition)throw std::runtime_error(message);}
class Transport final:public RemoteTransport {
public:
    Transport(std::string before,std::string after,std::string actual)
        :before_(std::move(before)),after_(std::move(after)),actual_(std::move(actual)){}
    RemoteStat stat(std::string_view path)override{
        if(path=="/source")return {"source",true,0,1,{}};
        if(path=="/source/file")return {"file",false,3,2,actual_};
        auto it=staged_.find(path);
        if(it==staged_.end())throw RemoteFailure(RemoteError::missing,"Missing path");
        return it->second;
    }
    std::vector<RemoteStat> list(std::string_view path)override{
        check(path=="/source","unexpected list request");
        return {{"file",false,3,2,lists_++==0?before_:after_}};
    }
    void read(std::string_view,std::uint64_t,std::span<std::byte>,std::string_view)override{
        throw std::logic_error("unexpected client read");
    }
    void replace(std::string_view,std::uint64_t,const RemoteInput&,std::string_view,bool)override{
        throw std::logic_error("unexpected client write");
    }
    void mkdir(std::string_view path)override{
        check(staged_.emplace(std::string(path),RemoteStat{remote_name(path),true,0,1,{}}).second,"duplicate mkdir");
    }
    void remove(std::string_view path,bool directory)override{
        auto it=staged_.find(path);
        check(it!=staged_.end()&&it->second.directory==directory,"invalid cleanup");
        staged_.erase(it);
    }
    void rename(std::string_view from,std::string_view to,bool replace)override{
        check(!replace&&to=="/target"&&staged_.contains(from),"invalid publication");
        published_=true;staged_.clear();
    }
    bool copy(std::string_view from,std::string_view to,bool replace)override{
        check(from=="/source/file"&&!replace,"invalid file copy");
        check(staged_.emplace(std::string(to),stat(from)).second,"duplicate file copy");
        return true;
    }
    bool published()const{return published_;}
    bool clean()const{return staged_.empty();}
private:
    std::string before_,after_,actual_;
    unsigned lists_=0;
    bool published_=false;
    std::map<std::string,RemoteStat,std::less<>> staged_;
};
void scenario(std::string before,std::string after,std::string actual,bool success){
    Transport transport(std::move(before),std::move(after),std::move(actual));
    bool copied=false,conflict=false;
    try{copied=copy_remote_directory(transport,"/source","/target");}
    catch(const RemoteFailure& e){if(e.code()!=RemoteError::conflict)throw;conflict=true;}
    check(copied==success&&conflict!=success,"unexpected directory copy result");
    check(transport.published()==success,"unexpected destination publication");
    check(transport.clean(),"staging directory was not removed");
}
}
int main(){
    try{
        scenario("v1","v1","v1",true);
        scenario("","","",true);
        scenario("","v1","v1",true);
        scenario("v1","","v1",false);
        scenario("v1","v2","v1",false);
        scenario("v1","v1","v2",false);
        std::cout<<"PASS remote directory copy revision validation and staging cleanup\n";
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
