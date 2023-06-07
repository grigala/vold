/*
 * Copyright (C) 2023 The Android Open Source Project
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

#include "StorageArea.h"
#include "Utils.h"
#include "VoldUtil.h"

#include <android-base/stringprintf.h>

using android::base::StringPrintf;

StorageArea::StorageArea(uid_t uid, const std::string& pkg_name, const std::string& area_name)
    : uid_(uid), pkg_name_(pkg_name), area_name_(area_name) {
    userid_t user_id = multiuser_get_user_id(uid);
    dir_path_ = StringPrintf("%s/storage_area/%u/%s/%s", DATA_MNT_POINT, user_id, pkg_name.c_str(),
                             area_name.c_str());
    key_path_ = StringPrintf("%s/vold/storage_area_keys/%s/%s.key",
                             android::vold::BuildDataMiscCePath("", user_id).c_str(),
                             pkg_name.c_str(), area_name.c_str());
}
