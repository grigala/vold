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
#include "FileDeviceUtils.h"
#include "Utils.h"
#include "VoldUtil.h"
#include "VolumeManager.h"

#include <errno.h>
#include <thread>

#include <android-base/file.h>
#include <android-base/logging.h>
#include <android-base/parseint.h>
#include <android-base/stringprintf.h>
#include <android-base/strings.h>

using android::base::ReadFileToString;
using android::base::WriteStringToFile;

namespace android {
namespace vold {

// Read sysfs entry of the bootdevice.
template <typename T>
static bool readHexValue(const std::string_view path, T* out) {
    static const std::string_view devsysfs = "/dev/sys/block/bootdevice/";
    std::string s;
    std::string fullpath = std::string(devsysfs) + std::string(path);

    if (!ReadFileToString(fullpath, &s)) {
        PLOG(WARNING) << "Reading failed for " << fullpath;
        return false;
    }

    s = android::base::Trim(s);
    bool ret = android::base::ParseUint(s, out);
    if (!ret) {
        PLOG(WARNING) << "Parsing failed for " << s;
    }

    return ret;
}

int32_t GetWriteBoosterBufferSize() {
    /* wb_cur_buf: in unit of allocation_unit_size (field width is 4 bytes)
     * allocation_unit_size: in unit of segments (field width is 1 bytes)
     * segment_size: in unit of 512 bytes (field width is 4 bytes)
     * raw_device_capacity: in unit of 512 bytes (field width is 8 bytes)
     */
    uint8_t allocation_unit_size;
    uint32_t segment_size, wb_cur_buf;
    uint64_t raw_device_capacity;

    if (!readHexValue("geometry_descriptor/allocation_unit_size", &allocation_unit_size)) {
        return -1;
    }

    if (!readHexValue("geometry_descriptor/segment_size", &segment_size)) {
        return -1;
    }

    if (!readHexValue("attributes/wb_cur_buf", &wb_cur_buf)) {
        return -1;
    }

    if (!readHexValue("geometry_descriptor/raw_device_capacity", &raw_device_capacity)) {
        return -1;
    }

    uint64_t wb_cur_buf_allocation_units = static_cast<uint64_t>(wb_cur_buf) * segment_size;

    if (wb_cur_buf_allocation_units > (raw_device_capacity / allocation_unit_size)) {
        LOG(DEBUG) << "invalid wb_cur_buff > raw_device_capacity ";
        return -1;
    }

    /* The allocation_unit_size is represented in the number of sectors.
     * Since the sector size is 512 bytes, the allocation_unit_size in MiB can be calculated as
     * follows: allocation_unit_size in MiB = (allocation_unit_size * 512) / 1024 / 1024 =
     * allocation_unit_size * 2 / 1024
     */
    uint64_t wb_cur_buf_mib = wb_cur_buf_allocation_units * allocation_unit_size / 2 / 1024;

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
    uint8_t out;
    /*
     * wb_avail_buf is in unit of 10% granularity.
     * 00h: 0% buffer remains.
     * 01h~09h: 10%~90% buffer remains
     * 0Ah: 100% buffer remains
     * Others : Reserved
     */
    if (!readHexValue("attributes/wb_avail_buf", &out)) {
        return -1;
    }

    if (out > 10) {
        PLOG(WARNING) << "Invalid wb_avail_buf (" << out << ")";
        return -1;
    }

    return static_cast<int32_t>(out * 10);
}

bool FlushWriteBoosterBuffer() {
    // manual_gc conducts two things. ufs-internal gc + wb flush
    // we had to use this to flush
    // when set to 1, the device internally flush wb buffer for
    // manual_gc_hold time, which is 2 seconds by default.
    static const std::string_view path = "/dev/sys/block/bootdevice/manual_gc";

    LOG(DEBUG) << "Trigger manual_gc (incl. WB Buffer Flush)";
    if (!WriteStringToFile("1", std::string(path))) {
        PLOG(WARNING) << "Start manual_gc failed on " << path;
        return false;
    }
    return true;
}

/**
 * Returns WriteBooster buffer lifetime as a percentage (0-100).
 *
 */
int32_t GetWriteBoosterLifeTimeEstimate() {
    uint8_t out;

    /*
     * wb_life_time_est returns as follows:
     * 00h: Information not available (WriteBooster Buffer is disabled)
     * 01h: 0% - 10% WriteBooster Buffer life time used
     * 02h: 10% - 20% WriteBooster Buffer life time used
     * 03h: 20% - 30% WriteBooster Buffer life time used
     * 04h: 30% - 40% WriteBooster Buffer life time used
     * 05h: 40% - 50% WriteBooster Buffer life time used
     * 06h: 50% - 60% WriteBooster Buffer life time used
     * 07h: 60% - 70% WriteBooster Buffer life time used
     * 08h: 70% - 80% WriteBooster Buffer life time used
     * 09h: 80% - 90% WriteBooster Buffer life time used
     * 0Ah: 90% - 100% WriteBooster Buffer life time used
     * 0Bh: Exceeded its maximum estimated WriteBooster Buffer life time
     *      (write commands are processed as if WriteBooster feature was
     *       disabled)
     * Others: Reserved
     */
    if (!readHexValue("attributes/wb_life_time_est", &out)) {
        return -1;
    }

    if (out == 0) {
        PLOG(WARNING) << "WriteBooster is disabled.";
        return -1;
    }

    if (out > 11) {
        PLOG(WARNING) << "Invalid wb_life_time_est (" << out << ")";
        return -1;
    }

    return static_cast<int32_t>(10 * (out - 1));
}

}  // namespace vold
}  // namespace android
