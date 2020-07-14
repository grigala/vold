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
#include <string>
#include "Benchmark.h"
#include "sehandle.h"

// SANITIZE_TARGET=hwaddress make -j12 voldBenchmarkFuzzer

struct selabel_handle* sehandle;

namespace android {
namespace vold {

extern "C" int LLVMFuzzerTestOneInput(uint8_t* data, size_t size) {
    sehandle = selinux_android_file_context_handle();
    if (sehandle) {
        selinux_android_set_sehandle(sehandle);
    }
    FuzzedDataProvider tester(data, size);
    // TODO: Does it makes sense to construct somewhat legit looking paths?
    // TODO: Second param is a listener that appears to come from binder; found out how to
    // replicate? [Note: Might be the only way to add extras?] If not, then it's not super useful
    // from a coverage perspective
    Benchmark(tester.ConsumeRandomLengthString(size), NULL);
    return 0;
}
}  // namespace vold
}  // namespace android