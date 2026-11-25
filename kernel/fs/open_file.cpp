#include "fs/open_file.hpp"

#include "console/console_service.hpp"
#include "runtime/panic.h"
#include "fs/builtin_fs.hpp"
#include "storage/disk_file.hpp"
#include "task/syscall.h"
#include <stdint.h>

namespace tinyos::fs {
const BuiltinFile* OpenFile::file() const noexcept {
    return file_;
}

size_t OpenFile::offset() const noexcept {
    return offset_;
}

size_t OpenFile::reference_count() const noexcept {
    return reference_count_;
}

OpenFileKind OpenFile::kind() const noexcept {
    return kind_;
}

long OpenFile::write(
    std::span<const unsigned char> source
) noexcept {
    if (!can_write()) {
        return -1;
    }
    if (kind_ == OpenFileKind::Console) {
        return console::write_console(source);
    }
    if (kind_ != OpenFileKind::Disk || disk_file_.io.write == nullptr) {
        return -1;
    }
    if (source.empty()) {
        return 0;
    }
    if (offset_ != 0) {
        return -1;
    }

    const auto result = storage::write_empty_disk_file(
        disk_file_.io, *disk_file_.layout, disk_file_.inode_id, source);
    // 后端失败时也可能已经写回部分扇区。
    disk_file_.cache->invalidate_clean();
    if (result.is_error()) {
        return -1;
    }

    offset_ += source.size();
    return static_cast<long>(source.size());
}

OpenFileAccess OpenFile::access() const noexcept {
    return access_;
}

bool OpenFile::can_read() const noexcept {
    return kind_ != OpenFileKind::None &&
        access_ != OpenFileAccess::WriteOnly;
}

bool OpenFile::can_write() const noexcept {
    return kind_ != OpenFileKind::None &&
        access_ != OpenFileAccess::ReadOnly;
}
long OpenFile::read_current(
    std::span<unsigned char> destination
) const noexcept {
    if (!can_read()) {
        return -1;
    }
    if (kind_ == OpenFileKind::Console) {
        const long count = console::read_console_current(destination);
        if (count == 0 && !destination.empty()) {
            return SYSCALL_ERR_WOULD_BLOCK;
        }
        return count;
    }

    if (kind_ == OpenFileKind::Disk) {
        return tinyos::storage::read_disk_file_at(
            *disk_file_.cache, *disk_file_.layout,
            disk_file_.inode_id, offset_,
            destination
        );
    }

    if (kind_ != OpenFileKind::Builtin || file_ == nullptr) {
        return -1;
    }

    return file_->read_at(offset_, destination);
}

int OpenFile::commit_read(size_t count) noexcept {
    if (!can_read()) {
        return -1;
    }
    if (kind_ == OpenFileKind::Console) {
        return console::commit_console_read(count);
    }

    if (kind_ == OpenFileKind::Disk) {
        // read_current 已按当前 inode 的长度裁剪了本次读取。
        if (count > SIZE_MAX - offset_) {
            return -1;
        }

        offset_ += count;
        return 0;
    }

    if (kind_ != OpenFileKind::Builtin ||
        file_ == nullptr ||
        offset_ > file_->bytes.size()) {
        return -1;
    }

    const size_t remaining = file_->bytes.size() - offset_;
    if (count > remaining) {
        return -1;
    }

    offset_ += count;
    return 0;
}

OpenFile* OpenFilePool::acquire(
    const BuiltinFile& file
) noexcept {
    for (OpenFile& entry : files_) {
        if (entry.kind_ == OpenFileKind::None) {
            entry.access_ = OpenFileAccess::ReadOnly;
            entry.file_ = &file;
            entry.offset_ = 0;
            entry.reference_count_ = 1;
            entry.kind_ = OpenFileKind::Builtin;
            return &entry;
        }
    }

    return nullptr;
}

bool OpenFilePool::retain(OpenFile* file) noexcept {
    if (file == nullptr) {
        return false;
    }

    for (OpenFile& entry : files_) {
        if (&entry != file) {
            continue;
        }

        if (entry.kind_ == OpenFileKind::None ||
            entry.reference_count_ == 0 ||
            entry.reference_count_ == SIZE_MAX) {
            return false;
        }

        ++entry.reference_count_;
        return true;
    }

    return false;
}

void OpenFilePool::release(OpenFile* file) noexcept {
    if (file == nullptr) {
        PANIC_KERNEL("file is nullptr ,could not be release");
        return;
    }
    
    for (OpenFile& entry : files_) {
        if (&entry != file) {
            continue;
        }

        if (entry.kind_ == OpenFileKind::None || entry.reference_count_ == 0) {
            PANIC_KERNEL("match closed file");
            return;
        }

        --entry.reference_count_;

        if (entry.reference_count_ == 0) {
            entry.access_ = OpenFileAccess::ReadOnly;
            entry.kind_ = OpenFileKind::None;
            entry.file_ = nullptr;
            entry.disk_file_ = {};
            entry.offset_ = 0;
        }

        return;
    }

    PANIC_KERNEL("release: object does not belong to this pool");

}

size_t OpenFilePool::in_use() const noexcept {
    size_t using_files = 0;

    for (size_t i = 0; i < kCapacity; ++i) {
        if (files_[i].reference_count_ > 0) {
            using_files += 1;
        }
    }

    return using_files;
}

OpenFile* OpenFilePool::acquire_console(
    OpenFileAccess access
) noexcept {
    if ((access != OpenFileAccess::ReadOnly &&
        access != OpenFileAccess::WriteOnly &&
        access != OpenFileAccess::ReadWrite) ||
        !console::console_ready()) {
        return nullptr;
    }

    for (OpenFile& entry : files_) {
        if (entry.kind_ == OpenFileKind::None) {
            entry.file_ = nullptr;
            entry.reference_count_ = 1;
            entry.offset_ = 0;
            entry.kind_ = OpenFileKind::Console;
            entry.access_ = access;
            return &entry;
        }
    }

    return nullptr;
}

OpenFile* OpenFilePool::acquire_disk(
    const DiskFile& file, OpenFileAccess access
) noexcept {
    for (OpenFile& entry : files_) {
        if (entry.kind_ == OpenFileKind::None) {
            entry.access_ = access;
            entry.file_ = nullptr;
            entry.disk_file_ = file;
            entry.offset_ = 0;
            entry.reference_count_ = 1;
            entry.kind_ = OpenFileKind::Disk;
            return &entry;
        }
    }

    return nullptr;
}
}
