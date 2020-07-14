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

// SANITIZE_TARGET=hwaddress make -j12 voldBaseVolumeManagerFuzzer

// required to work properly
struct selabel_handle* sehandle;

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

    // can't test vm->start(); already been called

    // TODO: This needs to be seeded; potentially per device/run (Or purposefully creating volIds of
    // a certain value)
    vm->listVolumes(VolumeBase::Type::kPrivate, listofVolIDS);
    auto vol = VolumeManager::Instance()->findVolume(newString);
    vm->setPrimary(vol);
    vm->findDisk(newString);
    // path must start with /storage/
    vm->mkdirs("/storage/" + newString);
    vm->forgetPartition(newString, tester.ConsumeRandomLengthString(
                                           tester.ConsumeIntegralInRange<int>(0, size)));
    vm->reset();
    return 0;
}

}  // namespace vold
}  // namespace android