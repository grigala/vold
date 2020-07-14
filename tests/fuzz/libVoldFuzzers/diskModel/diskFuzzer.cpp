/*
 * Copyright 2020 The Android Open Source Project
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

#include <fuzzer/FuzzedDataProvider.h>
#include "Disk.h"
#include "sehandle.h"

// SANITIZE_TARGET=hwaddress make -j12 voldDiskFuzzer

struct selabel_handle* sehandle;

namespace android {
namespace vold {

extern "C" int LLVMFuzzerTestOneInput(uint8_t* data, size_t size) {
    FuzzedDataProvider tester(data, size);
    sehandle = selinux_android_file_context_handle();
    if (sehandle) {
        selinux_android_set_sehandle(sehandle);
    }
    if (size >= 16) {
        // TODO: Not using "virtual" caused the fuzzer to stop fuzzing. Would recommend expanding it
        // to allow other disk types / more flags
        int charSize = tester.ConsumeIntegralInRange<int>(0, size);
        auto deviceForTesting = tester.ConsumeBytes<char>(charSize);
        if (charSize >= 8) {
            auto disk = new android::vold::Disk(
                    "virtual-lev", *deviceForTesting.data(), "virtual-lev",
                    android::vold::Disk::Flags::kAdoptable | android::vold::Disk::Flags::kSd);
            disk->create();
            disk->findVolume(
                    tester.ConsumeRandomLengthString(tester.ConsumeIntegralInRange<int>(0, size)));
            disk->destroy();
            disk->readMetadata();
            disk->readPartitions();
            disk->unmountAll();
            disk->partitionPublic();
            disk->partitionPrivate();
            disk->partitionMixed(tester.ConsumeIntegral<int>());
        }
    }
    return 0;
}
}  // namespace vold
}  // namespace android