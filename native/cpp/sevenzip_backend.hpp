// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "archive_reader.hpp"

namespace archivefs {
#ifdef _WIN32
std::shared_ptr<const ArchiveBackend> open_sevenzip_backend(std::shared_ptr<const RandomAccessSource> source,
    ArchiveFormat format,std::size_t cache_bytes);
#endif
}
