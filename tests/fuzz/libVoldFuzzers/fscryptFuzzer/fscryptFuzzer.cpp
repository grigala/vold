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
#include "FsCrypt.h"
#include "Utils.h"
#include "sehandle.h"

// SANITIZE_TARGET=hwaddress make -j12 voldFscryptFuzzer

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

    fscrypt_initialize_systemwide_keys();
    fscrypt_init_user0();

    // TODO: Change up whether we always use same user_id
    uid_t user_id = tester.ConsumeIntegral<uid_t>();
    size_t maxLengthOfString = tester.ConsumeIntegralInRange<int>(0, size);
    fscrypt_vold_create_user_key(user_id, tester.ConsumeIntegral<int>(), false);
    fscrypt_destroy_user_key(user_id);
    fscrypt_add_user_key_auth(user_id, tester.ConsumeIntegral<int>(),
                              tester.ConsumeRandomLengthString(maxLengthOfString),
                              tester.ConsumeRandomLengthString(maxLengthOfString));
    fscrypt_clear_user_key_auth(user_id, tester.ConsumeIntegral<int>(),
                                tester.ConsumeRandomLengthString(maxLengthOfString),
                                tester.ConsumeRandomLengthString(maxLengthOfString));
    fscrypt_fixate_newest_user_key_auth(user_id);
    fscrypt_unlock_user_key(user_id, tester.ConsumeIntegral<int>(),
                            tester.ConsumeRandomLengthString(maxLengthOfString),
                            tester.ConsumeRandomLengthString(maxLengthOfString));
    fscrypt_lock_user_key(user_id);
    fscrypt_prepare_user_storage(tester.ConsumeRandomLengthString(maxLengthOfString), user_id,
                                 tester.ConsumeIntegral<int>(), tester.ConsumeIntegral<int>());
    fscrypt_destroy_user_storage(tester.ConsumeRandomLengthString(maxLengthOfString), user_id,
                                 tester.ConsumeIntegral<int>());
    fscrypt_destroy_volume_keys(tester.ConsumeRandomLengthString(maxLengthOfString));

    return 0;
}

}  // namespace vold
}  // namespace android