#ifndef ANDROID_VOLD_STORAGEKEY_H
#define ANDROID_VOLD_STORAGEKEY_H

#include <android/hardware/storagekey/1.0/IStorageKey.h>
#include "KeyBuffer.h"

#include <memory>
#include <string>
#include <utility>

#include <android-base/macros.h>
#include <keymasterV4_0/Keymaster.h>
#include <keymasterV4_0/authorization_set.h>

namespace android {
namespace vold {

namespace km = ::android::hardware::keymaster::V4_0;
using SkDevice = android::hardware::storagekey::V1_0::IStorageKey;

// Wrapper for a StorageKey device.
class StorageKey {
  public:
    StorageKey();
    // false if we failed to open the StorageKey device.
    explicit operator bool() { return mDevice.get() != nullptr; }
    // Generate a storage key from the given params.
    bool generateStorageKey(const km::AuthorizationSet& inParams, std::string* key);
    // Export an ephemeral wrapped storage key
    km::ErrorCode exportStorageKey(KeyBuffer& kmKey, std::string* key);
    // Permanently delete a storage key.
    bool deleteStorageKey(const std::string& key);
    // Replace stored key blob in response to KM_ERROR_KEY_REQUIRES_UPGRADE.
    bool upgradeStorageKey(const std::string& oldKey, const km::AuthorizationSet& inParams,
                           std::string* newKey);

  private:
    sp<SkDevice> mDevice;
};

}  // namespace vold
}  // namespace android

#endif
