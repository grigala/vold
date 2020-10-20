/*
 * Copyright (C) 2016 The Android Open Source Project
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

#include "EncryptInplace.h"

#include <ext4_utils/ext4.h>
#include <ext4_utils/ext4_utils.h>
#include <f2fs_sparseblock.h>
#include <fcntl.h>
#include <time.h>

#include <algorithm>
#include <vector>

#include <android-base/logging.h>
#include <android-base/properties.h>
#include <android-base/unique_fd.h>

// aligned 32K writes tends to make flash happy.
// SD card association recommends it.
constexpr size_t kIOBufferSize = 32768;

// Avoid spamming the logs.  Print the "Encrypting blocks" log message once
// every 10000 blocks (which is usually every 40 MB or so), and once at the end.
constexpr int kLogInterval = 10000;

struct EncryptInplaceState {
    std::string real_blkdev;
    std::string crypto_blkdev;
    android::base::unique_fd realfd;
    android::base::unique_fd cryptofd;

    time_t time_started;
    int remaining_time;
    bool set_progress_properties;

    std::string fs_type;
    uint64_t blocks_done;
    uint64_t blocks_to_encrypt;
    int block_size;
    uint64_t one_pct;
    int cur_pct;

    std::vector<uint8_t> io_buffer;
    uint64_t pending_offset;
    size_t blocks_pending;
    size_t bytes_pending;
};

enum EncryptInplaceError {
    kSuccess,
    kFailed,
    kFilesystemNotFound,
};

static uint64_t round_up(uint64_t val, size_t amount) {
    if (val % amount) val += amount - (val % amount);
    return val;
}

static std::string describe_filesystem(const EncryptInplaceState& state) {
    if (state.fs_type.empty())
        return "full block device " + state.real_blkdev;
    else
        return state.fs_type + " filesystem on " + state.real_blkdev;
}

// Finishes initializing the EncryptInplaceState, now that the filesystem
// details are known.
static void init_fs_state(EncryptInplaceState* state, const std::string& fs_type,
                          uint64_t blocks_to_encrypt, uint64_t total_blocks, int block_size) {
    state->fs_type = fs_type;
    state->blocks_done = 0;
    state->blocks_to_encrypt = blocks_to_encrypt;
    state->block_size = block_size;
    state->one_pct = std::max<uint64_t>(blocks_to_encrypt / 100, 1);
    state->cur_pct = 0;

    // Allocate the I/O buffer.  kIOBufferSize should always be a multiple of
    // the filesystem block size, but round it up just in case.
    state->io_buffer.resize(round_up(kIOBufferSize, block_size));
    state->pending_offset = 0;
    state->blocks_pending = 0;
    state->bytes_pending = 0;

    LOG(INFO) << "Encrypting " << describe_filesystem(*state) << " in-place via "
              << state->crypto_blkdev;
    LOG(INFO) << blocks_to_encrypt << " blocks (" << (blocks_to_encrypt * block_size) / 1000000
              << " MB) of " << total_blocks << " blocks are in-use";
}

static void update_progress(EncryptInplaceState* state, size_t blocks, bool done) {
    uint64_t blocks_next_msg = round_up(state->blocks_done + 1, kLogInterval);
    state->blocks_done += blocks;

    if (done && state->blocks_done % kLogInterval != 0) blocks_next_msg = state->blocks_done;

    if (state->blocks_done >= blocks_next_msg)
        LOG(DEBUG) << "Encrypted " << blocks_next_msg << " of " << state->blocks_to_encrypt
                   << " blocks";

    if (!state->set_progress_properties) return;

    int new_pct = done ? 100 : std::min<int>(99, state->blocks_done / state->one_pct);
    if (new_pct > state->cur_pct) {
        char buf[8];
        state->cur_pct = new_pct;
        snprintf(buf, sizeof(buf), "%d", new_pct);
        android::base::SetProperty("vold.encrypt_progress", buf);
    }

    if (state->cur_pct >= 5) {
        struct timespec time_now;
        if (clock_gettime(CLOCK_MONOTONIC, &time_now)) {
            PLOG(WARNING) << "Error getting time while updating encryption progress";
        } else {
            double elapsed_time = difftime(time_now.tv_sec, state->time_started);

            uint64_t remaining_blocks = 0;
            if (state->blocks_done < state->blocks_to_encrypt)
                remaining_blocks = state->blocks_to_encrypt - state->blocks_done;

            int remaining_time = 0;
            if (state->blocks_done != 0)
                remaining_time = (int)(elapsed_time * remaining_blocks / state->blocks_done);

            // Change time only if not yet set, lower, or a lot higher for
            // best user experience
            if (state->remaining_time == -1 || remaining_time < state->remaining_time ||
                remaining_time > state->remaining_time + 60) {
                char buf[8];
                snprintf(buf, sizeof(buf), "%d", remaining_time);
                android::base::SetProperty("vold.encrypt_time_remaining", buf);
                state->remaining_time = remaining_time;
            }
        }
    }
}

static bool flush_pending_data(EncryptInplaceState* state) {
    if (state->bytes_pending == 0) return true;

    if (pread64(state->realfd, &state->io_buffer[0], state->bytes_pending, state->pending_offset) !=
        (ssize_t)state->bytes_pending) {
        PLOG(ERROR) << "Error reading real_blkdev " << state->real_blkdev << " for inplace encrypt";
        return false;
    }

    if (pwrite64(state->cryptofd, &state->io_buffer[0], state->bytes_pending,
                 state->pending_offset) != (ssize_t)state->bytes_pending) {
        PLOG(ERROR) << "Error writing crypto_blkdev " << state->crypto_blkdev
                    << " for inplace encrypt";
        return false;
    }

    update_progress(state, state->blocks_pending, false);

    state->bytes_pending = 0;
    state->blocks_pending = 0;
    return true;
}

static bool process_used_block(EncryptInplaceState* state, uint64_t offset) {
    // Flush if the amount of pending data has reached the I/O buffer size, if
    // there's a gap between the pending blocks and the next block (due to
    // block(s) not being used by the filesystem and thus not needing
    // encryption), or if the next block will be aligned to the I/O buffer size.
    if (state->bytes_pending == state->io_buffer.size() ||
        offset != state->pending_offset + state->bytes_pending ||
        offset % state->io_buffer.size() == 0) {
        if (!flush_pending_data(state)) return false;
        state->pending_offset = offset;
    }
    state->bytes_pending += state->block_size;
    state->blocks_pending++;
    return true;
}

// Reads the block bitmap for block group |group| into |buf|.
static bool read_ext4_block_bitmap(EncryptInplaceState* state, uint32_t group, uint8_t* buf) {
    uint64_t offset = (uint64_t)aux_info.bg_desc[group].bg_block_bitmap * info.block_size;
    if (pread64(state->realfd, buf, info.block_size, offset) != (ssize_t)info.block_size) {
        PLOG(ERROR) << "Failed to read block bitmap for block group " << group;
        return false;
    }
    return true;
}

static uint64_t first_block_in_group(uint32_t group) {
    return aux_info.first_data_block + (group * (uint64_t)info.blocks_per_group);
}

static uint32_t num_blocks_in_group(uint32_t group) {
    uint64_t remaining = aux_info.len_blocks - first_block_in_group(group);
    return std::min<uint64_t>(info.blocks_per_group, remaining);
}

// In block groups with an uninitialized block bitmap, we only need to encrypt
// the backup superblock and the block group descriptors (if they are present).
static uint32_t num_base_meta_blocks_in_group(uint64_t group) {
    if (!ext4_bg_has_super_block(group)) return 0;
    return 1 + aux_info.bg_desc_blocks;
}

static EncryptInplaceError encrypt_inplace_ext4(EncryptInplaceState* state) {
    if (setjmp(setjmp_env))  // NOLINT
        return kFilesystemNotFound;

    if (read_ext(state->realfd, 0) != 0) return kFilesystemNotFound;

    LOG(DEBUG) << "ext4 filesystem has " << aux_info.groups << " block groups";

    uint64_t blocks_to_encrypt = 0;
    for (uint32_t group = 0; group < aux_info.groups; group++) {
        if (aux_info.bg_desc[group].bg_flags & EXT4_BG_BLOCK_UNINIT)
            blocks_to_encrypt += num_base_meta_blocks_in_group(group);
        else
            blocks_to_encrypt +=
                    (num_blocks_in_group(group) - aux_info.bg_desc[group].bg_free_blocks_count);
    }

    init_fs_state(state, "ext4", blocks_to_encrypt, aux_info.len_blocks, info.block_size);

    // Encrypt each block group.
    std::vector<uint8_t> block_bitmap(info.block_size);
    for (uint32_t group = 0; group < aux_info.groups; group++) {
        if (!read_ext4_block_bitmap(state, group, &block_bitmap[0])) return kFailed;

        uint64_t offset = first_block_in_group(group) * info.block_size;
        bool uninit = (aux_info.bg_desc[group].bg_flags & EXT4_BG_BLOCK_UNINIT);
        uint32_t block_count =
                uninit ? num_base_meta_blocks_in_group(group) : num_blocks_in_group(group);

        // Encrypt each used block in the block group.
        for (uint32_t block = 0; block < block_count; block++) {
            if (uninit || bitmap_get_bit(&block_bitmap[0], block))
                process_used_block(state, offset);
            offset += info.block_size;
        }
    }
    return kSuccess;
}

static int encrypt_f2fs_block(uint64_t pos, void* _state) {
    EncryptInplaceState* state = (EncryptInplaceState*)_state;
    if (!process_used_block(state, pos * state->block_size)) return -1;
    return 0;
}

static EncryptInplaceError encrypt_inplace_f2fs(EncryptInplaceState* state) {
    std::unique_ptr<struct f2fs_info, void (*)(struct f2fs_info*)> fs_info(
            generate_f2fs_info(state->realfd), free_f2fs_info);
    if (!fs_info) return kFilesystemNotFound;

    init_fs_state(state, "f2fs", get_num_blocks_used(fs_info.get()), fs_info->total_blocks,
                  fs_info->block_size);
    if (run_on_used_blocks(0, fs_info.get(), encrypt_f2fs_block, state) != 0) return kFailed;
    return kSuccess;
}

static bool do_encrypt_inplace(EncryptInplaceState* state, uint64_t nr_sec) {
    EncryptInplaceError rc;

    rc = encrypt_inplace_ext4(state);
    if (rc != kFilesystemNotFound) return rc == kSuccess;

    rc = encrypt_inplace_f2fs(state);
    if (rc != kFilesystemNotFound) return rc == kSuccess;

    LOG(WARNING) << "No recognized filesystem found on " << state->real_blkdev
                 << ".  Falling back to encrypting the full block device.";
    init_fs_state(state, "", nr_sec, nr_sec, 512);
    for (uint64_t i = 0; i < nr_sec; i++) {
        if (!process_used_block(state, i * 512)) return false;
    }
    return true;
}

// Encrypts |real_blkdev| in-place by reading the data from |real_blkdev| and
// writing it to |crypto_blkdev|, which should be a dm-crypt or dm-default-key
// device backed by |real_blkdev|.  The size of the block device is |nr_sec|
// 512-byte sectors; however, if a filesystem is detected, then its size will be
// used instead, and only the in-use blocks of the filesystem will be encrypted.
bool encrypt_inplace(const std::string& crypto_blkdev, const std::string& real_blkdev,
                     uint64_t nr_sec, bool set_progress_properties) {
    struct timespec time_started = {0};

    LOG(DEBUG) << "encrypt_inplace(" << crypto_blkdev << ", " << real_blkdev << ", " << nr_sec
               << ", " << (set_progress_properties ? "true" : "false") << ")";

    EncryptInplaceState state;
    state.real_blkdev = real_blkdev;
    state.crypto_blkdev = crypto_blkdev;

    state.realfd.reset(open64(real_blkdev.c_str(), O_RDWR | O_CLOEXEC));
    if (state.realfd < 0) {
        PLOG(ERROR) << "Error opening real_blkdev " << real_blkdev << " for inplace encrypt";
        return false;
    }

    state.cryptofd.reset(open64(crypto_blkdev.c_str(), O_WRONLY | O_CLOEXEC));
    if (state.cryptofd < 0) {
        PLOG(ERROR) << "Error opening crypto_blkdev " << crypto_blkdev << " for inplace encrypt";
        return false;
    }

    if (clock_gettime(CLOCK_MONOTONIC, &time_started)) {
        PLOG(WARNING) << "Error getting time at start of in-place encryption";
        // Note - continue anyway - we'll run with 0
    }
    state.time_started = time_started.tv_sec;
    state.remaining_time = -1;
    state.set_progress_properties = set_progress_properties;

    bool success = do_encrypt_inplace(&state, nr_sec);

    if (success) success &= flush_pending_data(&state);

    if (!success) {
        LOG(ERROR) << "In-place encryption of " << describe_filesystem(state) << " failed";
        return false;
    }
    if (state.blocks_done != state.blocks_to_encrypt) {
        LOG(WARNING) << "blocks_to_encrypt (" << state.blocks_to_encrypt
                     << ") was incorrect; we actually encrypted " << state.blocks_done
                     << " blocks.  Encryption progress was inaccurate";
    }
    // Make sure vold.encrypt_progress gets set to 100.
    update_progress(&state, 0, true);
    LOG(INFO) << "Successfully encrypted " << describe_filesystem(state);
    return true;
}
