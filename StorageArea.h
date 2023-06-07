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

#pragma once

#include <unistd.h>
#include <string>

#include <cutils/multiuser.h>

// Represents the location of a "storage area" that belongs to a particular app.  A "storage area"
// is a transparently encrypted directory protected by a randomly generated key
// stored in the user's CE storage, which is protected by a package-provided `byte[]` secret.
class StorageArea {
  public:
    StorageArea(uid_t uid, const std::string& pkg_name, const std::string& area_name);

    uid_t uid() const { return uid_; }
    int32_t user_id() const { return multiuser_get_user_id(uid_); }
    const std::string& dir_path() const { return dir_path_; }
    const std::string& key_path() const { return key_path_; }
    const std::string& pkg_name() const { return pkg_name_; }
    const std::string& area_name() const { return area_name_; }

  private:
    uid_t uid_;
    std::string pkg_name_;
    std::string area_name_;
    std::string dir_path_;
    std::string key_path_;
};
