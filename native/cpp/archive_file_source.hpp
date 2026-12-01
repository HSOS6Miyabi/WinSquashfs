// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "random_access_source.hpp"
#include <memory>
#include <string_view>
#include <vector>

namespace archivefs {
class ArchivePassword final {
public:
    explicit ArchivePassword(std::string value);
    ~ArchivePassword();
    ArchivePassword(const ArchivePassword&)=delete;
    ArchivePassword& operator=(const ArchivePassword&)=delete;
    std::string_view value()const noexcept{return value_;}
    const char* c_str()const noexcept{return value_.c_str();}
private:
    std::string value_;
};
using ArchivePasswordPtr=std::shared_ptr<const ArchivePassword>;
bool is_numbered_archive_name(std::u16string_view name);
struct ArchiveVolumePlan {
    bool concatenated=false;
    std::u16string filename;
    // The first member is the primary volume; numbered streams use numeric order.
    std::vector<std::u16string> members;
    bool operator==(const ArchiveVolumePlan&)const=default;
};
bool may_have_archive_volumes(std::u16string_view name);
ArchiveVolumePlan plan_archive_volumes(std::u16string_view name,const std::vector<std::u16string>& siblings);
using ArchiveVolumeOpener=std::function<std::shared_ptr<RandomAccessSource>(std::u16string_view)>;
std::shared_ptr<RandomAccessSource> open_archive_volumes(const ArchiveVolumePlan& plan,
    const ArchiveVolumeOpener& open,std::function<void()> validate_members={});
std::filesystem::path first_archive_part(const std::filesystem::path& path);
std::shared_ptr<RandomAccessSource> with_archive_password(std::shared_ptr<RandomAccessSource> source,ArchivePasswordPtr password);
std::shared_ptr<RandomAccessSource> open_archive_file_source(const std::filesystem::path& path,
    SourcePolicy policy=SourcePolicy::protected_handle,ArchivePasswordPtr password={});
#ifdef _WIN32
std::shared_ptr<RandomAccessSource> with_saved_archive_password(const std::filesystem::path& path,std::shared_ptr<RandomAccessSource> source);
void save_archive_password(const std::filesystem::path& path,const ArchivePassword& password,bool remember=true);
void forget_archive_password(const std::filesystem::path& path);
#endif
}
