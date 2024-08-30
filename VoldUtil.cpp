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
static std::string ufshc_sysfs_path = "";

// get sysfs directory for the ufs host controller containing userdata
// returns an empty string on failures.
std::string GetUfsHostControllerSysfsPath() {
    // try to initialize the ufshc_sysfs_path only if it is empty.
    static std::once_flag once;
    std::call_once(once, []() {
        android::fs_mgr::FstabEntry* entry =
                android::fs_mgr::GetEntryForMountPoint(&fstab_default, DATA_MNT_POINT);
        if (entry == nullptr) {
            LOG(ERROR) << "No mount point entry for " << DATA_MNT_POINT;
            return;
        }

        // Handle symlinks.
        std::string real_path;
        if (!Realpath(entry->blk_device, &real_path)) {
            real_path = entry->blk_device;
        }

        // Handle logical volumes.
        android::dm::DeviceMapper& dm = android::dm::DeviceMapper::Instance();
        for (;;) {
            std::optional<std::string> parent = dm.GetParentBlockDeviceByPath(real_path);
            if (!parent.has_value()) break;
            real_path = *parent;
        }

        std::string path = "/sys/class/block/" + Basename(real_path);

        // Walk up the directory tree from the SCSI device's directory (e.g, /sys/class/block/sda34)
        // to reach the UFS host controller's directory (e.g., /sys/devices/platform/00000000.ufs).
        // Userdata could be on entire disk (e.g., sda) or a partition (e.g., sda34).
        // For a partition, "device" is in the parent.
        if (android::vold::pathExists(path + "/../device")) {
            path += "/../device/../../..";
        } else if (android::vold::pathExists(path + "/device")) {
            path += "/device/../../..";
        } else {
            LOG(WARNING) << "Failed to get sysfs_path for user data partition";
            path = "";
        }

        // Verify the block device is UFS by checking for the presence of "uic_link_state",
        // which is UFS interconnect layer link state.
        // If not UFS, return an empty path.
        if (!path.empty() && !android::vold::pathExists(path + "/uic_link_state")) {
            LOG(ERROR) << "The block device (" << Basename(real_path) << ") of " << DATA_MNT_POINT
                       << " is not UFS.";
            path = "";
        }

        ufshc_sysfs_path = path;
    });

    return ufshc_sysfs_path;
}
