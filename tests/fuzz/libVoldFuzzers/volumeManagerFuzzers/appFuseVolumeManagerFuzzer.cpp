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
#include "VolumeManager.h"
#include "sehandle.h"

// SANITIZE_TARGET=hwaddress make -j12 voldAppFuseVolumeManagerFuzzer
// required to work properly
struct selabel_handle* sehandle;

void cleanUp() {
    printf("Calling cleanUp\n");
    selabel_close(sehandle);
}

namespace android {
namespace vold {

extern "C" int LLVMFuzzerTestOneInput(uint8_t* data, size_t size) {
    FuzzedDataProvider tester(data, size);
    // required to work properly
    // Silence SELinux: Loaded file_contexts printf dumps to console?
    if (size >= 32) {
        sehandle = selinux_android_file_context_handle();
        if (sehandle) {
            selinux_android_set_sehandle(sehandle);
        }
        // TODO: change up when we destroy/grab a new one
        VolumeManager* vm = VolumeManager::Instance();
        uid_t testThisUID = tester.ConsumeIntegral<uid_t>();
        int mountID = tester.ConsumeIntegral<int>();

        // need a real unique_fd which will require a device; use /dev/null for now.
        // Will eventually need something better
        android::base::unique_fd ufd(open("/dev/null", O_RDONLY | O_CLOEXEC));
        std::string newString =
                tester.ConsumeRandomLengthString(tester.ConsumeIntegralInRange<int>(1, size));
        vm->openAppFuseFile(testThisUID, tester.ConsumeIntegral<int>(),
                            tester.ConsumeIntegral<int>(), tester.ConsumeIntegral<int>());
        // can't test vm->start(); already been called
        vm->getLock();
        vm->mountAppFuse(testThisUID, mountID, &ufd);  // charArray.data());
        vm->unmountAppFuse(testThisUID, mountID);
        vm->onSecureKeyguardStateChanged(tester.ConsumeIntegral<int>());
        vm->shutdown();
        cleanUp();
    }
    return 0;
}

}  // namespace vold
}  // namespace android