// SPDX-License-Identifier: GPL-3.0-only
#include "winfsp_native.hpp"
#include "decoder_backend.hpp"
#include <windows.h>
#include <array>
#include <atomic>
#include <cstring>
#include <iostream>
#include <system_error>

using namespace archivefs;
namespace {
void require(bool condition,const char* message){if(!condition)throw std::runtime_error(message);}
void require_win32(bool condition,const char* message){if(!condition)throw std::system_error(static_cast<int>(GetLastError()),std::system_category(),message);}
struct Handle {
    HANDLE value=INVALID_HANDLE_VALUE;
    explicit Handle(HANDLE h):value(h){}
    ~Handle(){if(value!=INVALID_HANDLE_VALUE)CloseHandle(value);}
    Handle(const Handle&)=delete;
    Handle& operator=(const Handle&)=delete;
};
class Device final:public DeviceProvider {
public:
    static constexpr unsigned archive_count=32;
    std::atomic<unsigned> reads{0},stats{0},listings{0};
    std::vector<RemoteDevice> devices()override{return {{"test-device","Phone","online"}};}
    std::string root_id()const override{return "/";}
    std::vector<RemoteObject> children(std::string_view device,std::string_view parent)override{
        require(device=="test-device"&&parent=="/","Unexpected simulated device directory");++listings;
        std::vector<RemoteObject> result;
        for(unsigned i=0;i<archive_count;++i)result.push_back(object("/archive-"+std::to_string(i)));
        result.push_back(object("/raw"));result.push_back(object("/plain"));return result;
    }
    RemoteObject stat(std::string_view,std::string_view id)override{++stats;return object(id);}
    void read_exact(std::string_view,std::string_view id,std::uint64_t offset,std::span<std::byte> output)override{
        ++reads;auto data=contents(id);
        require(offset<=data.size()&&output.size()<=data.size()-offset,"Simulated device read range");
        std::memcpy(output.data(),data.data()+static_cast<std::size_t>(offset),output.size());
    }
private:
    static std::string_view contents(std::string_view id){
        if(id.starts_with("/archive-"))return "ZHELLO";
        if(id=="/raw")return "RAW-TEXT";
        if(id=="/plain")return "plain";
        throw DeviceFailure(DeviceError::missing,"Missing simulated device object");
    }
    static RemoteObject object(std::string_view id){
        auto name=id=="/raw"?"not-an-archive.zip":id=="/plain"?"notes.txt":std::string(id.substr(1))+".zip";
        return {std::string(id),std::move(name),false,contents(id).size(),1704067200,"1"};
    }
};
class Backend final:public ArchiveBackend {
public:
    explicit Backend(std::shared_ptr<const RandomAccessSource> source):source_(std::move(source)){}
    ArchiveInfo info()const override{return {ArchiveFormat::zip,1,source_->size(),4096,0};}
    FileInfo stat(InodeId inode)const override{
        if(inode==1)return {1,FileKind::directory,0,1704067200};
        if(inode==2)return {2,FileKind::regular,5,1704067200};
        throw std::out_of_range("Unknown simulated archive inode");
    }
    std::vector<DirectoryEntry> list(InodeId inode)const override{
        require(inode==1,"Simulated archive directory");return {{"inside.txt",stat(2)}};
    }
    void read_exact(InodeId inode,std::uint64_t offset,std::span<std::byte> output)const override{
        require(inode==2,"Simulated archive file");source_->read_exact(offset+1,output);
    }
    void validate_source()const override{source_->validate();}
    void validate_path()const override{source_->validate_path();}
    bool source_changed()const noexcept override{return source_->source_changed();}
private:
    std::shared_ptr<const RandomAccessSource> source_;
};
constexpr DWORD sharing=FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE;
void read_file(const std::wstring& path,std::string_view expected){
    Handle file(CreateFileW(path.c_str(),GENERIC_READ,sharing,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr));
    require_win32(file.value!=INVALID_HANDLE_VALUE,"Open projected file");
    std::array<char,64> bytes{};DWORD read=0;
    require_win32(ReadFile(file.value,bytes.data(),static_cast<DWORD>(bytes.size()),&read,nullptr)!=FALSE,"Read projected file");
    require(std::string_view(bytes.data(),read)==expected,"Projected file contents");
}
}
int main(){
    try{
        auto device=std::make_shared<Device>();std::atomic<unsigned> decoded{0};
        ArchiveSourceOpener opener=[&](std::shared_ptr<const RandomAccessSource> source){
            ++decoded;std::array<std::byte,1> magic{};source->read_exact(0,magic);
            if(magic[0]!=std::byte{'Z'})throw UnknownArchiveFormat();
            return std::make_shared<ArchiveTree>(std::make_shared<ArchiveReader>(std::make_shared<Backend>(std::move(source)),0));
        };
        ArchiveOpener local=[opener](const std::filesystem::path& path,SourcePolicy policy){return opener(open_file_source(path,policy));};
        auto pool=std::make_shared<ImagePool>(std::move(local),ImagePool::Settings{},opener);
        auto projection=device_projection(device,pool,u"metadata-test");
        auto routes=namespace_projection();routes->replace_routes({{u"mtp",projection}});
        auto prefix=u"\\\\afr$\\metadata-"+to_utf16(std::to_string(GetCurrentProcessId()));
        NativeMount mount(routes,u"",prefix);
        std::wstring base(prefix.begin(),prefix.end());base+=L"\\mtp\\Phone";
        WIN32_FIND_DATAW entry{};
        auto search=FindFirstFileW((base+L"\\*").c_str(),&entry);
        require_win32(search!=INVALID_HANDLE_VALUE,"List simulated device directory");
        unsigned count=0;
        do{if(std::wstring_view(entry.cFileName)!=L"."&&std::wstring_view(entry.cFileName)!=L"..")++count;}while(FindNextFileW(search,&entry));
        auto enumeration_error=GetLastError();FindClose(search);
        require(enumeration_error==ERROR_NO_MORE_FILES&&count==Device::archive_count+2,"Complete device directory enumeration");
        for(unsigned i=0;i<Device::archive_count;++i){
            auto path=base+L"\\archive-"+std::to_wstring(i)+L".zip";
            auto attributes=GetFileAttributesW(path.c_str());require_win32(attributes!=INVALID_FILE_ATTRIBUTES,"Query archive candidate attributes");
            require((attributes&FILE_ATTRIBUTE_DIRECTORY)!=0,"Archive candidates remain visible as directories");
        }
        auto archive=base+L"\\archive-0.zip";
        {
            Handle attributes(CreateFileW(archive.c_str(),FILE_READ_ATTRIBUTES,sharing,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr));
            require_win32(attributes.value!=INVALID_HANDLE_VALUE,"Open archive candidate for attributes");
            BY_HANDLE_FILE_INFORMATION info{};require_win32(GetFileInformationByHandle(attributes.value,&info)!=FALSE,"Read archive candidate attributes");
            require((info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)!=0,"Metadata handle directory attributes");
        }
        DWORD security_size=0;
        GetFileSecurityW(archive.c_str(),OWNER_SECURITY_INFORMATION,nullptr,0,&security_size);
        require(GetLastError()==ERROR_INSUFFICIENT_BUFFER&&security_size>0,"Query archive candidate security size");
        std::vector<std::byte> security(security_size);
        require_win32(GetFileSecurityW(archive.c_str(),OWNER_SECURITY_INFORMATION,security.data(),security_size,&security_size)!=FALSE,"Query archive candidate security");
        require(decoded==0&&device->reads==0,"Directory and metadata queries must not decode or read device archives");
        require(device->stats==0&&device->listings==1,"Metadata queries must reuse the listed attributes and directory snapshot");
        std::cout<<"PASS WinFsp device metadata: 32 archive attributes, attribute handle and security queries; 0 decodes, 0 device reads\n";
        {
            Handle directory(CreateFileW(archive.c_str(),FILE_LIST_DIRECTORY,sharing,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr));
            require_win32(directory.value!=INVALID_HANDLE_VALUE,"Open archive directory for content access");
            require(decoded>0&&device->reads>0,"Directory content access must resolve the archive");
        }
        search=FindFirstFileW((archive+L"\\*").c_str(),&entry);
        require_win32(search!=INVALID_HANDLE_VALUE,"List archive contents");bool found=false;
        do{if(std::wstring_view(entry.cFileName)==L"inside.txt")found=true;}while(FindNextFileW(search,&entry));
        FindClose(search);require(found,"Archive content enumeration");
        read_file(archive+L"\\inside.txt","HELLO");
        std::cout<<"PASS WinFsp archive directory listing and nested file read\n";
        auto raw=base+L"\\not-an-archive.zip";
        {
            Handle file(CreateFileW(raw.c_str(),FILE_READ_ATTRIBUTES,sharing,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr));
            require_win32(file.value!=INVALID_HANDLE_VALUE,"Open non-directory archive-named file");
            BY_HANDLE_FILE_INFORMATION info{};require_win32(GetFileInformationByHandle(file.value,&info)!=FALSE,"Query raw file attributes");
            require((info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)==0&&info.nFileSizeLow==8,"Unknown archive format must retain file attributes");
        }
        read_file(raw,"RAW-TEXT");read_file(base+L"\\notes.txt","plain");
        std::cout<<"PASS WinFsp non-directory archive-name fallback and ordinary file read\n";
        mount.unmount();return 0;
    }catch(std::exception const& error){std::cerr<<"FAIL WinFsp device metadata: "<<error.what()<<'\n';return 1;}
}
