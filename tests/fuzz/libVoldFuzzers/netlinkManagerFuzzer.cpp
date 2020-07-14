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
#include "NetlinkManager.h"
#include "Utils.h"
#include "sehandle.h"

// SANITIZE_TARGET=hwaddress make -j12 voldNetlinkManagerFuzzer

// required to work properly
struct selabel_handle* sehandle;

#define MAX_NUM_FUNCTIONS 256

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
    NetlinkManager* nlm = NetlinkManager::Instance();
    if (!nlm) {
        return 0;
    }
    int calledStart = 0;
    size_t num_functions = tester.ConsumeIntegral<size_t>() % MAX_NUM_FUNCTIONS;
    for (size_t i = 0; i < num_functions; i++) {
        int func_id = tester.ConsumeIntegralInRange<int>(0, 20);
        switch (func_id) {
            case 0 ... 3:
                nlm->start();
                break;
            case 4 ... 7:
                nlm->setBroadcaster(
                        (SocketListener*)tester.ConsumeBytes<char>(tester.ConsumeIntegral<int>())
                                .data());
                break;
            case 8 ... 11:
                nlm->getBroadcaster();
                break;
            case 12 ... 15:
                // target class crashes here constantly due to the method not double checking the
                // instances privates fields before attempting to use it
                nlm->stop();
                break;
            default:
                break;
        }
    }
    return 0;
}

}  // namespace vold
}  // namespace android