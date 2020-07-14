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
#include "KeyStorage.h"
#include "Utils.h"
#include "sehandle.h"

// SANITIZE_TARGET=hwaddress make -j12 voldKeyStorageFuzzer1

// required to work properly
struct selabel_handle* sehandle;

void cleanUp() {
    printf("Calling cleanUp\n");
    selabel_close(sehandle);
}

namespace android {
namespace vold {

// TODO: State fuzzing / calling these in a different order?

extern "C" int LLVMFuzzerTestOneInput(const char* data, size_t size) {
    // required to work properly
    // TODO: Silence SELinux: Loaded file_contexts printf dumps to console?
    FuzzedDataProvider tester((uint8_t*)data, size);
    sehandle = selinux_android_file_context_handle();
    if (sehandle) {
        selinux_android_set_sehandle(sehandle);
    }
    size_t newSizeForStrings = tester.ConsumeIntegralInRange<size_t>(0, size);
    KeyBuffer key;
    const KeyAuthentication kAuthentication(
            tester.ConsumeRandomLengthString(tester.ConsumeIntegralInRange<int>(0, size)),
            tester.ConsumeRandomLengthString(tester.ConsumeIntegralInRange<int>(0, size)));
    // String12 length errors are thrown during the creation of this object; bail if it fails
    try {
        key = KeyBuffer(tester.ConsumeIntegralInRange<int>(0, 2048));
    } catch (const std::length_error& le) {
        printf("Exception thrown\n");
        cleanUp();
        return 0;
    }

    // std::string newString = tester.ConsumeRandomLengthString(newSizeForStrings);
    // std::string newPath = tester.ConsumeRandomLengthString(newSizeForStrings);
    std::string keyPath = tester.ConsumeRandomLengthString(newSizeForStrings);
    std::string tempPath = tester.ConsumeRandomLengthString(newSizeForStrings);

    // pathExists(newPath);
    // createSecdiscardable(newPath, &newString);
    // readSecdiscardable(newPath, &newString);
    storeKey(keyPath, kAuthentication, key);
    storeKeyAtomically(keyPath, tempPath, kAuthentication, key);
    retrieveKey(keyPath, kAuthentication, &key, false);
    // destroyKey(keyPath);
    // runSecdiscardSingle(newPath);
    generateWrappedStorageKey(&key);
    exportWrappedStorageKey(key, &key);
    cleanUp();
    return 0;
}

}  // namespace vold
}  // namespace android