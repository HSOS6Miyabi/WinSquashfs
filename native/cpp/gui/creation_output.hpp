// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "../archive_reader.hpp"

namespace archivefs {
inline std::filesystem::path suggested_creation_output(
    std::span<const std::filesystem::path> sources,ArchiveFormat format,bool separate){
    namespace fs=std::filesystem;
    if(sources.empty())return {};
    auto first=sources.front().lexically_normal();
    while(first.has_relative_path()&&!first.has_filename())first=first.parent_path();
    auto parent=first.parent_path();
    if(parent.empty())parent=fs::path(".");
    if(separate)return parent;
    auto name=sources.size()==1?first.stem():fs::path("archive");
    if(name.empty())name=fs::path("archive");
    switch(format){
    case ArchiveFormat::squashfs:name+=u".squashfs";break;
    case ArchiveFormat::dwarfs:name+=u".dwarfs";break;
    case ArchiveFormat::erofs:name+=u".erofs";break;
    default:throw std::invalid_argument("unknown creation format");
    }
    return parent/name;
}
}
