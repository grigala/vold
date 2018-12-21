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
#include <sys/statvfs.h>
#include <sys/types.h>
#include <unistd.h>

#include <string>
#include <vector>

#include <android-base/file.h>
#include <android-base/stringprintf.h>
#include <fs_mgr_dm_linear.h>
#include <libfiemap_writer/fiemap_writer.h>
#include <logwrap/logwrap.h>

namespace android {
namespace vold {

using namespace std::literals;
using namespace android::fs_mgr;
using FiemapWriter = android::fiemap_writer::FiemapWriter;

std::unique_ptr<GsiService> GsiService::sInstance;
std::mutex GsiService::sLock;

static constexpr char kGsiDataFolder[] = "/data/unencrypted/gsi";
static constexpr char kUserdataImage[] = "userdata_gsi.img";
static constexpr char kSystemImage[] = "system_gsi.img";

static constexpr char kGsiMetadataFolder[] = "/metadata/vold/gsi";
static constexpr char kGsiBootAttemptsFile[] = "/metadata/vold/gsi/boot_attempts";
static constexpr char kGsiBootableFile[] = "/metadata/vold/gsi/bootable";
static constexpr char kGsiBootSuccessFile[] = "/metadata/vold/gsi/boot_success";
static constexpr char kGsiLpMetadataFile[] = "/metadata/vold/gsi/lp_metadata";

// The default size of userdata.img for GSI.
// TODO: Don't hardcode this.
static constexpr const uint64_t kDefaultGsiUserdataSize = 8589934592;
// We are looking for /data to have atleast 40% free space
static constexpr const uint32_t kMinimumFreeSpaceThreshold = 40;
// We determine the fragmentation by making sure the files
// we create don't have more than 16 extents.
static constexpr const uint32_t kMaximumExtents = 512;

GsiService* GsiService::Instance() {
    if (!sInstance) {
        sInstance = std::make_unique<GsiService>();
    }
    return sInstance.get();
}

bool GsiService::BeginInstall(int64_t gsi_size, int64_t userdata_size) {
    if (gsi_size < 0) {
        last_error_ = "image size " + std::to_string(gsi_size) + " is negative";
        return false;
    }

    if (!EnsureFolderExists(kGsiDataFolder) || !EnsureFolderExists(kGsiMetadataFolder)) {
        return false;
    }

    struct statvfs sb;
    if (statvfs(kGsiDataFolder, &sb)) {
        last_error_ = "failed to read file system stats: "s + strerror(errno);
        return false;
    }

    // This is the same as android::vold::GetFreebytes() but we also
    // need the total file system size so we open code it here.
    uint64_t free_space = sb.f_bavail * sb.f_frsize;
    uint64_t fs_size = sb.f_blocks * sb.f_frsize;
    if (free_space <= (gsi_size + kDefaultGsiUserdataSize)) {
        last_error_ =
            "not enough free space (only"s + std::to_string(free_space) + " bytes available)";
        return false;
    }
    // We are asking for 40% of the /data to be empty.
    // TODO: may be not hard code it like this
    double free_space_percent = ((1.0 * free_space) / fs_size) * 100;
    if (free_space_percent < kMinimumFreeSpaceThreshold) {
        last_error_ = "free space " + std::to_string(static_cast<uint64_t>(free_space_percent)) +
                      "% is below the minimum threshold of " +
                      std::to_string(kMinimumFreeSpaceThreshold) + "%";
        return false;
    }

    if (!StartInstall(gsi_size)) {
        RemoveGsiInstall();
        return false;
    }
    return true;
}

bool GsiService::StartInstall(int64_t gsi_size) {
    // :TODO: need validity checks
    // :TODO: don't hardcode this size.
    std::string userdata_path =
        ::android::base::StringPrintf("%s/%s", kGsiDataFolder, kUserdataImage);
    auto userdata = FiemapWriter::Open(userdata_path, kDefaultGsiUserdataSize);
    if (userdata == nullptr) {
        last_error_ = "failed to create "s + kUserdataImage;
        return false;
    }

    // Determine fragmentation by making sure the extent counts
    // don't exceed the max we have defined.
    uint64_t extents = userdata->extents().size();
    if (extents > kMaximumExtents) {
        last_error_ = "userdata gsi has too many extents "s + std::to_string(extents);
        unlink(userdata_path.c_str());
        return false;
    }

    // size alignment checks already happen inside fiemap writer
    std::string system_path = ::android::base::StringPrintf("%s/%s", kGsiDataFolder, kSystemImage);
    auto system = FiemapWriter::Open(system_path, gsi_size);
    if (system == nullptr) {
        unlink(userdata_path.c_str());
        last_error_ = "failed to create "s + kSystemImage;
        return false;
    }

    extents = system->extents().size();
    if (extents > kMaximumExtents) {
        last_error_ = "gsi has too many extents "s + std::to_string(extents);
        unlink(userdata_path.c_str());
        unlink(system_path.c_str());
        return false;
    }

    image_size_ = gsi_size;
    image_bytes_written_ = 0;
    block_size_ = system->block_size();
    userdata_image_ = std::move(userdata);
    system_image_ = std::move(system);
    installing_ = true;
    return true;
}

bool GsiService::CommitGsiChunk(const android::base::unique_fd& stream, int64_t bytes) {
    if (!installing_) {
        last_error_ = "no gsi installation in progress";
        return false;
    }
    if (bytes < 0) {
        last_error_ = "chunk size " + std::to_string(bytes) + " is negative";
        return false;
    }
    if (bytes % block_size_ != 0) {
        last_error_ = "chunk size " + std::to_string(bytes) + " must be aligned to " +
                      std::to_string(block_size_) + " bytes";
        return false;
    }
    if (static_cast<uint64_t>(bytes) > image_size_ - image_bytes_written_) {
        // We cannot write past the end of the image file (libfiewriter will prevent this too).
        last_error_ = "chunk size " + std::to_string(bytes) + " exceeds remaining image size (" +
                      std::to_string(image_size_) + " expected, " +
                      std::to_string(image_bytes_written_) + " written)";
        return false;
    }

    std::string buffer(block_size_, '\0');
    uint64_t stream_bytes_left = bytes;
    while (stream_bytes_left) {
        if (!android::base::ReadFully(stream, buffer.data(), buffer.size())) {
            last_error_ = "read: "s + strerror(errno);
            return false;
        }
        if (!system_image_->Write(image_bytes_written_, reinterpret_cast<uint8_t*>(buffer.data()),
                                  buffer.size())) {
            last_error_ = "write: "s + strerror(errno);
            return false;
        }
        stream_bytes_left -= buffer.size();
        image_bytes_written_ += buffer.size();
    }
    return true;
}

bool GsiService::SetGsiBootable() {
    if (!installing_) {
        last_error_ = "no gsi installation in progress";
        return false;
    }
    if (image_bytes_written_ != image_size_) {
        // We cannot boot if the image is incomplete.
        last_error_ = "image incomplete; expected " + std::to_string(image_size_) +
                      " bytes, waiting for " + std::to_string(image_size_ - image_bytes_written_) +
                      " bytes";
        return false;
    }

    system_image_->Flush();
    userdata_image_->Flush();

    if (!BuildMetadata() || !FormatUserdata() || !CreateMetadataFile() ||
        !CreateBootAttemptsFile() || !CreateBootableFile()) {
        return false;
    }

    installing_ = false;
    return true;
}

bool GsiService::RemoveGsiInstall() {
    const std::vector<std::string> files{
        kGsiDataFolder + "/"s + kUserdataImage,
        kGsiDataFolder + "/"s + kSystemImage,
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

bool GsiService::BuildMetadata() {
    PartitionOpener opener;
    BlockDeviceInfo userdata_device;
    if (!opener.GetInfo("userdata", &userdata_device)) {
        last_error_ = "Error reading userdata partition";
        return false;
    }

    std::vector<BlockDeviceInfo> block_devices = {userdata_device};
    auto builder = MetadataBuilder::New(block_devices, "userdata", 128 * 1024, 1);
    if (!builder) {
        last_error_ = "Error creating metadata builder";
        return false;
    }
    builder->IgnoreSlotSuffixing();

    Partition* userdata = builder->AddPartition("userdata_gsi", LP_PARTITION_ATTR_NONE);
    Partition* system = builder->AddPartition("system_gsi", LP_PARTITION_ATTR_READONLY);
    if (!userdata || !system) {
        last_error_ = "Error creating partition table";
        return false;
    }
    if (!AddPartitionFiemap(builder.get(), userdata, userdata_image_.get()) ||
        !AddPartitionFiemap(builder.get(), system, system_image_.get())) {
        return false;
    }
    auto metadata = builder->Export();
    if (!metadata) {
        last_error_ = "Error exporting partition table";
        return false;
    }

    metadata_ = *metadata.get();
    return true;
}

bool GsiService::CreateMetadataFile() {
    if (!WriteToImageFile(kGsiLpMetadataFile, metadata_)) {
        last_error_ = "Error writing GSI partition table image";
        return false;
    }
    return true;
}

bool GsiService::FormatUserdata() {
    static constexpr char kUserdata[] = "/dev/block/by-name/userdata";
    static const int kTimeoutMs = 5000;

    std::string block_device;
    if (!CreateLogicalPartition(kUserdata, metadata_, "userdata_gsi", true,
                                std::chrono::milliseconds(kTimeoutMs), &block_device)) {
        last_error_ = "Error creating device-mapper node";
        return false;
    }

    std::string block_size = std::to_string(userdata_image_->block_size());
    const char* const mke2fs_args[] = {
        "/system/bin/mke2fs", "-t", "ext4", "-b", block_size.c_str(), block_device.c_str(), nullptr,
    };
    int rc = android_fork_execvp(arraysize(mke2fs_args), const_cast<char**>(mke2fs_args), nullptr,
                                 true, true);
    if (rc) {
        last_error_ = "mke2fs returned " + std::to_string(rc);
        return false;
    }

    DestroyLogicalPartition("userdata_gsi", std::chrono::milliseconds(kTimeoutMs));
    return true;
}

bool GsiService::AddPartitionFiemap(MetadataBuilder* builder, Partition* partition,
                                    FiemapWriter* writer) {
    for (const auto& extent : writer->extents()) {
        // :TODO: block size check for length, not sector size
        if (extent.fe_length % LP_SECTOR_SIZE != 0) {
            last_error_ = "Extent is not sector-aligned: " + std::to_string(extent.fe_length);
            return false;
        }
        if (extent.fe_physical % LP_SECTOR_SIZE != 0) {
            last_error_ = "Extent physical sector is not sector-aligned: " +
                          std::to_string(extent.fe_physical);
            return false;
        }
        uint64_t num_sectors = extent.fe_length / LP_SECTOR_SIZE;
        uint64_t physical_sector = extent.fe_physical / LP_SECTOR_SIZE;
        if (!builder->AddLinearExtent(partition, "userdata", num_sectors, physical_sector)) {
            last_error_ = "Could not add extent to lp metadata";
            return false;
        }
    }
    return true;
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
