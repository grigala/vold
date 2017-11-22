/*
 * Copyright (C) 2017 The Android Open Source Project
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

#ifndef ANDROID_VOLD_MULTILOGGER_H
#define ANDROID_VOLD_MULTILOGGER_H

#include <initializer_list>
#include <vector>

#include <android-base/logging.h>

namespace android {
namespace vold {

class MultiLogger {
  public:
    MultiLogger(const std::initializer_list<android::base::LogFunction>& l);
    void operator()(android::base::LogId, android::base::LogSeverity, const char* tag,
                    const char* file, unsigned int line, const char* message);

  private:
    std::vector<android::base::LogFunction> loggers;
};

}  // namespace vold
}  // namespace android

#endif /* ANDROID_VOLD_MULTILOGGER_H */
