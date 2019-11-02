#include "StorageKey.h"

#include <android-base/logging.h>
#include <keymasterV4_0/authorization_set.h>
#include <keymasterV4_0/keymaster_utils.h>

namespace android {
namespace vold {

using ::android::hardware::hidl_string;
using ::android::hardware::hidl_vec;
using ::android::hardware::keymaster::V4_0::SecurityLevel;

StorageKey::StorageKey() {
    mDevice = SkDevice::getService();
    ;
    if (!mDevice) return;
}

bool StorageKey::generateStorageKey(const km::AuthorizationSet& inParams, std::string* key) {
    km::ErrorCode km_error;
    auto hidlCb = [&](km::ErrorCode ret, const hidl_vec<uint8_t>& keyBlob) {
        km_error = ret;
        if (km_error != km::ErrorCode::OK) return;
        if (key) key->assign(reinterpret_cast<const char*>(&keyBlob[0]), keyBlob.size());
    };

    if (mDevice != nullptr) {
        auto error = mDevice->generateStorageKey(inParams.hidl_data(), hidlCb);
        if (!error.isOk()) {
            LOG(ERROR) << "generateStorageKey failed: " << error.description();
            return false;
        }
        if (km_error != km::ErrorCode::OK) {
            LOG(ERROR) << "generateStorageKey failed, code " << int32_t(km_error);
            return false;
        }
        return true;
    } else {
        LOG(ERROR) << "StorageKey device unavailable";
        return false;
    }
}

km::ErrorCode StorageKey::exportStorageKey(KeyBuffer& kmKey, std::string* key) {
    auto kmKeyBlob = km::support::blob2hidlVec(std::string(kmKey.data(), kmKey.size()));
    km::ErrorCode km_error;
    auto hidlCb = [&](km::ErrorCode ret, const hidl_vec<uint8_t>& exportedKeyBlob) {
        km_error = ret;
        if (km_error != km::ErrorCode::OK) return;
        if (key)
            key->assign(reinterpret_cast<const char*>(&exportedKeyBlob[0]), exportedKeyBlob.size());
    };
    if (mDevice != nullptr) {
        auto error = mDevice->exportStorageKey(kmKeyBlob, hidlCb);
        if (!error.isOk()) {
            LOG(ERROR) << "exportStorageKey failed: " << error.description();
            return km::ErrorCode::UNKNOWN_ERROR;
        }
        if (km_error != km::ErrorCode::OK) {
            LOG(ERROR) << "exportStorageKey failed, code " << int32_t(km_error);
            return km_error;
        }
        return km::ErrorCode::OK;
    } else {
        LOG(ERROR) << "StorageKey device unavailable";
        return km::ErrorCode::UNIMPLEMENTED;
    }
}

bool StorageKey::deleteStorageKey(const std::string& key) {
    auto keyBlob = km::support::blob2hidlVec(key);
    if (mDevice != nullptr) {
        auto error = mDevice->deleteStorageKey(keyBlob);
        if (!error.isOk()) {
            LOG(ERROR) << "deleteStorageKey failed: " << error.description();
            return false;
        }
        if (error != km::ErrorCode::OK) {
            LOG(ERROR) << "deleteStorageKey failed, code " << int32_t(km::ErrorCode(error));
            return false;
        }
        return true;
    } else {
        LOG(ERROR) << "StorageKey device unavailable";
        return false;
    }
}
#if 0
bool StorageKey::upgradeKey(const std::string& oldKey, const km::AuthorizationSet& inParams,
                            std::string* newKey) {
    auto oldKeyBlob = km::support::blob2hidlVec(oldKey);
    km::ErrorCode km_error;
    auto hidlCb = [&](km::ErrorCode ret, const hidl_vec<uint8_t>& upgradedKeyBlob) {
        km_error = ret;
        if (km_error != km::ErrorCode::OK) return;
        if (newKey)
            *newKey upgradedKeyBlob;
    };
    if(mDevice != nullptr) {
		auto error = mDevice->upgradeStorageKey(oldKeyBlob, inParams.hidl_data(), hidlCb);
		if (!error.isOk()) {
			LOG(ERROR) << "upgradeStorageKey failed: " << error.description();
			return false;
		}
		if (km_error != km::ErrorCode::OK) {
			LOG(ERROR) << "upgradeStorageKey failed, code " << int32_t(km_error);
			return false;
		}
		return true;
    } else {
        LOG(ERROR) << "StorageKey device unavailable";
        return false;
    }
}
#endif
}  // namespace vold
}  // namespace android
