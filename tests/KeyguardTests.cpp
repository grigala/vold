#include <gtest/gtest.h>

#include "../FsCrypt.h"
#include "../Utils.h"
#include "../KeyStorage.h"
#include <base/threading/platform_thread.h>
#include <binder/IPCThreadState.h>
#include <binder/IServiceManager.h>
#include <fstab/fstab.h>
#include <sys/cdefs.h>
#include <android-base/file.h>
#include <android-base/stringprintf.h>
#include <android-base/strings.h>
#include <android-base/unique_fd.h>

extern android::fs_mgr::Fstab fstab_default;
using android::vold::writeStringToFile;
using android::base::StringPrintf;

static std::string getStorageAreaPath(userid_t userId, const std::string& appName,
                                      const std::string& storageAreaName) {
    return StringPrintf("%s/%d/%s/%s/", fscrypt_storage_area_base_path.c_str(),
                        userId, appName.c_str(), storageAreaName.c_str());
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
    ASSERT_EQ(1, fscrypt_create_storage_area(1000, 100000, "manutdapp", "manutdstorage"));
    ASSERT_EQ(1, fscrypt_open_storage_area(1000, "manutdapp", "manutdstorage"));
    ASSERT_EQ(1, android::vold::writeStringToFile("hello how are you",
                                                   getStorageAreaFilePath(1000, "manutdapp",
                                                                          "manutdstorage")));
    std::string writtenData;
    ASSERT_EQ(1, android::base::ReadFileToString(getStorageAreaFilePath(1000, "manutdapp", "manutdstorage"),
                                                 &writtenData));
    std::cerr << "writtenData: " << writtenData;
    ASSERT_EQ(1, fscrypt_close_storage_area(1000, "manutdapp", "manutdstorage"));
    ASSERT_EQ(0, FileExists(getStorageAreaFilePath(1000, "manutdapp", "manutdstorage")));
    ASSERT_EQ(1, fscrypt_destroy_storage_area(1000, "manutdapp", "manutdstorage"));
    ASSERT_EQ(0, android::vold::pathExists(getStorageAreaPath(1000, "manutdapp",
                                                              "manutdstorage")));
}

}  // namespace android

