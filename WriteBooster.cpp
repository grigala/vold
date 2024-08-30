/*
 * Copyright (C) 2015 The Android Open Source Project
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
#include "model/PrivateVolume.h"

#include <thread>
#include <utility>

#include <aidl/android/hardware/health/storage/BnGarbageCollectCallback.h>
#include <aidl/android/hardware/health/storage/IStorage.h>
#include <android-base/chrono_utils.h>
#include <android-base/file.h>
#include <android-base/logging.h>
#include <android-base/stringprintf.h>
#include <android-base/strings.h>
#include <android/binder_manager.h>
#include <android/hardware/health/storage/1.0/IStorage.h>
#include <fs_mgr.h>
#include <private/android_filesystem_config.h>
#include <wakelock/wakelock.h>

#include <dirent.h>
#include <fcntl.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>

using android::base::Basename;
using android::base::ReadFileToString;
using android::base::Realpath;
using android::base::StringPrintf;
using android::base::Timer;
using android::base::WriteStringToFile;
using android::hardware::Return;
using android::hardware::Void;
using AStorage = aidl::android::hardware::health::storage::IStorage;
using ABnGarbageCollectCallback =
        aidl::android::hardware::health::storage::BnGarbageCollectCallback;
using AResult = aidl::android::hardware::health::storage::Result;
using HStorage = android::hardware::health::storage::V1_0::IStorage;
using HGarbageCollectCallback = android::hardware::health::storage::V1_0::IGarbageCollectCallback;
using HResult = android::hardware::health::storage::V1_0::Result;
using std::string_literals::operator""s;

namespace android {
namespace vold {

int readHexValue(const std::string& path) {
    std::string result;

    if (!ReadFileToString(path, &result)) {
        PLOG(WARNING) << "Reading failed for " << path;
        return -1;
    }
    return std::stoi(result, 0, 16);
}

int32_t GetWriteBoosterBufferSize() {
    std::string path = GetDevSysfsPath();
    if (path.empty()) {
        return -1;
    }

    /* wb_cur_buf: in unit of allocation_unit_size
     * allocation_unit_size: in unit of segments
     * segment_size: in unit of 512 bytes
     */
    int32_t allocation_unit_size = readHexValue(path + "/geometry_descriptor/allocation_unit_size");
    int32_t segment_size = readHexValue(path + "/geometry_descriptor/segment_size");
    int32_t wb_cur_buf = readHexValue(path + "/attributes/wb_cur_buf");

    /* return in unit of MiB */
    return wb_cur_buf * (allocation_unit_size * segment_size * 512 / 1024 / 1024);
}

int32_t GetWriteBoosterBufferAvailablePercent() {
    std::string path = GetDevSysfsPath();
    if (path.empty()) {
        return -1;
    }

    return readHexValue(path + "/attributes/wb_avail_buf");
}

int32_t FlushWriteBoosterBuffer() {
    std::string path = GetDevSysfsPath();
    if (path.empty()) {
        return -1;
    }

    // manual_gc conducts two things. ufs-internal gc + wb flush
    // we had to use this to flush
    // when set to 1, the device internally flush wb buffer for
    // XX seconds.
    path = path + "/manual_gc";
    LOG(DEBUG) << "Trigger manual_gc (incl. WB Buffer Flush)" << path;
    if (!WriteStringToFile("1", path)) {
        PLOG(WARNING) << "Start manual_gc failed on " << path;
        return -1;
    }
    return 0;
}

int32_t GetWriteBoosterLifeTimeEstimate() {
    std::string path = GetDevSysfsPath();
    if (path.empty()) {
        return -1;
    }

    return readHexValue(path + "/attributes/wb_life_time_est");
}

}  // namespace vold
}  // namespace android
