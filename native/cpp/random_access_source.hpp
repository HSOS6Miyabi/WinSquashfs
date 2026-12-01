// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>

namespace archivefs {

using SeekProgress=std::function<void(std::uint64_t)>;

class ReadSession {
public:
    virtual ~ReadSession() = default;
    virtual void read_exact(std::uint64_t offset, std::span<std::byte> buffer) const = 0;
    virtual void read_exact_progress(std::uint64_t offset,std::span<std::byte> buffer,const SeekProgress& progress)const {
        read_exact(offset,buffer);
        if(progress)progress(offset+buffer.size());
    }
    virtual void finish() = 0;
};

class RandomAccessSource {
public:
    virtual ~RandomAccessSource() = default;
    virtual std::uint64_t size() const noexcept = 0;
    virtual std::string filename() const { return {}; }
    virtual const char* archive_password() const noexcept { return nullptr; }
    virtual bool has_archive_volumes() const noexcept { return false; }
    virtual std::shared_ptr<const RandomAccessSource> open_archive_volume(std::u16string_view) const { return {}; }
    // Concurrent calls must be safe. A request outside the source is an error.
    void read_exact(std::uint64_t offset, std::span<std::byte> buffer) const {
        auto session = begin_read();
        session->read_exact(offset, buffer);
        session->finish();
    }
    virtual std::unique_ptr<ReadSession> begin_read() const = 0;
    // Check whether a cached generation can still be used.
    virtual void validate() const = 0;
    virtual void validate_path() const { validate(); }
    // True when the source may have changed or requires a periodic identity check.
    virtual bool source_changed() const noexcept { return false; }
};

enum class SourcePolicy { protected_handle, transient_handle };

std::shared_ptr<RandomAccessSource> open_file_source(
    std::filesystem::path path, SourcePolicy policy = SourcePolicy::protected_handle);

} // namespace archivefs
