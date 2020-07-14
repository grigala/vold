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
#include "Utils.h"
#include "cryptfs.h"
#include "sehandle.h"

// SANITIZE_TARGET=hwaddress make -j12 voldCryptfsFuzzer1 && adb sync data

// required to work properly
struct selabel_handle* sehandle;

void cleanUp() {
    printf("Calling cleanUp\n");
    selabel_close(sehandle);
}

namespace android {
namespace vold {

// TODO: This is super slow - might want to fuzz internal pieces of this method instead
// TODO: Dig up code to tear down new ext volumes once fuzzing is done
extern "C" int LLVMFuzzerTestOneInput(uint8_t* data, size_t size) {
    // required to work properly
    // TODO: Silence SELinux: Loaded file_contexts printf dumps to console?
    FuzzedDataProvider tester(data, size);
    if (size >= 56) {
        sehandle = selinux_android_file_context_handle();
        if (sehandle) {
            selinux_android_set_sehandle(sehandle);
        }
        KeyBuffer hex_key_buffer;
        // String12 length errors are thrown during the creation of this object; bail if it fails
        try {
            int keyLength = tester.ConsumeIntegralInRange<int>(0, 2048);
            hex_key_buffer = KeyBuffer(keyLength);
        } catch (const std::length_error& le) {
            printf("Exception called\n");
            cleanUp();
            return 0;
        }
        std::string newString =
                tester.ConsumeRandomLengthString(tester.ConsumeIntegralInRange<int>(0, 50));
        int string1size = tester.ConsumeIntegralInRange<int>(1, 50);
        int string2size = tester.ConsumeIntegralInRange<int>(1, 50);
        printf("string1 size is %d\n", string1size);
        printf("string2 size is %d\n", string2size);
        cryptfs_setup_ext_volume(tester.ConsumeBytes<char>(string1size).data(),
                                 tester.ConsumeBytes<char>(string2size).data(), hex_key_buffer,
                                 &newString);
        cleanUp();
    }
    return 0;
}

}  // namespace vold
}  // namespace android