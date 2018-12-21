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
#pragma once

#include <memory>
#include <mutex>

#include <android-base/unique_fd.h>
#include <libfiemap_writer/fiemap_writer.h>
#include <liblp/builder.h>

namespace android {
namespace vold {

class GsiService {
  public:
    static GsiService* Instance();
    static std::mutex& Lock() { return sLock; }

    bool BeginInstall(int64_t gsi_size, int64_t userdata_size);
    bool CommitGsiChunk(const android::base::unique_fd& stream, int64_t bytes);
    bool SetGsiBootable();
    bool RemoveGsiInstall();

    std::string last_error() const { return last_error_; }

  private:
    bool StartInstall(int64_t image_size);
    bool EnsureFolderExists(const std::string& path);
    bool BuildMetadata();
    bool CreateBootAttemptsFile();
    bool CreateBootableFile();
    bool CreateMetadataFile();
    bool FormatUserdata();
    bool AddPartitionFiemap(android::fs_mgr::MetadataBuilder* builder,
                            android::fs_mgr::Partition* partition,
                            android::fiemap_writer::FiemapWriter* writer);

    static std::unique_ptr<GsiService> sInstance;
    static std::mutex sLock;

    // Most recent error reported.
    std::string last_error_;
    uint64_t block_size_;
    // Total size of the GSI image.
    uint64_t image_size_;
    // Remaining data we're waiting to receive for the GSI image.
    uint64_t image_bytes_written_;
    // True if installing, false otherwise.
    bool installing_ = false;

    fiemap_writer::FiemapUniquePtr userdata_image_;
    fiemap_writer::FiemapUniquePtr system_image_;
    android::fs_mgr::LpMetadata metadata_;
};

}  // namespace vold
}  // namespace android
