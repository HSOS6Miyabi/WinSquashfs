// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "winfsp_native.hpp"
#include "remote_transport.hpp"
#include <filesystem>
#include <stop_token>
#include <stdexcept>
namespace archivefs {
struct LocalAlias {std::u16string name;std::filesystem::path root;};
struct Settings {
    std::filesystem::path root;
    std::vector<LocalAlias> extra_shares;
    std::u16string alias=u"path";
    bool include_drives=true,start_at_login=false,show_tray_icon=true;
    bool enable_mtp=true,enable_adb=true,enable_adb_root=true,show_open_progress=true;
    unsigned adb_port=5037;
    unsigned idle_seconds=60,max_idle_images=8,cache_mib=64,total_cache_mib=512;
    std::string language="system",theme="system";
    static Settings load();
    void save() const;
    std::vector<Share> shares()const;
    std::u16string unc_path(const std::filesystem::path& source)const;
};
std::shared_ptr<DeviceProvider> make_device_provider(std::u16string_view kind,const Settings& settings);
std::vector<std::u16string> enabled_device_shares(const Settings& settings);
std::filesystem::path application_directory();
enum class MountMenuState { absent, registered, incomplete };
struct MountMenuPackageError:std::runtime_error { using std::runtime_error::runtime_error; };
bool mount_menu_installation();
MountMenuState mount_menu_state();
void set_mount_menu(bool enable,bool chinese);
void request_mount_menu(bool enable,bool chinese);
std::filesystem::path settings_directory();
std::vector<RemoteConnection> load_remote_connections();
void save_remote_connections(const std::vector<RemoteConnection>& connections);
void copy_remote_file(std::string_view protocol,std::string_view connection,std::string_view from,std::string_view to,bool replace=false);
void recover_remote_file(std::string_view protocol,std::string_view connection,std::string_view path,bool discard=false);
void paste_remote_files(const std::filesystem::path& directory,const std::vector<std::filesystem::path>& sources,std::stop_token stop={});
std::vector<std::filesystem::path> recent_images();
void remember_image(const std::filesystem::path& path);
void clear_recent_images();
void open_in_explorer(std::u16string_view path);
void migrate_settings();
void start_agent(std::stop_token stop={});
void stop_agent(std::stop_token stop={});
bool agent_running();
int run_agent();
std::u16string register_unc_alias(const std::filesystem::path& source,std::stop_token stop={});
void open_unc(const std::filesystem::path& source,std::stop_token stop={});
class MountedVolume {
public:
    MountedVolume(const std::filesystem::path& source,const std::filesystem::path& decoders,std::u16string drive={},ArchivePasswordPtr password={});
    ~MountedVolume();
    MountedVolume(const MountedVolume&)=delete;
    MountedVolume& operator=(const MountedVolume&)=delete;
    std::u16string drive()const;
    const std::filesystem::path& source()const;
    bool mounted()const noexcept;
    void wait(std::stop_token stop={});
    void unmount();
private:
    struct Impl;std::unique_ptr<Impl> impl_;
};
void eject_volume(std::u16string_view drive);
void serve_share(Share share,const std::filesystem::path& decoders,unsigned idle_seconds,std::stop_token stop);
}
