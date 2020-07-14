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

// SANITIZE_TARGET=hwaddress make -j12 voldUserVolumeManagerFuzzer

// required to work properly
struct selabel_handle* sehandle;

void cleanUp() {
    printf("Calling cleanUp\n");
    selabel_close(sehandle);
}

#define MAX_NUM_FUNCTIONS 256

namespace android {
namespace vold {

extern "C" int LLVMFuzzerTestOneInput(uint8_t* data, size_t size) {
    FuzzedDataProvider tester(data, size);
    // required to work properly
    // Silence SELinux: Loaded file_contexts printf dumps to console?
    sehandle = selinux_android_file_context_handle();
    if (sehandle) {
        selinux_android_set_sehandle(sehandle);
    }
    // TODO: change up when we destroy/grab a new one
    VolumeManager* vm = VolumeManager::Instance();

    uid_t userid = tester.ConsumeIntegral<uid_t>();

    std::list<std::string> listofVolIDS;
    std::string newString =
            tester.ConsumeRandomLengthString(tester.ConsumeIntegralInRange<int>(0, size));

    size_t num_functions = tester.ConsumeIntegral<size_t>() % MAX_NUM_FUNCTIONS;
    for (size_t i = 0; i < num_functions; i++) {
        int func_id = tester.ConsumeIntegralInRange<int>(0, 20);
        switch (func_id) {
            case 0:
                break;
            case 1:
                printf("Can't call vm->start()\n");
                // can't test vm->start(); already been called
                break;
            case 2:
                vm->onUserAdded(userid, tester.ConsumeIntegral<int>());
                break;
            case 3:
                vm->remountUid(tester.ConsumeIntegral<uid_t>(), tester.ConsumeIntegral<int32_t>());
                break;
            case 4:
                vm->onUserRemoved(userid);
                break;
            case 5:
                vm->onUserStarted(userid);
                break;
            case 6:
                vm->onUserStopped(userid);
                break;
            case 7:
                // test with a user hasn't beed added
                vm->onUserRemoved(tester.ConsumeIntegral<uid_t>());
                break;
            case 8:
                // test with a user hasn't beed added
                vm->onUserStarted(tester.ConsumeIntegral<uid_t>());
                break;
            case 9:
                // test with a user hasn't beed added
                vm->onUserStopped(tester.ConsumeIntegral<uid_t>());
                break;
            default:
                break;
        }
    }
    cleanUp();
    return 0;
}

}  // namespace vold
}  // namespace android