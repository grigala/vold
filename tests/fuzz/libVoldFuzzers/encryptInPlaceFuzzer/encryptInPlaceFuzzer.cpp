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
#include "EncryptInplace.h"
#include "Utils.h"
#include "sehandle.h"

// SANITIZE_TARGET=hwaddress make -j12 voldEncryptInPlaceFuzzer && adb sync data

// required to work properly
struct selabel_handle* sehandle;

namespace android {
namespace vold {

// TODO: State fuzzing / calling these in a different order?

extern "C" int LLVMFuzzerTestOneInput(uint8_t* data, size_t size) {
    // required to work properly
    // TODO: Silence SELinux: Loaded file_contexts printf dumps to console?
    FuzzedDataProvider tester(data, size);
    sehandle = selinux_android_file_context_handle();
    if (sehandle) {
        selinux_android_set_sehandle(sehandle);
    }
    if (size >= 32) {
        off64_t offset = tester.ConsumeIntegralInRange<long>(0, size);
        int firstParamSize = tester.ConsumeIntegralInRange<int>(0, size);
        printf("charSize is %d\n", firstParamSize);
        std::vector<char> firstParam = tester.ConsumeBytes<char>(firstParamSize);

        long param2 = tester.ConsumeIntegralInRange<long>(0, size);
        long param4 = tester.ConsumeIntegralInRange<long>(0, size);
        long param5 = tester.ConsumeIntegralInRange<long>(0, size);
        long param6 = tester.ConsumeIntegralInRange<long>(0, size);
        int charSize = tester.ConsumeIntegralInRange<int>(0, size);

        printf("data is %ld:%ld:%ld:%ld\n", param2, param4, param5, param6);
        printf("offset is %ld\n", offset);
        printf("charSize is %d\n", charSize);
        if (!firstParam.empty()) {
            cryptfs_enable_inplace(firstParam.data(), tester.ConsumeBytes<char>(charSize).data(),
                                   param2, &offset, param4, param5, param6);
        }
    }
    return 0;
}

}  // namespace vold
}  // namespace android