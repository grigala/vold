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

// SANITIZE_TARGET=hwaddress make -j12 voldMetadataCryptFuzzer1

// required to work properly
struct selabel_handle* sehandle;

void cleanUp() {
    printf("Calling cleanUp\n");
    selabel_close(sehandle);
}

namespace android {
namespace vold {

// TODO: Super slow, speed up in some form or fashion? (Might not be able to)
// TODO: Dig up way to unmount/destroy ext volumes once created
extern "C" int LLVMFuzzerTestOneInput(uint8_t* data, size_t size) {
    // required to work properly
    // TODO: Silence SELinux: Loaded file_contexts printf dumps to console?
    FuzzedDataProvider tester(data, size);
    if (size >= 32) {
        sehandle = selinux_android_file_context_handle();
        if (sehandle) {
            selinux_android_set_sehandle(sehandle);
        }
        KeyBuffer key;
        // String12 length errors are thrown during the creation of this object; bail if it fails
        try {
            key = KeyBuffer(tester.ConsumeIntegralInRange<int>(0, 2048));
        } catch (const std::length_error& le) {
            printf("Exception called \n");
            cleanUp();
            return 0;
        }
        const std::string& blkDev =
                tester.ConsumeRandomLengthString(tester.ConsumeIntegralInRange<int>(0, 50));
        std::string outBlkDev =
                tester.ConsumeRandomLengthString(tester.ConsumeIntegralInRange<int>(0, 50));
        const std::string& label =
                tester.ConsumeRandomLengthString(tester.ConsumeIntegralInRange<int>(0, 50));

        defaultkey_setup_ext_volume(label, blkDev, key, &outBlkDev);
        cleanUp();
    }
    return 0;
}

}  // namespace vold
}  // namespace android