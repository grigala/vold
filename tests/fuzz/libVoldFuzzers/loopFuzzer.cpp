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
#include "Loop.h"
#include "Utils.h"
#include "sehandle.h"

// SANITIZE_TARGET=hwaddress make -j12 voldLoopFuzzer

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
    if (size >= 40) {
        std::string newString = tester.ConsumeRandomLengthString(tester.ConsumeIntegral<int>());
        if (newString.data()) {
            Loop::create(tester.ConsumeRandomLengthString(size), newString);
            std::vector<char> imageFileName =
                    tester.ConsumeBytes<char>(tester.ConsumeIntegral<int>());
            std::vector<char> deviceName = tester.ConsumeBytes<char>(tester.ConsumeIntegral<int>());
            if (imageFileName.data()) {
                Loop::createImageFile(imageFileName.data(), tester.ConsumeIntegral<int>());
                Loop::resizeImageFile(imageFileName.data(), tester.ConsumeIntegral<int>());
                if (deviceName.data()) {
                    Loop::destroyByDevice(deviceName.data());
                }
                Loop::destroyAll();
            }
        }
    }
    return 0;
}

}  // namespace vold
}  // namespace android