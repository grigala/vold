/*
 * Copyright (C) 2018 The Android Open Source Project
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

#include "GsiService.h"

#include <sys/stat.h>
#include <sys/types.h>

#include <string>
#include <vector>

#include <android-base/file.h>
#include <android-base/stringprintf.h>

namespace android {
namespace vold {

using namespace std::literals;

std::unique_ptr<GsiService> GsiService::sInstance;
std::mutex GsiService::sLock;

static constexpr char kGsiDataFolder[] = "/data/unencrypted/gsi";
static constexpr char kGsiMetadataFolder[] = "/metadata/vold/gsi";
static constexpr char kGsiBootAttemptsFile[] = "/metadata/vold/gsi/boot_attempts";
static constexpr char kGsiBootableFile[] = "/metadata/vold/gsi/bootable";
static constexpr char kGsiBootSuccessFile[] = "/metadata/vold/gsi/boot_success";
static constexpr char kGsiLpMetadataFile[] = "/metadata/vold/gsi/lp_metadata";

GsiService* GsiService::Instance() {
    if (!sInstance) {
        sInstance = std::make_unique<GsiService>();
    }
    return sInstance.get();
}

bool GsiService::BeginInstall(int64_t image_size) {
    // :TODO: determine free space
    // :TODO: determine fragmentation
    // :TODO: Create userdata image, get userdata block size.
    if (image_size < 0) {
        last_error_ = "image size " + std::to_string(image_size) + " is negative";
        return false;
    }
    if (image_size % userdata_block_size_ != 0) {
        last_error_ = "image size " + std::to_string(image_size) + " must be aligned to " +
                      std::to_string(userdata_block_size_) + " bytes";
        return false;
    }
    image_size_ = image_size;
    image_bytes_left_ = image_size;

    if (!EnsureFolderExists(kGsiDataFolder) || !EnsureFolderExists(kGsiMetadataFolder)) {
        return false;
    }

    installing_ = true;
    return true;
}

bool GsiService::CommitImageChunk(const android::base::unique_fd& stream, int64_t bytes) {
    if (!installing_) {
        last_error_ = "no gsi installation in progress";
        return false;
    }
    if (bytes < 0) {
        last_error_ = "chunk size " + std::to_string(bytes) + " is negative";
        return false;
    }
    if (bytes % userdata_block_size_ != 0) {
        last_error_ = "chunk size " + std::to_string(bytes) + " must be aligned to " +
                      std::to_string(userdata_block_size_) + " bytes";
        return false;
    }
    if (static_cast<uint64_t>(bytes) > image_bytes_left_) {
        // We cannot write past the end of the image file (libfiewriter will prevent this too).
        last_error_ = "chunk size " + std::to_string(bytes) + " exceeds remaining image size " +
                      std::to_string(image_bytes_left_) + " bytes";
        return false;
    }

    std::string buffer(userdata_block_size_, '\0');
    uint64_t stream_bytes_left = bytes;
    while (stream_bytes_left) {
        if (!android::base::ReadFully(stream, buffer.data(), buffer.size())) {
            last_error_ = "read: "s + strerror(errno);
            return false;
        }
        // :TODO: write to libfiewriter
        stream_bytes_left -= buffer.size();
        image_bytes_left_ -= buffer.size();
    }
    return true;
}

bool GsiService::SetGsiBootable() {
    if (!installing_) {
        last_error_ = "no gsi installation in progress";
        return false;
    }
    if (image_bytes_left_) {
        // We cannot boot if the image is incomplete.
        last_error_ = "image incomplete; expected " + std::to_string(image_size_) +
                      " bytes, waiting for " + std::to_string(image_bytes_left_) + " bytes";
        return false;
    }

    if (!CreateBootAttemptsFile() || !CreateBootableFile()) {
        return false;
    }
    // :TODO: export kGsiLpMetadataFile

    installing_ = false;
    return true;
}

bool GsiService::RemoveGsiInstall() {
    const std::vector<std::string> files{
        kGsiDataFolder + "/system_gsi.img"s,
        kGsiDataFolder + "/userdata_gsi.img"s,
        kGsiBootAttemptsFile,
        kGsiBootableFile,
        kGsiLpMetadataFile,
        kGsiBootSuccessFile,
    };
    bool ok = true;
    for (const auto& file : files) {
        ok &= android::base::RemoveFileIfExists(file, &last_error_);
    }
    installing_ = false;
    return ok;
}

bool GsiService::CreateBootAttemptsFile() {
    android::base::unique_fd fd(
        open(kGsiBootAttemptsFile, O_WRONLY | O_CLOEXEC | O_NOFOLLOW | O_CREAT | O_TRUNC, 0755));
    if (fd < 0) {
        last_error_ = "open: "s + strerror(errno) + ": " + kGsiBootAttemptsFile;
        return false;
    }

    std::string contents = "0";
    if (!android::base::WriteFully(fd, contents.c_str(), contents.size())) {
        last_error_ = "write: "s + strerror(errno) + ": " + kGsiBootAttemptsFile;
        return false;
    }
    return true;
}

bool GsiService::CreateBootableFile() {
    android::base::unique_fd fd(
        open(kGsiBootableFile, O_WRONLY | O_CLOEXEC | O_NOFOLLOW | O_CREAT, 0755));
    if (fd < 0) {
        last_error_ = "open: "s + strerror(errno) + ": " + kGsiBootableFile;
        return false;
    }
    return true;
}

bool GsiService::EnsureFolderExists(const std::string& path) {
    if (!mkdir(path.c_str(), 0755) || errno == EEXIST) {
        return true;
    }
    last_error_ = "mkdir: "s + strerror(errno) + ": " + path;
    return false;
}

}  // namespace vold
}  // namespace android
