// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "random_access_source.hpp"
#include <memory>
#include <string_view>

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
std::filesystem::path first_archive_part(const std::filesystem::path& path);
std::shared_ptr<RandomAccessSource> with_archive_password(std::shared_ptr<RandomAccessSource> source,ArchivePasswordPtr password);
std::shared_ptr<RandomAccessSource> open_archive_file_source(const std::filesystem::path& path,
    SourcePolicy policy=SourcePolicy::protected_handle,ArchivePasswordPtr password={});
#ifdef _WIN32
std::shared_ptr<RandomAccessSource> with_saved_archive_password(const std::filesystem::path& path,std::shared_ptr<RandomAccessSource> source);
void save_archive_password(const std::filesystem::path& path,const ArchivePassword& password);
void forget_archive_password(const std::filesystem::path& path);
#endif
}
