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
#include "Utils.h"
#include "sehandle.h"

// SANITIZE_TARGET=hwaddress make -j12 voldKeyUtilFuzzer && adb sync data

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
    if (size >= 128) {
        sehandle = selinux_android_file_context_handle();
        if (sehandle) {
            selinux_android_set_sehandle(sehandle);
        }
        EncryptionOptions options;
        options.version = tester.ConsumeIntegral<int>();
        options.contents_mode = tester.ConsumeIntegral<int>();
        options.filenames_mode = tester.ConsumeIntegral<int>();
        options.flags = tester.ConsumeIntegral<int>();
        options.use_hw_wrapped_key = tester.ConsumeBool();

        EncryptionPolicy device_policy;
        device_policy.options = options;
        device_policy.key_raw_ref =
                tester.ConsumeRandomLengthString(tester.ConsumeIntegralInRange<int>(0, size));

        KeyGeneration gen;
        gen.keysize = tester.ConsumeIntegral<size_t>();
        gen.allow_gen = tester.ConsumeBool();
        gen.use_hw_wrapped_key = tester.ConsumeBool();
        KeyBuffer key;
        try {
            key = KeyBuffer(tester.ConsumeIntegralInRange<int>(0, 2048));
        } catch (const std::length_error& le) {
            printf("Exception called\n");
            return 0;
        }

        KeyAuthentication auth(
                tester.ConsumeRandomLengthString(tester.ConsumeIntegralInRange<int>(0, size)),
                tester.ConsumeRandomLengthString(tester.ConsumeIntegralInRange<int>(0, size)));

        std::vector<char> keyName =
                tester.ConsumeBytes<char>(tester.ConsumeIntegralInRange<int>(0, size));
        std::vector<char> keyTmpPath =
                tester.ConsumeBytes<char>(tester.ConsumeIntegralInRange<int>(0, size));
        std::vector<char> mountPoint =
                tester.ConsumeBytes<char>(tester.ConsumeIntegralInRange<int>(0, size));

        isFsKeyringSupported();
        installKey(mountPoint.data(), options, key, &device_policy);
        evictKey(mountPoint.data(), device_policy);
        retrieveOrGenerateKey(keyName.data(), keyTmpPath.data(), auth, gen, &key,
                              tester.ConsumeBool());
        reloadKeyFromSessionKeyring(keyName.data(), device_policy);
        cleanUp();
    }
    return 0;
}

}  // namespace vold
}  // namespace android