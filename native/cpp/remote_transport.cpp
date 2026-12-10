// SPDX-License-Identifier: GPL-3.0-only
#include "remote_transport.hpp"
#include <algorithm>
#include <cctype>
#include <limits>
#include <map>
#include <exception>
#include <random>
#include <set>

namespace archivefs {
namespace {
bool control(std::string_view s){return std::any_of(s.begin(),s.end(),[](unsigned char c){return c<32||c==127;});}
}
bool copy_remote_directory(RemoteTransport& transport,std::string_view from,std::string_view to){
    validate_remote_path(from);validate_remote_path(to);
    if(from=="/"||to=="/"||from==to||to.starts_with(std::string(from)+"/")||
       from.starts_with(std::string(to)+"/"))throw std::invalid_argument("Overlapping remote directory copy");
    auto absent=[&](std::string_view path){
        try{(void)transport.stat(path);return false;}
        catch(const RemoteFailure& e){if(e.code()!=RemoteError::missing)throw;return true;}
    };
    if(!absent(to))throw RemoteFailure(RemoteError::exists,"Remote directory destination exists");
    struct Item {std::string source,relative;RemoteStat info;unsigned depth;};
    std::vector<Item> plan{{std::string(from),{},transport.stat(from),0}};
    if(!plan.front().info.directory)throw std::invalid_argument("Remote source is not a directory");
    for(std::size_t i=0;i<plan.size();++i){
        if(!plan[i].info.directory)continue;
        const auto parent=plan[i];
        if(parent.depth>=128)throw std::length_error("Remote directory copy depth exceeded");
        std::set<std::string> names;
        for(auto& row:transport.list(parent.source)){
            if(!names.insert(row.name).second)throw RemoteFailure(RemoteError::conflict,"Duplicate remote directory member");
            if(plan.size()>=100000)throw std::length_error("Remote directory copy entry limit exceeded");
            auto path=remote_join(parent.source,row.name);
            auto relative=parent.relative+"/"+row.name;
            plan.push_back({std::move(path),std::move(relative),std::move(row),parent.depth+1});
        }
    }
    // No final destination is touched until the entire staged tree is copied.
    std::random_device random;
    std::string stage;
    for(unsigned attempt=0;attempt<16;++attempt){
        auto candidate=remote_join(remote_parent(to),".archivefs-tree-"+std::to_string(random())+"-"+std::to_string(random())+"-"+std::to_string(random()));
        if(!absent(candidate))continue;
        transport.mkdir(candidate);
        stage=std::move(candidate);break;
    }
    if(stage.empty())throw RemoteFailure(RemoteError::conflict,"Cannot reserve remote staging directory");
    std::size_t attempted=1;
    auto cleanup=[&]{
        // Only remove paths in the private directory created by this operation.
        std::exception_ptr error;
        while(attempted){
            auto& item=plan[--attempted];
            auto path=stage+item.relative;
            try{if(!absent(path))transport.remove(path,item.info.directory);}
            catch(...){if(!error)error=std::current_exception();}
        }
        if(error)std::rethrow_exception(error);
    };
    auto unchanged=[](const RemoteStat& expected,const RemoteStat& current){
        return expected.directory==current.directory&&expected.size==current.size&&expected.modified==current.modified&&
            (expected.revision.empty()||expected.revision==current.revision);
    };
    bool unsupported=false;
    try{
        for(std::size_t i=1;i<plan.size();++i){
            const auto& item=plan[i];auto target=stage+item.relative;
            attempted=i+1;
            if(!unchanged(item.info,transport.stat(item.source)))
                throw RemoteFailure(RemoteError::conflict,"Remote source changed during directory copy");
            if(item.info.directory)transport.mkdir(target);
            else if(!transport.copy(item.source,target,false)){unsupported=true;break;}
            if(!item.info.directory){
                auto result=transport.stat(target);
                if(result.directory||result.size!=item.info.size)
                    throw RemoteFailure(RemoteError::protocol,"Incomplete remote file copy");
                if(transport.supports_time_update(item.info.accessed.has_value(),true))
                    (void)transport.set_times(target,item.info.accessed,item.info.modified);
            }
        }
        if(!unsupported){
            // Detect added, removed or replaced members before publishing.
            std::map<std::string,std::vector<const Item*>,std::less<>> children;
            for(std::size_t i=1;i<plan.size();++i)children[remote_parent(plan[i].source)].push_back(&plan[i]);
            for(const auto& item:plan){
                if(!unchanged(item.info,transport.stat(item.source)))
                    throw RemoteFailure(RemoteError::conflict,"Remote source changed during directory copy");
                if(item.info.directory){
                    auto entries=transport.list(item.source);
                    auto& expected=children[item.source];
                    if(entries.size()!=expected.size())throw RemoteFailure(RemoteError::conflict,"Remote directory changed during copy");
                    std::sort(entries.begin(),entries.end(),[](auto& a,auto& b){return a.name<b.name;});
                    std::sort(expected.begin(),expected.end(),[](auto* a,auto* b){return a->info.name<b->info.name;});
                    for(std::size_t i=0;i<entries.size();++i)if(entries[i].name!=expected[i]->info.name||!unchanged(expected[i]->info,entries[i]))
                        throw RemoteFailure(RemoteError::conflict,"Remote directory member changed during copy");
                }
            }
            // Set directory times after creating their children.
            for(auto i=plan.rbegin();i!=plan.rend();++i)
                if(i->info.directory&&transport.supports_time_update(i->info.accessed.has_value(),true))
                    (void)transport.set_times(stage+i->relative,i->info.accessed,i->info.modified);
            if(!absent(to))throw RemoteFailure(RemoteError::exists,"Remote directory destination appeared during copy");
            transport.rename(stage,to,false);
            return true;
        }
    }catch(...){
        auto original=std::current_exception();
        try{cleanup();}
        catch(...){throw RemoteFailure(RemoteError::conflict,"Directory copy failed and remote staging cleanup was incomplete");}
        std::rethrow_exception(original);
    }
    cleanup();return false;
}
std::string_view remote_protocol_name(RemoteProtocol p)noexcept{
    switch(p){case RemoteProtocol::dav:return "dav";case RemoteProtocol::s3:return "s3";
    case RemoteProtocol::ftp:return "ftp";case RemoteProtocol::ftps:return "ftps";
    case RemoteProtocol::sftp:return "sftp";case RemoteProtocol::scp:return "scp";}
    return "";
}
RemoteProtocol parse_remote_protocol(std::string_view n){
    for(auto p:{RemoteProtocol::dav,RemoteProtocol::s3,RemoteProtocol::ftp,RemoteProtocol::ftps,RemoteProtocol::sftp,RemoteProtocol::scp})
        if(n==remote_protocol_name(p))return p;
    throw std::invalid_argument("Unknown remote filesystem protocol");
}
void validate_remote_path(std::string_view path){
    if(path.empty()||path.front()!='/'||path.size()>32768||path.find('\0')!=path.npos||control(path)||
       path.find('\\')!=path.npos)throw std::invalid_argument("Invalid remote path");
    if(path=="/")return;
    path.remove_prefix(1);
    while(!path.empty()){
        auto pos=path.find('/');
        auto part=path.substr(0,pos);
        if(part.empty()||part=="."||part=="..")throw std::invalid_argument("Invalid remote path component");
        if(pos==path.npos)break;
        path.remove_prefix(pos+1);
        if(path.empty())throw std::invalid_argument("Unexpected trailing slash");
    }
}
std::string remote_join(std::string_view parent,std::string_view component){
    validate_remote_path(parent);
    if(component.empty()||component.find('/')!=component.npos||component=="."||component=="..")
        throw std::invalid_argument("Invalid remote name");
    auto path=std::string(parent);if(path!="/")path+='/';path+=component;validate_remote_path(path);return path;
}
std::string remote_parent(std::string_view path){
    validate_remote_path(path);auto i=path.rfind('/');return i==0?"/":std::string(path.substr(0,i));
}
std::string remote_name(std::string_view path){
    validate_remote_path(path);return path=="/"?"/":std::string(path.substr(path.rfind('/')+1));
}
std::string remote_url_path(std::string_view path){
    constexpr char hex[]="0123456789ABCDEF";
    std::string out;out.reserve(path.size());
    for(unsigned char c:path){
        if((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'||c=='_'||c=='.'||c=='~'||c=='/')out+=static_cast<char>(c);
        else{out+='%';out+=hex[c>>4];out+=hex[c&15];}
    }
    return out;
}
std::string remote_shell_quote(std::string_view value){
    if(value.find('\0')!=value.npos)throw std::invalid_argument("NUL in SSH argument");
    std::string out="'";for(auto c:value){if(c=='\'')out+="'\\''";else out+=c;}out+='\'';return out;
}
void validate_remote_connection(const RemoteConnection& c){
    if(c.name.empty()||c.name.size()>120||c.name=="."||c.name==".."||control(c.name)||
       c.name.find_first_of("\\/:*?\"<>|")!=c.name.npos||c.name.back()=='.'||c.name.back()==' ')
        throw std::invalid_argument("Invalid connection name");
    if(c.endpoint.empty()||c.endpoint.size()>4096||control(c.endpoint)||c.endpoint.find_first_of("@?#")!=c.endpoint.npos)
        throw std::invalid_argument("Endpoint must not include credentials, query or fragment");
    validate_remote_path(c.root);
    if(!c.shell_root.empty())validate_remote_path(c.shell_root);
    if(c.timeout_seconds<1||c.timeout_seconds>3600||c.metadata_seconds>3600||c.cache_mib>32768||c.read_cache_mib>1024)
        throw std::invalid_argument("Invalid connection cache or timeout");
    if(c.cache_mode!="auto"&&c.cache_mode!="writeback"&&c.cache_mode!="direct")throw std::invalid_argument("Invalid remote cache mode");
    if(c.username.size()>4096||c.secret.size()>65536||c.session_token.size()>65536||
       control(c.username)||c.secret.find('\0')!=c.secret.npos||control(c.session_token))
        throw std::invalid_argument("Invalid remote credentials");
    const auto web=c.protocol==RemoteProtocol::dav||c.protocol==RemoteProtocol::s3;
    const auto ftp=c.protocol==RemoteProtocol::ftp||c.protocol==RemoteProtocol::ftps;
    if(web&&!(c.endpoint.starts_with("https://")||c.endpoint.starts_with("http://")))
        throw std::invalid_argument("Use an HTTP or HTTPS endpoint");
    if(ftp&&!(c.endpoint.starts_with("ftp://")||c.endpoint.starts_with("ftps://")))
        throw std::invalid_argument("Use an FTP or FTPS endpoint");
    if(c.protocol==RemoteProtocol::ftp&&!c.endpoint.starts_with("ftp://"))
        throw std::invalid_argument("FTP requires an ftp:// endpoint");
    if(c.protocol==RemoteProtocol::s3&&(c.bucket.empty()||c.bucket.size()>255||
        c.bucket.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789.-")!=c.bucket.npos||
        (!c.region.empty()&&c.region.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-")!=c.region.npos)||
        c.s3_multipart_threshold_mib<5||c.s3_multipart_threshold_mib>5120||
        c.s3_part_mib<5||c.s3_part_mib>5120))
        throw std::invalid_argument("Invalid S3 bucket, signing region or multipart settings");
    if(!web&&!ftp&&(c.endpoint.find_first_of("/\\")!=c.endpoint.npos||c.username.empty()||c.host_key.empty()))
        throw std::invalid_argument("SSH requires host[:port], username and a pinned host key");
    if(c.sudo&&c.protocol!=RemoteProtocol::scp)throw std::invalid_argument("sudo is available only for SCP");
}
std::shared_ptr<RemoteTransport> make_remote_transport(RemoteConnection connection){
    validate_remote_connection(connection);
    if(connection.protocol==RemoteProtocol::sftp||connection.protocol==RemoteProtocol::scp)
        return make_ssh_transport(std::move(connection));
    return make_http_ftp_transport(std::move(connection));
}
}
