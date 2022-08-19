#include <android-base/logging.h>
#include <fuzzbinder/libbinder_driver.h>
#include <utils/StrongPointer.h>

#include "VoldNativeService.h"

using ::android::fuzzService;
using ::android::sp;

struct selabel_handle* sehandle;

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    auto voldService = sp<android::vold::VoldNativeService>::make();
    fuzzService(voldService, FuzzedDataProvider(data, size));
    return 0;
}