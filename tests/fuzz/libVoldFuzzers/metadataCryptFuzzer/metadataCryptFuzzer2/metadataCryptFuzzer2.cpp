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
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <list>
#include <string>
#include "KeyUtil.h"
#include "MetadataCrypt.h"
#include "Utils.h"
#include "sehandle.h"

// SANITIZE_TARGET=hwaddress make -j12 voldMetadataCryptFuzzer2

// required to work properly
struct selabel_handle* sehandle;

void cleanUp() {
    printf("Calling cleanUp\n");
    selabel_close(sehandle);
}

namespace android {
namespace vold {

// TODO: State fuzzing / calling these in a different order?

extern "C" int LLVMFuzzerTestOneInput(uint8_t* data, size_t size) {
    // required to work properly
    // TODO: Silence SELinux: Loaded file_contexts printf dumps to console?
    FuzzedDataProvider tester(data, size);
    if (size >= 24) {
        sehandle = selinux_android_file_context_handle();
        if (sehandle) {
            selinux_android_set_sehandle(sehandle);
        }
        KeyGeneration gen;
        gen.keysize = tester.ConsumeIntegral<size_t>();
        gen.allow_gen = tester.ConsumeBool();
        gen.use_hw_wrapped_key = tester.ConsumeBool();

        // keep path size to 50 to prevent OOM from happening; long paths cause issues for the
        // library it appears
        const std::string& blkDev =
                tester.ConsumeRandomLengthString(tester.ConsumeIntegralInRange<int>(0, 100));
        const std::string& mountPoint =
                tester.ConsumeRandomLengthString(tester.ConsumeIntegralInRange<int>(0, 100));
        fscrypt_mount_metadata_encrypted(blkDev, mountPoint, tester.ConsumeBool());
        defaultkey_volume_keygen(&gen);
        cleanUp();
    }
    return 0;
}

}  // namespace vold
}  // namespace android