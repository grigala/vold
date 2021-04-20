/*
 * Copyright (C) 2018 The Android Open Source Project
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

#include <android-base/logging.h>

#include "Keymaster.h"

// Each attempt to connect to Keystore2 takes about 5s to timeout, so let's
// try to connect for about a minute.
static constexpr const int MAX_KEYSTORE2_CONNECT_ATTEMPTS = 12;

int main(int argc, char** argv) {
    int num_attempts = 0;

    setenv("ANDROID_LOG_TAGS", "*:v", 1);
    if (getppid() == 1) {
        // If init is calling us then it's during boot and we should log to kmsg
        android::base::InitLogging(argv, &android::base::KernelLogger);
    } else {
        android::base::InitLogging(argv, &android::base::StderrLogger);
    }
    LOG(INFO) << "Waiting for Keystore2";

    while (num_attempts < MAX_KEYSTORE2_CONNECT_ATTEMPTS) {
        num_attempts++;
        android::vold::Keymaster keymaster;
        if (keymaster) {
            LOG(INFO) << "Keystore2 ready. Connected after " << num_attempts << " attempt(s)";
            return 0;
        }
        LOG(INFO) << "Failed attempt " << num_attempts << " in connecting to Keystore2";
    }

    LOG(ERROR) << "Couldn't connect to Keystore2 even after " << MAX_KEYSTORE2_CONNECT_ATTEMPTS
               << " attempts";
    return -1;
}
