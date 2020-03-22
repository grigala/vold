/*
 * Copyright (C) 2020 The Android Open Source Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/fiemap.h>
#include <linux/fs.h>
#include <mntent.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <fstab/fstab.h>

#include <android-base/file.h>
#include <android-base/logging.h>
#include <android-base/unique_fd.h>

#include "FileDeviceUtils.h"

#ifndef F2FS_IOCTL_MAGIC
#define F2FS_IOCTL_MAGIC 0xf5
#endif
#ifndef F2FS_IOC_SET_PIN_FILE
#define F2FS_IOC_SET_PIN_FILE _IOW(F2FS_IOCTL_MAGIC, 13, __u32)
#endif

#ifndef FS_IOC_GET_ENCRYPTION_NONCE
#define FS_IOC_GET_ENCRYPTION_NONCE _IOR('f', 27, __u8[16])
#endif

// Assumed size of filesystem blocks, in bytes
constexpr int kFilesystemBlockSize = 4096;

constexpr uint32_t kMaxExtents = 256;

// Helper class to pin / unpin a file on f2fs, to prevent f2fs from moving the
// file's blocks while the test is accessing them via the underlying device.
//
// This can be used without checking the filesystem type, since on other
// filesystem types F2FS_IOC_SET_PIN_FILE will just fail and do nothing.
class ScopedF2fsFilePinning {
  public:
    explicit ScopedF2fsFilePinning(int fd) : fd_(fd) {
        __u32 set = 1;
        ioctl(fd_, F2FS_IOC_SET_PIN_FILE, &set);
    }

    ~ScopedF2fsFilePinning() {
        __u32 set = 0;
        ioctl(fd_, F2FS_IOC_SET_PIN_FILE, &set);
    }

  private:
    int fd_;
};

static bool FindRawPartition(const std::string& filename, std::string* raw_partition) {
    android::fs_mgr::Fstab fstab;
    if (!android::fs_mgr::ReadDefaultFstab(&fstab)) {
        LOG(ERROR) << "Failed to read default fstab";
        return false;
    }

    size_t best_length = 0;
    for (auto& entry : fstab) {
        auto l = entry.mount_point.length();
        if (l > best_length && l < filename.length() && filename[l] == '/' &&
            filename.compare(0, l, entry.mount_point) == 0) {
            *raw_partition = entry.blk_device;
            best_length = l;
        }
    }

    if (best_length == 0) {
        LOG(ERROR) << "No mountpoint entry for " << filename;
        return false;
    }
    LOG(INFO) << "Raw partition is " << *raw_partition;
    return true;
}

static bool CopyRawDataOfFile(const std::string& blk_device, const std::string& infile,
                              const std::string& outfile, uint32_t max_extents) {
    android::base::unique_fd fd(TEMP_FAILURE_RETRY(open(infile.c_str(), O_RDONLY | O_CLOEXEC, 0)));
    if (fd < 0) {
        PLOG(ERROR) << "Failed to open infile " << infile;
        return false;
    }
    android::base::unique_fd writefd(
            TEMP_FAILURE_RETRY(open(outfile.c_str(), O_CREAT | O_WRONLY | O_CLOEXEC, 0)));
    if (fd < 0) {
        PLOG(ERROR) << "Failed to open outfile " << outfile;
        return false;
    }

    android::base::unique_fd blk_fd(open(blk_device.c_str(), O_RDONLY | O_DIRECT | O_CLOEXEC));
    if (blk_fd < 0) {
        PLOG(ERROR) << "Failed to open raw block device " << blk_device;
        return false;
    }

    // It's not entirely clear how F2FS_IOC_SET_PIN_FILE interacts with dirty
    // data, so do an extra sync here and don't just rely on FIEMAP_FLAG_SYNC.
    if (fsync(fd) != 0) {
        PLOG(ERROR) << "Failed to sync file";
        return false;
    }

    ScopedF2fsFilePinning pinned_file(fd);  // no-op on non-f2fs

    // Query the file's extents.
    size_t allocsize = offsetof(struct fiemap, fm_extents[max_extents]);
    std::unique_ptr<struct fiemap> map(new (::operator new(allocsize)) struct fiemap);
    memset(map.get(), 0, allocsize);
    map->fm_start = 0;
    map->fm_length = UINT64_MAX;
    map->fm_flags = FIEMAP_FLAG_SYNC;
    map->fm_extent_count = max_extents;
    map->fm_mapped_extents = 0;
    if (ioctl(fd, FS_IOC_FIEMAP, map.get()) != 0) {
        PLOG(ERROR) << "Failed to get extents of file";
        return false;
    }

    for (uint32_t i = 0; i < map->fm_mapped_extents; i++) {
        const struct fiemap_extent& extent = map->fm_extents[i];

        LOG(INFO) << "Extent " << i + 1 << " of " << map->fm_mapped_extents << " is logical offset "
                  << extent.fe_logical << ", physical offset " << extent.fe_physical << ", length "
                  << extent.fe_length << ", flags 0x" << std::hex << extent.fe_flags << std::dec;
        // Make sure the flags indicate that fe_physical is actually valid.
        if (extent.fe_flags & (FIEMAP_EXTENT_UNKNOWN | FIEMAP_EXTENT_UNWRITTEN)) {
            LOG(ERROR) << "Unsupported extent flags: 0x" << std::hex << extent.fe_flags << std::dec;
            return false;
        }
        // Read the raw data, using direct I/O to avoid getting any stale cached data.
        // Direct I/O requires using a block size aligned buffer.

        std::unique_ptr<void, void (*)(void*)> buf_mem(
                aligned_alloc(kFilesystemBlockSize, extent.fe_length), free);
        if (buf_mem == nullptr) {
            LOG(ERROR) << "Out of memory";
            return false;
        }

        if (pread(blk_fd, buf_mem.get(), extent.fe_length, extent.fe_physical) !=
            static_cast<ssize_t>(extent.fe_length)) {
            PLOG(ERROR) << "Error reading raw data from block device";
            return false;
        }
        if (write(writefd, buf_mem.get(), extent.fe_length) !=
            static_cast<ssize_t>(extent.fe_length)) {
            PLOG(ERROR) << "Error writing raw data to " << outfile;
            return false;
        }
    }
    return true;
}

int main(int argc, const char* argv[]) {
    android::base::InitLogging(const_cast<char**>(argv), android::base::StderrLogger);
    std::string raw_partition;
    if (!FindRawPartition(argv[1], &raw_partition)) {
        return -1;
    }
    if (!CopyRawDataOfFile(raw_partition, argv[1], argv[2], kMaxExtents)) {
        return -1;
    }
    return 0;
}
