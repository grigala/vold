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

// SANITIZE_TARGET=hwaddress make -j12 voldCryptfsFuzzer2 && adb sync data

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
    cryptfs_enable(tester.ConsumeIntegral<int>(),
                   tester.ConsumeBytes<char>(tester.ConsumeIntegral<int>()).data(),
                   tester.ConsumeIntegral<int>());
    cryptfs_changepw(tester.ConsumeIntegral<int>(),
                     tester.ConsumeBytes<char>(tester.ConsumeIntegral<int>()).data());
    std::vector<char> key = tester.ConsumeBytes<char>(tester.ConsumeIntegral<int>());
    std::vector<char> field = tester.ConsumeBytes<char>(tester.ConsumeIntegral<int>());
    if (!(key.empty() && field.empty())) {
        match_multi_entry(key.data(), field.data(), tester.ConsumeIntegral<int>());
    }
    cryptfs_check_passwd(tester.ConsumeBytes<char>(tester.ConsumeIntegral<int>()).data());
    cryptfs_verify_passwd(tester.ConsumeBytes<char>(tester.ConsumeIntegral<int>()).data());
    cryptfs_crypto_complete();
    cryptfs_get_password();
    cryptfs_isConvertibleToFBE();

    return 0;
}

}  // namespace vold
}  // namespace android