/*
 * Copyright (C) 2024 The Android Open Source Project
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

#include "WriteBooster.h"
#include "Utils.h"
#include "VoldUtil.h"

#include <android-base/file.h>
#include <android-base/logging.h>
#include <android-base/parseint.h>
#include <android-base/result.h>
#include <android-base/strings.h>

#include <sys/ioctl.h>
#include <sys/types.h>
#include <sys/xattr.h>

using android::base::ReadFileToString;
using android::base::WriteStringToFile;

namespace android {
namespace vold {

template <typename T>
static android::base::Result<T> readHexValue(const std::string_view path) {
    std::string sysfs_path = GetUfsHostControllerSysfsPath();
    if (sysfs_path.empty()) {
        return android::base::Error();
    }

    std::string fullpath = sysfs_path + "/" + std::string(path);
    std::string s;

    if (!ReadFileToString(fullpath, &s)) {
        PLOG(WARNING) << "Reading failed for " << fullpath;
        return android::base::Error();
    }

    s = android::base::Trim(s);
    T out;
    if (!android::base::ParseUint(s, &out)) {
        PLOG(WARNING) << "Parsing of " << fullpath << " failed. Content: " << s;
        return android::base::Error();
    }

    return out;
}

int32_t GetWriteBoosterBufferSize() {
    /* wb_cur_buf: in unit of allocation_unit_size (field width is 4 bytes)
     * allocation_unit_size: in unit of segments (field width is 1 bytes)
     * segment_size: in unit of 512 bytes (field width is 4 bytes)
     * raw_device_capacity: in unit of 512 bytes (field width is 8 bytes)
     */
    auto allocation_unit_size = readHexValue<uint8_t>("geometry_descriptor/allocation_unit_size");
    if (!allocation_unit_size.ok()) {
        return -1;
    }

    auto segment_size = readHexValue<uint32_t>("geometry_descriptor/segment_size");
    if (!segment_size.ok()) {
        return -1;
    }

    auto wb_cur_buf = readHexValue<uint32_t>("attributes/wb_cur_buf");
    if (!wb_cur_buf.ok()) {
        return -1;
    }

    auto raw_device_capacity = readHexValue<uint64_t>("geometry_descriptor/raw_device_capacity");
    if (!raw_device_capacity.ok()) {
        return -1;
    }

    if (allocation_unit_size.value() == 0) {
        LOG(DEBUG) << "Zero allocation_unit_size is invalid.";
        return -1;
    }

    if (segment_size.value() == 0) {
        LOG(DEBUG) << "Zero segment_size is invalid.";
        return -1;
    }

    uint64_t wb_cur_buf_allocation_units =
            static_cast<uint64_t>(wb_cur_buf.value()) * segment_size.value();

    if (wb_cur_buf_allocation_units >
        (raw_device_capacity.value() / allocation_unit_size.value())) {
        LOG(DEBUG) << "invalid wb_cur_buff > raw_device_capacity ";
        return -1;
    }

    /* The allocation_unit_size is represented in the number of sectors.
     * Since the sector size is 512 bytes, the allocation_unit_size in MiB can be calculated as
     * follows: allocation_unit_size in MiB = (allocation_unit_size * 512) / 1024 / 1024 =
     * allocation_unit_size / 2048
     */
    uint64_t wb_cur_buf_mib = wb_cur_buf_allocation_units * allocation_unit_size.value() / 2048ULL;

    if (wb_cur_buf_mib > INT32_MAX) {
        LOG(DEBUG) << "wb_cur_buff overflow";
        return -1;
    }

    /* return in unit of MiB */
    return static_cast<int32_t>(wb_cur_buf_mib);
}

/*
 * Returns the WriteBooster buffer's remaining capacity as a percentage (0-100).
 */
int32_t GetWriteBoosterBufferAvailablePercent() {
    /*
     * wb_avail_buf is in unit of 10% granularity.
     * 00h: 0% buffer remains.
     * 01h~09h: 10%~90% buffer remains
     * 0Ah: 100% buffer remains
     * Others : Reserved
     */
    auto out = readHexValue<uint8_t>("attributes/wb_avail_buf");
    if (!out.ok()) {
        return -1;
    }

    if (out.value() > 10) {
        PLOG(WARNING) << "Invalid wb_avail_buf (" << out.value() << ")";
        return -1;
    }

    return static_cast<int32_t>(out.value() * 10);
}

bool SetWriteBoosterBufferFlush(bool enable) {
    std::string path = GetUfsHostControllerSysfsPath();
    if (path.empty()) {
        return false;
    }

    path += "/enable_wb_buf_flush";

    std::string s = enable ? "1" : "0";

    LOG(DEBUG) << "Toggle WriteBoosterBufferFlush to " << s;
    if (!WriteStringToFile(s, std::string(path))) {
        PLOG(WARNING) << "Failed to set WriteBoosterBufferFlush to " << s << " on " << path;
        return false;
    }
    return true;
}

bool SetWriteBoosterBufferOn(bool enable) {
    std::string path = GetUfsHostControllerSysfsPath();
    if (path.empty()) {
        return false;
    }

    path += "/wb_on";

    std::string s = enable ? "1" : "0";

    LOG(DEBUG) << "Toggle WriteBoosterBufferOn to " << s;
    if (!WriteStringToFile(s, std::string(path))) {
        PLOG(WARNING) << "Failed to set WriteBoosterBufferOn to " << s << " on " << path;
        return false;
    }
    return true;
}

/**
 * Returns WriteBooster buffer lifetime as a percentage (0-100).
 *
 */
int32_t GetWriteBoosterLifeTimeEstimate() {
    /*
     * wb_life_time_est returns as follows:
     * 00h: Information not available (WriteBooster Buffer is disabled)
     * 01h: 0% - 10% WriteBooster Buffer life time used
     * 02h-09h: 10% - 90% WriteBooster Buffer life time used
     * 0Ah: 90% - 100% WriteBooster Buffer life time used
     * 0Bh: Exceeded its maximum estimated WriteBooster Buffer life time
     *      (write commands are processed as if WriteBooster feature was
     *       disabled)
     * Others: Reserved
     */
    auto out = readHexValue<uint8_t>("attributes/wb_life_time_est");
    if (!out.ok()) {
        return -1;
    }

    if (out.value() == 0) {
        PLOG(WARNING) << "WriteBooster is disabled.";
        return -1;
    }

    if (out.value() > 11) {
        PLOG(WARNING) << "Invalid wb_life_time_est (" << out.value() << ")";
        return -1;
    }

    return static_cast<int32_t>(10 * (out.value() - 1));
}

#ifndef F2FS_IOCTL_MAGIC
#define F2FS_IOCTL_MAGIC 0xF5
#endif

#ifndef F2FS_SYSTEM_ADVISE_NAME
#define F2FS_SYSTEM_ADVISE_NAME "system.advise"
#define FADVISE_HOT_BIT 0x20
#endif

#ifndef F2FS_IOC_IO_PRIO
#define F2FS_IOC_IO_PRIO _IOW(F2FS_IOCTL_MAGIC, 27, uint32_t)
#define F2FS_IOPRIO_WRITE 1
#endif

/**
 * Enables a WriteBooster for a given file path on an F2FS filesystem.
 *
 * This method aims to enhance write performance for a specific file by providing
 * two hints to the F2FS filesystem: I/O priority and data temperature.
 *
 * 1. **I/O Priority (via ioctl `F2FS_IOC_IO_PRIO`):**
 * The `ioctl` call with `F2FS_IOC_IO_PRIO` and the `F2FS_IOPRIO_WRITE` flag
 * instructs the F2FS filesystem to assign a higher priority to write operations
 * performed through this specific file descriptor.
 *
 * 2. **Data Hotness (via xattr `F2FS_SYSTEM_ADVISE_NAME` with `FADVISE_HOT_BIT`):**
 * Setting the `FADVISE_HOT_BIT` within the `F2FS_SYSTEM_ADVISE_NAME` extended
 * attribute persistently marks the file as "hot." Marking a file as "hot" suggests to
 * F2FS that its data is frequently accessed or performance-critical. In response, F2FS
 * choose to allocate blocks for this file in specific "hot" log segments.
 * These segments might be subject to have garbage collection policies
 * tailored for frequently modified data, contributing to better performance
 * and potentially reduced write amplification.
 *
 * **Interaction with Storage Device and WriteBooster:**
 * The combination of these F2FS hints can lead to F2FS passing corresponding
 * information (e.g., `REQ_META | REQ_PRIO` flags) to the underlying storage device
 * driver. This, in turn, may prompt to enable WriteBooster features
 * for the I/O operations.
 *
 * For UFS devices up to version 4.0, per-command WriteBooster was a vendor-specific feature.
 * For instance, a specific `group_id` field (e.g., set to `0x11`) in a command might indicate
 * that the write I/O should utilize WriteBooster.
 *
 * Since UFS 4.1, while vendor-specific methods may still exist, a standardized
 * mechanism, called Pinned WriteBooster, can be leveraged to utlize per-command WriteBooster.
 *
 * @param path The filesystem path to the file for which to enable WriteBooster.
 * @return `true` if both the I/O priority and the extended attribute were successfully set,
 *         `false` otherwise.
 */
bool EnableWriteBooster(const std::string& path) {
    int ret = -1;
    android::base::unique_fd fd(TEMP_FAILURE_RETRY(open(path.c_str(), O_RDONLY | O_CLOEXEC)));
    LOG(DEBUG) << "Path: " << path;
    if (fd == -1) {
        PLOG(ERROR) << "Failed to open " << path << " to enable WriteBooster.";
        return false;
    }

    unsigned int flags = F2FS_IOPRIO_WRITE;
    ret = ioctl(fd, F2FS_IOC_IO_PRIO, &flags);
    if (ret == -1) {
        PLOG(ERROR) << "Failed to set IO priority for " << path << " to enable WriteBooster.";
        return false;
    }

    unsigned char xattr_value = FADVISE_HOT_BIT;
    ret = fsetxattr(fd, F2FS_SYSTEM_ADVISE_NAME, &xattr_value, sizeof(xattr_value), 0);
    if (ret == -1) {
        PLOG(ERROR) << "Failed to set xattr for " << path << " to enable WriteBooster.";
        return false;
    }

    return true;
}

}  // namespace vold
}  // namespace android
