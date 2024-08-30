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

#include <thread>

#include <android-base/file.h>
#include <android-base/logging.h>
#include <android-base/stringprintf.h>
#include <android-base/strings.h>

using android::base::ReadFileToString;
using android::base::WriteStringToFile;

namespace android {
namespace vold {

int32_t readHexValue(const std::string& path) {
    std::string result;
    char* end;
    long result_long;

    if (!ReadFileToString(path, &result)) {
        PLOG(WARNING) << "Reading failed for " << path;
        return -1;
    }

    if (result.substr(0, 2) != "0x") {
        PLOG(WARNING) << "Hexa input should start with '0x' but " << result.c_str();
        return -1;
    }

    result_long = strtol(result.c_str() + 2, &end, 16);
    return static_cast<int32_t>(result_long);
}

int32_t GetWriteBoosterBufferSize() {
    std::string path = GetSysfsPath();
    if (path.empty()) {
        return -1;
    }

    /* wb_cur_buf: in unit of allocation_unit_size
     * allocation_unit_size: in unit of segments (typcially 2 MiB)
     * segment_size: in unit of 512 bytes
     */
    int32_t allocation_unit_size = readHexValue(path + "/geometry_descriptor/allocation_unit_size");
    int32_t segment_size = readHexValue(path + "/geometry_descriptor/segment_size");
    int32_t wb_cur_buf = readHexValue(path + "/attributes/wb_cur_buf");

    int64_t wb_cur_buf_mib = wb_cur_buf * (allocation_unit_size * segment_size / 2 / 1024);

    if (wb_cur_buf_mib > INT32_MAX) {
        return -1;
    }

    /* return in unit of MiB */
    return wb_cur_buf_mib;
}

/* return available buffere size in 10% unit */
int32_t GetWriteBoosterBufferAvailablePercent() {
    std::string path = GetSysfsPath();
    if (path.empty()) {
        return -1;
    }

    return readHexValue(path + "/attributes/wb_avail_buf");
}

bool FlushWriteBoosterBuffer() {
    std::string path = GetSysfsPath();
    if (path.empty()) {
        return false;
    }

    // manual_gc conducts two things. ufs-internal gc + wb flush
    // we had to use this to flush
    // when set to 1, the device internally flush wb buffer for
    // XX seconds.
    path = path + "/manual_gc";
    LOG(DEBUG) << "Trigger manual_gc (incl. WB Buffer Flush)" << path;
    if (!WriteStringToFile("1", path)) {
        PLOG(WARNING) << "Start manual_gc failed on " << path;
        return false;
    }
    return true;
}

/* return Lifetime estimate in 10% unit */
int32_t GetWriteBoosterLifeTimeEstimate() {
    std::string path = GetSysfsPath();
    if (path.empty()) {
        return -1;
    }

    return readHexValue(path + "/attributes/wb_life_time_est");
}

}  // namespace vold
}  // namespace android
