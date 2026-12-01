// SPDX-License-Identifier: GPL-3.0-only
#include "archive_tree.hpp"
#include "archive_file_source.hpp"
#include "decoder_backend.hpp"
#include "image_creation.hpp"
#include "projection.hpp"
#include <charconv>
#include <clocale>
#ifdef ARCHIVEFS_WITH_WINFSP
#include "windows_services.hpp"
#endif
#include <iostream>
#include <memory>
#include <string_view>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif

using namespace archivefs;
namespace {
#ifndef ARCHIVEFS_WITH_WINFSP
std::filesystem::path application_directory() {
#ifdef _WIN32
    std::wstring path(512,L'\0');
    for (;;) {
        auto count=GetModuleFileNameW(nullptr,path.data(),static_cast<DWORD>(path.size()));
        if(!count) throw std::system_error(static_cast<int>(GetLastError()),std::system_category(),"GetModuleFileNameW");
        if(count<path.size()) {path.resize(count);return std::filesystem::path(path).parent_path();}
        if(path.size()>=32768) throw std::length_error("application path too long");
        path.resize(path.size()*2);
    }
#else
    return std::filesystem::read_symlink("/proc/self/exe").parent_path();
#endif
}
#endif
#ifdef ARCHIVEFS_WITH_WINFSP
std::stop_source* console_stop=nullptr;
BOOL WINAPI cancel_console(DWORD event){if(event==CTRL_C_EVENT||event==CTRL_BREAK_EVENT){if(console_stop)console_stop->request_stop();return TRUE;}return FALSE;}
struct ConsoleCancellation {
    std::stop_source stop;
    ConsoleCancellation(){console_stop=&stop;if(!SetConsoleCtrlHandler(cancel_console,TRUE)){console_stop=nullptr;throw std::runtime_error("cannot install console handler");}}
    ~ConsoleCancellation(){SetConsoleCtrlHandler(cancel_console,FALSE);console_stop=nullptr;}
};
#endif
std::uint64_t number(std::u16string_view text) {
    auto str=to_utf8(text);
    std::uint64_t n=0;
    auto [ptr,ec]=std::from_chars(str.data(),str.data()+str.size(),n);
    if(ec!=std::errc{}||ptr!=str.data()+str.size()) throw std::invalid_argument("invalid unsigned number");
    return n;
}
std::string_view codec_name(const ArchiveInfo& info) {
    if(!filesystem_image_format(info.format)){
        switch(info.compression){
        case 1:return "gzip";
        case 2:return "bzip2";
        case 3:return "compress";
        case 5:return "lzma";
        case 6:return "xz";
        case 9:return "lzip";
        case 13:return "lz4";
        case 14:return "zstd";
        default:return "Archive-defined compression";
        }
    }
    if(info.format!=ArchiveFormat::squashfs) return "Image-defined compression";
    switch(info.compression) {
    case 1:return "gzip";case 2:return "lzma";case 3:return "lzo";case 4:return "xz";
    case 5:return "lz4";case 6:return "zstd";default:return "Unknown";
    }
}
struct UsageError:std::runtime_error {using std::runtime_error::runtime_error;};
struct Language {
    bool chinese=false;
    std::string_view tr(std::string_view en,std::string_view zh) const {return chinese?zh:en;}
    std::string_view kind(FileKind type) const {
        switch(type) {
        case FileKind::directory:return tr("Folder","文件夹");
        case FileKind::regular:return tr("File","文件");
        case FileKind::symlink:return tr("Symbolic link","符号链接");
        default:return tr("Special file","特殊文件");
        }
    }
};
std::shared_ptr<ArchiveReader> open_archive(const std::filesystem::path& source,const std::filesystem::path& modules,ArchivePasswordPtr password={}) {
    std::shared_ptr<const RandomAccessSource> input=open_archive_path_source(source,make_archive_source_opener(modules),SourcePolicy::protected_handle,std::move(password));
    auto backend=open_decoder_backend(std::move(input),modules);
    auto info=backend->info();
    // A format-specific block size avoids splitting normal SquashFS blocks.
    auto page_size=recommended_page_size(info);
    return std::make_shared<ArchiveReader>(std::move(backend),64u<<20,page_size);
}
int cli(std::vector<std::u16string> args) {
    Language language;
    ArchivePasswordPtr password;
    auto modules=application_directory();
    auto tools=modules / "tools";
    for(;;) {
        if(args.size()>=2&&args[0]==u"--lang") {
            if(args[1]==u"zh-CN") language.chinese=true;
            else if(args[1]==u"en-US") language.chinese=false;
            else if(args[1]==u"system") {
#ifdef _WIN32
                language.chinese=PRIMARYLANGID(GetUserDefaultUILanguage())==LANG_CHINESE;
#endif
            } else throw std::invalid_argument("invalid language setting");
            args.erase(args.begin(),args.begin()+2);
        } else if(!args.empty()&&args[0]==u"--password-stdin") {
            if(password)throw UsageError("Duplicate password option");
            std::string value;
#ifdef _WIN32
            HANDLE input=GetStdHandle(STD_INPUT_HANDLE);DWORD original=0;
            const bool console=GetConsoleMode(input,&original)!=FALSE;
            struct Echo{HANDLE h;DWORD mode;bool changed;~Echo(){if(changed)SetConsoleMode(h,mode);}} echo{input,original,false};
            if(console){
                if(!SetConsoleMode(input,original&~ENABLE_ECHO_INPUT))throw std::runtime_error("Cannot disable password echo");
                echo.changed=true;
                std::wstring line(1026,L'\0');DWORD count=0;
                if(!ReadConsoleW(input,line.data(),static_cast<DWORD>(line.size()),&count,nullptr)){SecureZeroMemory(line.data(),line.size()*sizeof(wchar_t));throw std::runtime_error("Cannot read password");}
                auto units=count;
                while(units&&(line[units-1]==L'\r'||line[units-1]==L'\n'))--units;
                try{value=to_utf8(std::u16string_view(reinterpret_cast<const char16_t*>(line.data()),units));}
                catch(...){SecureZeroMemory(line.data(),line.size()*sizeof(wchar_t));throw;}
                SecureZeroMemory(line.data(),line.size()*sizeof(wchar_t));std::cerr<<'\n';
            }else
#endif
            {
                for(char ch;std::cin.get(ch)&&ch!='\n';){
                    if(value.size()>=1025)throw UsageError("Password exceeds 1024 bytes");
                    value+=ch;
                }
                if(!value.empty()&&value.back()=='\r')value.pop_back();
            }
            password=std::make_shared<ArchivePassword>(std::move(value));
            args.erase(args.begin());
        } else if(args.size()>=2&&args[0]==u"--decoder-directory") {
            modules=std::filesystem::path(args[1]);args.erase(args.begin(),args.begin()+2);
        } else if(args.size()>=2&&args[0]==u"--tools-directory") {
            tools=std::filesystem::path(args[1]);args.erase(args.begin(),args.begin()+2);
        } else break;
    }
    if(args.size()==1&&(args[0]==u"--help"||args[0]==u"help")) {
        std::cout<<language.tr("Usage: archivefs [--lang en-US|zh-CN|system] [--password-stdin] info|list|search|read|readlink|verify|unpack|batch-unpack|pack|create|batch-create|mount|eject|mount-menu|unc-start|unc-stop|unc-path|unc-alias|unc-open|unc-status|serve|doctor ...\n",
            "用法：archivefs [--lang en-US|zh-CN|system] [--password-stdin] info|list|search|read|readlink|verify|unpack|batch-unpack|pack|create|batch-create|mount|eject|mount-menu|unc-start|unc-stop|unc-path|unc-alias|unc-open|unc-status|serve|doctor ...\n");return 0;
    }
    if(args.size()==1&&(args[0]==u"--version"||args[0]==u"version")) {std::cout<<ARCHIVEFS_VERSION<<'\n';return 0;}
    if(args.empty()) throw UsageError("invalid command arguments");
    const auto command=args[0];
    if(password&&command!=u"info"&&command!=u"list"&&command!=u"search"&&command!=u"read"&&command!=u"readlink"&&command!=u"verify"&&command!=u"unpack"&&command!=u"password-save"&&command!=u"password-session"
#ifdef ARCHIVEFS_WITH_WINFSP
       &&command!=u"mount"
#endif
       )
        throw UsageError("Password option is only supported for archive reads, mounting and credential commands");
#ifdef _WIN32
    if((command==u"password-save"||command==u"password-session")&&args.size()==2&&password){
        ArchiveTree tree(open_archive(std::filesystem::path(args[1]),modules,password));
        if(!tree.check_password())throw UsageError("Archive contains no encrypted members");
        save_archive_password(std::filesystem::path(args[1]),*password,command==u"password-save");return 0;
    }
    if(command==u"password-forget"&&args.size()==2){forget_archive_password(std::filesystem::path(args[1]));return 0;}
#endif
#ifdef ARCHIVEFS_WITH_WINFSP
    if(command==u"mtp-worker"&&args.size()==1)return run_mtp_worker();
    if(command==u"migrate-settings"&&args.size()==1){migrate_settings();return 0;}
    if(command==u"mount-menu"&&args.size()==2){
        if(args[1]==u"status"){
            auto state=mount_menu_state();
            std::cout<<(state==MountMenuState::registered?"registered":state==MountMenuState::absent?"absent":"incomplete")<<'\n';
        }else if(args[1]==u"enable"||args[1]==u"disable"){
            try{set_mount_menu(args[1]==u"enable",language.chinese);}
            catch(const MountMenuPackageError& error){std::cerr<<error.what()<<'\n';return 3;}
        }
        else throw UsageError("mount-menu requires status, enable or disable");
        return 0;
    }
    if(command==u"doctor"&&args.size()==1){std::cout<<winfsp_runtime_info()<<'\n';return 0;}
    if(command==u"unc-start"&&args.size()==1){ConsoleCancellation c;start_agent(c.stop.get_token());auto cfg=Settings::load();for(auto& s:cfg.shares())std::cout<<to_utf8(u"\\\\"+s.server+u"\\"+s.name)<<'\n';for(auto& kind:enabled_device_shares(cfg))std::cout<<to_utf8(u"\\\\sfs$\\"+kind)<<'\n';return 0;}
    if(command==u"remote-copy"&&(args.size()==5||args.size()==6)){
        copy_remote_file(to_utf8(args[1]),to_utf8(args[2]),to_utf8(args[3]),to_utf8(args[4]),args.size()==6&&args[5]==u"--replace");return 0;
    }
    if(command==u"remote-retry"&&args.size()==4){
        recover_remote_file(to_utf8(args[1]),to_utf8(args[2]),to_utf8(args[3]));return 0;
    }
    if(command==u"remote-discard"&&args.size()==5&&args[4]==u"--confirm"){
        recover_remote_file(to_utf8(args[1]),to_utf8(args[2]),to_utf8(args[3]),true);return 0;
    }
    if(command==u"remote-list"&&args.size()==1){
        for(auto& connection:load_remote_connections())std::cout<<remote_protocol_name(connection.protocol)<<'\t'<<connection.name<<'\n';return 0;
    }
    if(command==u"devices"&&args.size()==2){
        for(auto& d:list_connected_devices(make_device_provider(args[1],Settings::load())))
            std::cout<<d.device.state<<'\t'<<to_utf8(d.component)<<'\t'<<d.device.id<<'\n';
        return 0;
    }
    if(command==u"unc-stop"&&args.size()==1){stop_agent();return 0;}
    if(command==u"unc-status"&&args.size()==1){std::cout<<(agent_running()?language.tr("Running","运行中"):language.tr("Stopped","已停止"))<<'\n';return 0;}
    if(command==u"unc-path"&&args.size()==2){std::cout<<to_utf8(Settings::load().unc_path(args[1]))<<'\n';return 0;}
    if(command==u"unc-alias"&&args.size()==2){ConsoleCancellation c;std::cout<<to_utf8(register_unc_alias(args[1],c.stop.get_token()))<<'\n';return 0;}
    if(command==u"unc-open"&&args.size()==2){ConsoleCancellation c;open_unc(args[1],c.stop.get_token());return 0;}
    if(command==u"eject"&&args.size()==2){eject_volume(args[1]);return 0;}
    if(command==u"mount"&&(args.size()==2||args.size()==3)){ConsoleCancellation c;MountedVolume mount(args[1],modules,args.size()==3?args[2]:u"",password);std::cout<<to_utf8(mount.drive())<<std::endl;mount.wait(c.stop.get_token());return 0;}
    if(command==u"serve"&&(args.size()==3||args.size()==4)){auto idle=args.size()==4?number(args[3]):60;if(idle>86400)throw std::invalid_argument("invalid idle timeout");ConsoleCancellation c;serve_share({args[1],args[2]},modules,static_cast<unsigned>(idle),c.stop.get_token());return 0;}
#endif
    if(args.size()<2)throw UsageError("invalid command arguments");
    if(command==u"batch-unpack"){
        if(args.size()<3)throw UsageError("batch-unpack OUTPUT_DIRECTORY IMAGE...");
        std::vector<std::filesystem::path> images;
        for(std::size_t i=2;i<args.size();++i)images.emplace_back(args[i]);
        auto outputs=extract_batch(images,args[1],make_archive_opener(modules));
        for(auto const& p:outputs)std::cout<<to_utf8(p.u16string())<<'\n';
        return 0;
    }
    if(command==u"create"||command==u"batch-create"||command==u"pack") {
        CreationOptions options;
        std::vector<std::filesystem::path> inputs;
        std::filesystem::path output;
        if(command==u"create"||command==u"batch-create") {
            if(args.size()<5)throw UsageError("create FORMAT PRESET OUTPUT SOURCE...");
            auto format=args[1]==u"SquashFS"||args[1]==u"squashfs"?ArchiveFormat::squashfs:
                args[1]==u"DwarFS"||args[1]==u"dwarfs"?ArchiveFormat::dwarfs:
                args[1]==u"EROFS"||args[1]==u"erofs"?ArchiveFormat::erofs:ArchiveFormat::unknown;
            auto preset=number(args[2]);if(preset<1||preset>8)throw std::invalid_argument("invalid compression preset");
            options=CreationOptions::for_preset(format,static_cast<CompressionPreset>(preset));
            output=args[3];for(std::size_t i=4;i<args.size();++i)inputs.emplace_back(args[i]);
        }else{
            if(args.size()!=3&&args.size()!=4)throw UsageError("pack SOURCE OUTPUT [CODEC]");
            inputs.emplace_back(args[1]);output=args[2];if(args.size()==4)options.codec=to_utf8(args[3]);
        }
        auto log=[](std::string_view line){std::cout<<line<<'\n';};
        ImageCreator creator(tools,modules);
        if(command==u"batch-create")creator.create_batch(inputs,output,options,log);
        else creator.create(inputs,output,options,log);
        return 0;
    }
    if(!((command==u"info"||command==u"verify")&&args.size()==2) &&
       !(command==u"list"&&(args.size()==2||args.size()==3)) &&
       !(command==u"search"&&(args.size()==3||args.size()==4)) &&
       !(command==u"readlink"&&args.size()==3) &&
       !(command==u"read"&&args.size()==5) && !(command==u"unpack"&&args.size()==3))
        throw UsageError("invalid command arguments");
    ArchiveTree tree(open_archive(std::filesystem::path(args[1]),modules,password));
    if(command==u"info") {
        auto info=tree.info();std::cout<<archive_format_name(info.format)<<' '<<codec_name(info)<<' '<<info.block_size<<' '<<info.image_size<<'\n';
    } else if(command==u"list") {
        auto directory=args.size()==2?tree.root():tree.find(args[2]);
        if(directory)directory=tree.resolve_link(directory);
        if(!directory||directory->info.kind!=FileKind::directory) throw std::runtime_error("directory not found");
        for(const auto& node:tree.children(directory))
            std::cout<<language.kind(node->info.kind)<<'\t'<<node->info.size<<'\t'<<node->name<<'\n';
    } else if(command==u"search") {
        auto directory=args.size()==4?tree.find(args[3]):tree.root();
        if(!directory||directory->info.kind!=FileKind::directory)throw std::runtime_error("directory not found");
        auto result=tree.search(directory,args[2]);
        for(auto& node:result.nodes)
            std::cout<<language.kind(node->info.kind)<<'\t'<<node->info.size<<'\t'<<to_utf8(tree.path_of(node))<<'\n';
        if(result.truncated)std::cerr<<language.tr("Search limited to 10000 results; refine the query.\n","仅显示前 10000 个搜索结果，请缩小搜索范围。\n");
    } else if(command==u"readlink") {
        auto node=tree.find(args[2]);
        if(!node)throw std::runtime_error("entry not found");
        std::cout<<tree.read_link(node)<<'\n';
    } else if(command==u"read") {
        auto node=tree.find(args[2]);
        if(!node) throw std::runtime_error("entry not found");
        auto offset=number(args[3]),count=number(args[4]);
        if(count>(16u<<20)) throw std::out_of_range("count must be between 0 and 16 MiB");
        std::vector<std::byte> data(static_cast<std::size_t>(count));
        auto n=tree.read(node,offset,data);
        constexpr char hex[]="0123456789ABCDEF";
        std::string result(n*2,'\0');
        for(std::size_t i=0;i<n;++i) {
            auto b=std::to_integer<unsigned char>(data[i]);result[2*i]=hex[b>>4];result[2*i+1]=hex[b&15];
        }
        std::cout<<result<<'\n';
    } else if(command==u"verify") {
        auto report=tree.verify();
        if(language.chinese) std::cout<<"已校验 "<<report.files<<" 个文件，共 "<<report.bytes<<" 字节。\n";
        else std::cout<<"Verified "<<report.files<<" files, "<<report.bytes<<" bytes.\n";
    } else if(command==u"unpack") {
        tree.extract(tree.root(),std::filesystem::path(args[2]));
        std::cout<<language.tr("Extracted ","已提取至 ")<<to_utf8(args[2])<<'\n';
    }
    return 0;
}
} // namespace
#ifdef _WIN32
int wmain(int argc,wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
    std::setlocale(LC_CTYPE,".UTF-8");
    try {
        std::vector<std::u16string> args;
        static_assert(sizeof(wchar_t)==sizeof(char16_t));
        for(int i=1;i<argc;++i) args.emplace_back(reinterpret_cast<const char16_t*>(argv[i]));
        return cli(std::move(args));
    } catch(const UsageError& error) {std::cerr<<error.what()<<'\n';return 2;} catch(const std::exception& error) {std::cerr<<error.what()<<'\n';return 1;}
}
#else
int main(int argc,char** argv) {
    std::setlocale(LC_CTYPE,"C.UTF-8");
    try {
        std::vector<std::u16string> args;
        for(int i=1;i<argc;++i) args.push_back(to_utf16(argv[i]));
        return cli(std::move(args));
    } catch(const UsageError& error) {std::cerr<<error.what()<<'\n';return 2;} catch(const std::exception& error) {std::cerr<<error.what()<<'\n';return 1;}
}
#endif
