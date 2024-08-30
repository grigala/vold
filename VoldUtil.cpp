/*
 * Copyright (C) 2013 The Android Open Source Project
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

#include "VoldUtil.h"
#include "Utils.h"

#include <libdm/dm.h>

#include <android-base/file.h>
#include <android-base/logging.h>
#include <android-base/stringprintf.h>
#include <android-base/strings.h>

using android::base::Basename;
using android::base::Realpath;
using namespace android::dm;

android::fs_mgr::Fstab fstab_default;

// get sysfs directory for the host controller containing userdata
std::string GetDataMntSysfsPath() {
    auto entry = android::fs_mgr::GetEntryForMountPoint(&fstab_default, DATA_MNT_POINT);
    if (entry == nullptr) {
        LOG(ERROR) << "No mount point entry for " << DATA_MNT_POINT;
        return "";
    }

    // Handle symlinks.
    std::string real_path;
    if (!Realpath(entry->blk_device, &real_path)) {
        real_path = entry->blk_device;
    }

    // Handle logical volumes.
    auto& dm = android::dm::DeviceMapper::Instance();
    for (;;) {
        auto parent = dm.GetParentBlockDeviceByPath(real_path);
        if (!parent.has_value()) break;
        real_path = *parent;
    }

    // Now we should have the "real" block device.
    std::string name = Basename(real_path);

    std::string path = "/sys/class/block/" + name;

    // Userdata could be on entire disk (e.g., sda) or a partition (e.g., sda34).
    // For a partition, "device" is in the parent.
    LOG(WARNING) << "Path: " << path;
    if (android::vold::pathExists(path + "/../device")) {
        path += "/../device/../../..";
    } else if (android::vold::pathExists(path + "/device")) {
        path += "/device/../../..";
    } else {
        LOG(WARNING) << "Failed to get sysfs_path for user data partition";
        path = "";
    }

    return path;
}
