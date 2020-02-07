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

#include "VolumeEncryption.h"

#include <string>

#include <android-base/logging.h>
#include <android-base/properties.h>

#include "KeyBuffer.h"
#include "KeyUtil.h"
#include "MetadataCrypt.h"
#include "cryptfs.h"

namespace android {
namespace vold {

static bool lookup_use_legacy_method() {
    constexpr uint64_t pre_gki_level = 29;
    auto first_api_level =
            android::base::GetUintProperty<uint64_t>("ro.product.first_api_level", 0);
    auto method = android::base::GetProperty(
            "ro.crypto.volume.metadata.method",
            first_api_level > pre_gki_level ? "dm-default-key" : "dm-crypt");
    if (method == "dm-default-key") {
        return false;
    } else if (method == "dm-crypt") {
        return true;
    } else {
        LOG(ERROR) << "Unknown volume encryption method: " << method << ", using dm-default-key";
        return false;
    }
}

static bool use_legacy_method() {
    static bool use_legacy = lookup_use_legacy_method();
    return use_legacy;
}

bool generate_volume_key(android::vold::KeyBuffer* key) {
    return randomKey(key,
                     use_legacy_method() ? cryptfs_get_keysize() : defaultkey_volume_keysize());
}

bool setup_ext_volume(const std::string& label, const std::string& blk_device,
                      const android::vold::KeyBuffer& key, std::string* out_crypto_blkdev) {
    if (use_legacy_method()) {
        return cryptfs_setup_ext_volume(label.c_str(), blk_device.c_str(), key,
                                        out_crypto_blkdev) == 0;
    } else {
        return defaultkey_setup_ext_volume(label, blk_device, key, out_crypto_blkdev);
    }
}

}  // namespace vold
}  // namespace android
