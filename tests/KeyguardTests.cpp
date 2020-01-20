#include <gtest/gtest.h>

#include <android-base/file.h>
#include <android-base/stringprintf.h>
#include <android-base/strings.h>
#include <android-base/unique_fd.h>
#include <base/threading/platform_thread.h>
#include <binder/IPCThreadState.h>
#include <binder/IServiceManager.h>
#include <fstab/fstab.h>
#include <sys/cdefs.h>
#include "../FsCrypt.h"
#include "../KeyStorage.h"
#include "../Utils.h"

extern android::fs_mgr::Fstab fstab_default;
using android::base::StringPrintf;
using android::vold::writeStringToFile;

const std::string testApp = std::string() + "testApp";
const std::string testAppStorageArea = std::string() + "testAppStorageArea";
static int32_t testAppId = 1000;
static uid_t uid = 10000;

static std::string getStorageAreaPath(userid_t userId, const std::string& appName,
                                      const std::string& storageAreaName) {
    return StringPrintf("%s/%d/%s/%s/", fscrypt_storage_area_base_path.c_str(), userId,
                        appName.c_str(), storageAreaName.c_str());
}

static std::string getStorageAreaFilePath(userid_t userId, const std::string& appName,
                                          const std::string& storageAreaName) {
    return StringPrintf("%s/%d/%s/%s/files/test.txt", fscrypt_storage_area_base_path.c_str(),
                        userId, appName.c_str(), storageAreaName.c_str());
}

bool FileExists(const std::string& filename) {
    struct stat buffer;
    return stat(filename.c_str(), &buffer) == 0;
}

namespace android {

class KeyguardTests : public testing::Test {
  protected:
    virtual void SetUp() {
        android::ProcessState::self()->startThreadPool();
        ReadDefaultFstab(&fstab_default);
    }

    virtual void TearDown() {}
};

TEST_F(KeyguardTests, basic) {
    ASSERT_EQ(1, fscrypt_create_storage_area(testAppId, uid, testApp, testAppStorageArea));
    ASSERT_EQ(1, fscrypt_open_storage_area(testAppId, testApp, testAppStorageArea));
    std::string writtenData = "test contents for keyguard bound keys";
    ASSERT_EQ(1,
              android::vold::writeStringToFile(
                      writtenData, getStorageAreaFilePath(testAppId, testApp, testAppStorageArea)));
    std::string readData;
    ASSERT_EQ(1,
              android::base::ReadFileToString(
                      getStorageAreaFilePath(testAppId, testApp, testAppStorageArea), &readData));
    ASSERT_EQ(readData, writtenData);
    std::cerr << "writtenData: " << writtenData;
    ASSERT_EQ(1, fscrypt_close_storage_area(testAppId, testApp, testAppStorageArea));
    ASSERT_EQ(0, FileExists(getStorageAreaFilePath(testAppId, testApp, testAppStorageArea)));
    ASSERT_EQ(1, fscrypt_destroy_storage_area(testAppId, testApp, testAppStorageArea));
    ASSERT_EQ(0, android::vold::pathExists(
                         getStorageAreaPath(testAppId, testApp, testAppStorageArea)));
}

}  // namespace android
