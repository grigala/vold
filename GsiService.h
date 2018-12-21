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

    bool BeginInstall(int64_t image_size);
    bool CommitImageChunk(const android::base::unique_fd& stream, int64_t bytes);
    bool SetGsiBootable();
    bool RemoveGsiInstall();

    std::string last_error() const { return last_error_; }

  private:
    bool StartInstall();
    bool EnsureFolderExists(const std::string& path);
    bool CreateBootAttemptsFile();
    bool CreateBootableFile();
    bool CreateMetadataFile();
    bool AddPartitionForFiemap(android::fs_mgr::MetadataBuilder* builder,
                               android::fs_mgr::Partition* partition,
                               android::fiemap_writer::FiemapWriter* writer);

    static std::unique_ptr<GsiService> sInstance;
    static std::mutex sLock;

    // Most recent error reported.
    std::string last_error_;
    // Block size required, determined by libfiewriter.
    //  :TODO: change this to 0 once we can get it from libfiewriter.
    uint32_t userdata_block_size_ = 4096;
    // Total size of the GSI image.
    uint64_t image_size_;
    // Remaining data we're waiting to receive for the GSI image.
    uint64_t image_bytes_written_;
    // True if installing, false otherwise.
    bool installing_ = false;

    using FiemapWriter = android::fiemap_writer::FiemapWriter;
    std::unique_ptr<FiemapWriter> userdata_image_;
    std::unique_ptr<FiemapWriter> system_image_;
};

}  // namespace vold
}  // namespace android
