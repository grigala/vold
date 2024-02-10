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

/*
 * Tool to create a directory with the right SELinux context applied, or
 * apply the context if it's absent. Also fixes mode, uid, gid.
 */

#include <iostream>
#include <string>
#include <vector>

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/types.h>

#include <android-base/logging.h>
#include <android-base/scopeguard.h>

#include <cutils/fs.h>
#include <selinux/android.h>

#include "Utils.h"
#include "android/os/IVold.h"

#include <private/android_filesystem_config.h>

static void usage(const char* progname) {
    std::cerr << "Usage: " << progname <<
                " [ prepare | destroy ] <volume_uuid> <user_id> <flags>"
              << "\nOr:\n " << progname <<
                " delete_storage_area_dir <storage_area_name> <user_id>"
              << "\nOr:\n " << progname <<
                "[ make_storage_area_dir | lchown_storage_area_dir ] "
              << "<storage_area_name> <user_id> <uid>"
              << std::endl;
    exit(-1);
}

static bool small_int(const std::string& s) {
    return !s.empty() && s.size() < 7 && s.find_first_not_of("0123456789") == std::string::npos;
}

static bool valid_uuid(const std::string& s) {
    return s.size() < 40 && s.find_first_not_of("0123456789abcdefABCDEF-_") == std::string::npos;
}

// storage area names need to have only alphanumeric or - or _ characters
// `vold_prepare_subdirs` receives `pkgName/storageAreaName`
// so we make sure the string received is a path of this form
static bool valid_pkg_dir_storage_area(const std::string& s) {
    auto is_valid_char_for_storage_area_name = [](char c) {
        return isalnum(c) || c == '_' || c == '-';
    };
    auto slash_ind = s.find_first_of("/");
    if (slash_ind == std::string::npos || slash_ind != s.find_last_of("/")) {
    	return false;
    }
    // TODO should we validate the package name too?
    auto _pkg_area_name = s.substr(0, slash_ind);
    auto storage_area_name = s.substr(slash_ind + 1);
    for(const char& c: storage_area_name) {
        if (!is_valid_char_for_storage_area_name(c)) {
            return false;
        }
    }
    return true;
}

static bool directory_exists(const std::string& dir_path) {
    // code partially taken from tools/hidl/main.cpp for fileExists
    struct stat buf;
    if (stat(dir_path.c_str(), &buf) != 0) {
        return false;
    }
    return S_ISDIR(buf.st_mode);
}

static bool prepare_dir_for_user(struct selabel_handle* sehandle, mode_t mode, uid_t uid, gid_t gid,
                                 const std::string& path, uid_t user_id) {
    auto clearfscreatecon = android::base::make_scope_guard([] { setfscreatecon(nullptr); });
    auto secontext = std::unique_ptr<char, void (*)(char*)>(nullptr, freecon);
    char* tmp_secontext;

    if (selabel_lookup(sehandle, &tmp_secontext, path.c_str(), S_IFDIR) == 0) {
        secontext.reset(tmp_secontext);
        if (user_id != (uid_t)-1) {
            if (selinux_android_context_with_level(secontext.get(), &tmp_secontext, user_id,
                                                   (uid_t)-1) != 0) {
                PLOG(ERROR) << "Unable to create context with level for: " << path;
                return false;
            }
            secontext.reset(tmp_secontext);
        }
        if (setfscreatecon(secontext.get()) != 0) {
            LOG(ERROR) << "Failed to setfscreatecon for directory " << path;
            return false;
        }
    } else if (errno == ENOENT) {
        LOG(DEBUG) << "No selabel defined for directory " << path;
    } else {
        PLOG(ERROR) << "Failed to look up selabel for directory " << path;
        return false;
    }

    LOG(DEBUG) << "Setting up mode " << std::oct << mode << std::dec << " uid " << uid << " gid "
               << gid << " context " << (secontext ? secontext.get() : "null")
               << " on path: " << path;
    if (fs_prepare_dir(path.c_str(), mode, uid, gid) != 0) {
        return false;
    }
    if (secontext) {
        char* tmp_oldsecontext = nullptr;
        if (lgetfilecon(path.c_str(), &tmp_oldsecontext) < 0) {
            PLOG(ERROR) << "Unable to read secontext for: " << path;
            return false;
        }
        auto oldsecontext = std::unique_ptr<char, void (*)(char*)>(tmp_oldsecontext, freecon);
        if (strcmp(secontext.get(), oldsecontext.get()) != 0) {
            LOG(INFO) << "Relabelling from " << ((char*)oldsecontext.get()) << " to "
                      << ((char*)secontext.get()) << ": " << path;
            if (lsetfilecon(path.c_str(), secontext.get()) != 0) {
                PLOG(ERROR) << "Relabelling failed for: " << path;
                return false;
            }
        }
    }
    return true;
}

static bool prepare_dir(struct selabel_handle* sehandle, mode_t mode, uid_t uid, gid_t gid,
                        const std::string& path) {
    return prepare_dir_for_user(sehandle, mode, uid, gid, path, (uid_t)-1);
}

static bool rmrf_contents(const std::string& path) {
    auto dirp = std::unique_ptr<DIR, int (*)(DIR*)>(opendir(path.c_str()), closedir);
    if (!dirp) {
        if (errno == ENOENT) {
            return true;
        }
        PLOG(ERROR) << "Unable to open directory: " << path;
        return false;
    }
    bool res = true;
    for (;;) {
        errno = 0;
        auto const entry = readdir(dirp.get());
        if (!entry) {
            if (errno) {
                PLOG(ERROR) << "readdir failed on: " << path;
                return false;
            }
            return res;
        }
        if (entry->d_name[0] == '.') continue;
        auto subdir = path + "/" + entry->d_name;
        if (0 !=
            android::vold::ForkExecvp(std::vector<std::string>{"/system/bin/rm", "-rf", subdir})) {
            LOG(ERROR) << "rm -rf failed on " << subdir;
            res = false;
        }
    }
}

static bool prepare_apex_subdirs(struct selabel_handle* sehandle, const std::string& path) {
    if (!prepare_dir(sehandle, 0711, 0, 0, path + "/apexdata")) return false;

    // Since vold/vold_prepare_subdirs run in the bootstrap mount namespace
    // we can't get the full list of APEXes by scanning /apex directory.
    // Instead, we can look up /data/misc/apexdata for the list of APEXes,
    // which is populated during `perform_apex_config` in init.
    // Note: `init_user0` should be invoked after `perform_apex_config`.
    auto dirp = std::unique_ptr<DIR, int (*)(DIR*)>(opendir("/data/misc/apexdata"), closedir);
    if (!dirp) {
        PLOG(ERROR) << "Unable to open apex directory";
        return false;
    }
    struct dirent* entry;
    while ((entry = readdir(dirp.get())) != nullptr) {
        if (entry->d_type != DT_DIR) continue;

        const char* name = entry->d_name;
        // skip any starting with "."
        if (name[0] == '.') continue;

        if (!prepare_dir(sehandle, 0771, AID_ROOT, AID_SYSTEM, path + "/apexdata/" + name)) {
            return false;
        }
    }
    return true;
}

static bool prepare_subdirs(const std::string& volume_uuid, int user_id, int flags) {
    struct selabel_handle* sehandle = selinux_android_file_context_handle();
    if (!sehandle) {
        LOG(ERROR) << "Failed to get SELinux file contexts handle";
        return false;
    }

    if (flags & android::os::IVold::STORAGE_FLAG_DE) {
        auto user_de_path = android::vold::BuildDataUserDePath(volume_uuid, user_id);
        if (!prepare_dir_for_user(sehandle, 0771, AID_SYSTEM, AID_SYSTEM, user_de_path, user_id)) {
            return false;
        }

        auto misc_de_path = android::vold::BuildDataMiscDePath(volume_uuid, user_id);
        if (!prepare_dir_for_user(sehandle, 0771, AID_SYSTEM, AID_SYSTEM,
                                  misc_de_path + "/sdksandbox", user_id)) {
            return false;
        }

        if (volume_uuid.empty()) {
            if (!prepare_dir(sehandle, 0700, 0, 0, misc_de_path + "/vold")) return false;
            if (!prepare_dir(sehandle, 0700, 0, 0, misc_de_path + "/storaged")) return false;
            if (!prepare_dir(sehandle, 0700, 0, 0, misc_de_path + "/rollback")) return false;
            // TODO: Return false if this returns false once sure this should succeed.
            prepare_dir(sehandle, 0700, 0, 0, misc_de_path + "/apexrollback");
            prepare_apex_subdirs(sehandle, misc_de_path);

            auto profiles_de_path = android::vold::BuildDataProfilesDePath(user_id);
            if (!prepare_dir_for_user(sehandle, 0771, AID_SYSTEM, AID_SYSTEM, profiles_de_path,
                                      user_id)) {
                return false;
            }

            auto vendor_de_path = android::vold::BuildDataVendorDePath(user_id);
            if (!prepare_dir(sehandle, 0700, AID_SYSTEM, AID_SYSTEM, vendor_de_path + "/fpdata")) {
                return false;
            }
            auto facedata_path = vendor_de_path + "/facedata";
            if (!prepare_dir(sehandle, 0700, AID_SYSTEM, AID_SYSTEM, facedata_path)) {
                return false;
            }
        }
    }
    if (flags & android::os::IVold::STORAGE_FLAG_CE) {
        auto user_ce_path = android::vold::BuildDataUserCePath(volume_uuid, user_id);
        if (!prepare_dir_for_user(sehandle, 0771, AID_SYSTEM, AID_SYSTEM, user_ce_path, user_id)) {
            return false;
        }

        auto misc_ce_path = android::vold::BuildDataMiscCePath(volume_uuid, user_id);
        if (!prepare_dir_for_user(sehandle, 0771, AID_SYSTEM, AID_SYSTEM,
                                  misc_ce_path + "/sdksandbox", user_id)) {
            return false;
        }

        if (volume_uuid.empty()) {
            auto storage_area_path = android::vold::BuildDataStorageAreaPath(user_id);
            if (!prepare_dir_for_user(sehandle, 0771, AID_SYSTEM, AID_SYSTEM, storage_area_path,
                                      user_id)) {
                return false;
            }
            if (!prepare_dir(sehandle, 0700, 0, 0, misc_ce_path + "/vold")) return false;
            if (!prepare_dir(sehandle, 0700, 0, 0, misc_ce_path + "/storaged")) return false;
            if (!prepare_dir(sehandle, 0700, 0, 0, misc_ce_path + "/rollback")) return false;
            // TODO: Return false if this returns false once sure this should succeed.
            prepare_dir(sehandle, 0700, 0, 0, misc_ce_path + "/apexrollback");
            prepare_apex_subdirs(sehandle, misc_ce_path);
            // Give gmscore (who runs in cache group) access to the checkin directory. Also provide
            // the user id to set the correct selinux mls_level.
            if (!prepare_dir_for_user(sehandle, 0770, AID_SYSTEM, AID_CACHE,
                                      misc_ce_path + "/checkin", user_id)) {
                // TODO(b/203742483) the checkin directory was created with the wrong permission &
                // context. Delete the directory to get these devices out of the bad state. Revert
                // the change once the droidfood population is on newer build.
                LOG(INFO) << "Failed to prepare the checkin directory, deleting for recreation";
                android::vold::DeleteDirContentsAndDir(misc_ce_path + "/checkin");
                if (!prepare_dir_for_user(sehandle, 0770, AID_SYSTEM, AID_CACHE,
                                          misc_ce_path + "/checkin", user_id)) {
                    return false;
                }
            }

            auto system_ce_path = android::vold::BuildDataSystemCePath(user_id);
            if (!prepare_dir(sehandle, 0700, AID_SYSTEM, AID_SYSTEM, system_ce_path + "/backup")) {
                return false;
            }
            if (!prepare_dir(sehandle, 0700, AID_SYSTEM, AID_SYSTEM,
                             system_ce_path + "/backup_stage")) {
                return false;
            }
            auto vendor_ce_path = android::vold::BuildDataVendorCePath(user_id);
            auto facedata_path = vendor_ce_path + "/facedata";
            if (!prepare_dir(sehandle, 0700, AID_SYSTEM, AID_SYSTEM, facedata_path)) {
                return false;
            }
        }
    }
    return true;
}

static bool destroy_subdirs(const std::string& volume_uuid, int user_id, int flags) {
    bool res = true;
    if (flags & android::os::IVold::STORAGE_FLAG_CE) {
        auto misc_ce_path = android::vold::BuildDataMiscCePath(volume_uuid, user_id);
        res &= rmrf_contents(misc_ce_path);

        if (volume_uuid.empty()) {
            auto vendor_ce_path = android::vold::BuildDataVendorCePath(user_id);
            res &= rmrf_contents(vendor_ce_path);
        }
    }
    if (flags & android::os::IVold::STORAGE_FLAG_DE) {
        auto misc_de_path = android::vold::BuildDataMiscDePath(volume_uuid, user_id);
        res &= rmrf_contents(misc_de_path);

        if (volume_uuid.empty()) {
            auto vendor_de_path = android::vold::BuildDataVendorDePath(user_id);
            res &= rmrf_contents(vendor_de_path);
        }
    }
    return res;
}

// copied from system/core/init/selinux.cpp
int SelinuxKlogCallback(int _type, const char* fmt, ...) {
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    int length_written = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (length_written <= 0) {
        return 0;
    }
    // libselinux log messages usually contain a new line character, while
    // Android LOG() does not expect it. Remove it to avoid empty lines in
    // the log buffers.
    size_t str_len = strlen(buf);
    if (buf[str_len - 1] == '\n') {
        buf[str_len - 1] = '\0';
    }
    // modification for vold_prepare_subdirs
    // just print it with plog
    PLOG(DEBUG) << buf;
    return 0;
}

// copied from system/core/init/selinux.cpp
void SelinuxSetupKernelLogging() {
    selinux_callback cb;
    cb.func_log = SelinuxKlogCallback;
    selinux_set_callback(SELINUX_CB_LOG, cb);
}


// create a storage area of a specified name, for a package
static bool make_storage_area_dir(int user_id, const std::string& pkg_dir_storage_area, int uid) {
    auto user_dir_of_storage_areas = android::vold::BuildDataStorageAreaPath(user_id);
    auto storage_area_directory_path = user_dir_of_storage_areas + "/" + pkg_dir_storage_area;
    if (!directory_exists(user_dir_of_storage_areas)) {
        PLOG(ERROR) << "make_storage_area_dir: user's directory of storage areas " <<
                    user_dir_of_storage_areas << " is not an existing directory";
        return false;
    }

    if (mkdir(storage_area_directory_path.c_str(), 0700) != 0 && errno != EEXIST) {
        PLOG(ERROR) << "Unable to create storage area directory " << storage_area_directory_path;
        return false;
    }
    LOG(VERBOSE) << "Success in vold_prepare_subdirs make_storage_area_dir: mkdir on " <<
                storage_area_directory_path;

    // get the current se context
    char* oldsecontext_c = nullptr;
    if (lgetfilecon(storage_area_directory_path.c_str(), &oldsecontext_c) < 0) {
        PLOG(ERROR) << "Unable to read secontext for: " << storage_area_directory_path;
    }
    std::string oldsecontext = oldsecontext_c;
    // update the context to tag it as a pkg directory of storage areas
    // the context should look like: u:object_r:<current type>:...
    // so, we split the string on ":" and replace the third string with the storage area dir type
    int num_colons = 0;
    size_t start_pos = 0;
    while (num_colons < 2) {
        ++start_pos;
        start_pos = oldsecontext.find(":", start_pos);
        if(start_pos == std::string::npos) {
            PLOG(ERROR) << "Malformed context: " << oldsecontext 
                        << " for storage area dir: " << storage_area_directory_path;
            return false;
        }
        ++num_colons;
    }
    size_t end_pos = oldsecontext.find(":", start_pos + 1);
    if(end_pos == std::string::npos) {
        PLOG(ERROR) << "Malformed context: " << oldsecontext 
                    << " for storage area dir: " << storage_area_directory_path;
        return false;
    }
    std::string newsecontext = oldsecontext.substr(0, start_pos) 
            + ":storage_area_app_data_file" + oldsecontext.substr(end_pos);
    if (lsetfilecon(storage_area_directory_path.c_str(), newsecontext.c_str()) < 0) {
        PLOG(ERROR) << "Failed to lsetfilecon for pkgdir of storage areas: " << newsecontext 
                    << " for path: " + storage_area_directory_path;
        return false;
    }
    return true;
}

// lchown a storage area of a specified name, for a user, with uid
static bool lchown_storage_area_dir(int user_id, const std::string& pkg_dir_storage_area, int uid) {
    auto user_dir_of_storage_areas = android::vold::BuildDataStorageAreaPath(user_id);
    auto storage_area_directory_path = user_dir_of_storage_areas + "/" + pkg_dir_storage_area;
    if (!directory_exists(storage_area_directory_path)) {
        PLOG(ERROR) << "lchown_storage_area_dir: storage area " << storage_area_directory_path <<
                    " is not an existing directory";
        return false;
    }

    if (lchown(storage_area_directory_path.c_str(), uid, uid) != 0) {
        PLOG(ERROR) << "Unable to lchown storage area directory " << storage_area_directory_path;
        return false;
    }
    LOG(VERBOSE) << "Success in vold_prepare_subdirs lchown_storage_area: lchown on " <<
                storage_area_directory_path << " for uid " << uid;
    return true;
}

// delete a storage area of a specified name, for a user (its contents must have already been deleted
// by the storage manager)
static bool delete_storage_area_dir(int user_id, const std::string& pkg_dir_storage_area) {
    auto user_dir_of_storage_areas = android::vold::BuildDataStorageAreaPath(user_id);
    auto storage_area_directory_path = user_dir_of_storage_areas + "/" + pkg_dir_storage_area;
    if (!directory_exists(storage_area_directory_path)) {
        PLOG(ERROR) << "delete_storage_area_dir: storage area " << storage_area_directory_path <<
                    " is not an existing directory";
        return false;
    }

    // if (!rmrf_contents(storage_area_directory_path)) {
    //     PLOG(ERROR) << "Unable to delete contents of storage area directory " <<
    //                 storage_area_directory_path;
    //     return false;
    // }
    // delete the empty directory -- directory contents should be removed already (by StorageManager)
    // code taken from vold's Utils.cpp DeleteDirContentsAndDir
    if (TEMP_FAILURE_RETRY(rmdir(storage_area_directory_path.c_str())) < 0 && errno != ENOENT) {
        PLOG(ERROR) << "vold_prepare_subdirs: delete_storage_area: rmdir failed on " <<
                    storage_area_directory_path;
        return false;
    }
    LOG(VERBOSE) << "Success in vold_prepare_subdirs delete_storage_area: rmdir on " <<
                storage_area_directory_path;
    return true;
}

int main(int argc, const char* const argv[]) {
    android::base::InitLogging(const_cast<char**>(argv));
    std::vector<std::string> args(argv + 1, argv + argc);
    // setup selinux logging so we can see prints
    // from vold_prepare_subdirs calls to selinux functions
    SelinuxSetupKernelLogging();

    int user_id = std::atoi(args[2].c_str());
    if (args[0] == "prepare") {
        auto volume_uuid = args[1];
        if (!valid_uuid(volume_uuid) || args.size() != 4) {
            usage(argv[0]);
            return -1;
        }
        int flags = std::atoi(args[3].c_str());
        if (!prepare_subdirs(volume_uuid, user_id, flags)) return -1;
    } else if (args[0] == "destroy") {
        auto volume_uuid = args[1];
        if (!valid_uuid(volume_uuid) || args.size() != 4) {
            usage(argv[0]);
            return -1;
        }
        int flags = std::atoi(args[3].c_str());
        if (!destroy_subdirs(volume_uuid, user_id, flags)) return -1;
    } else if (args[0] == "make_storage_area_dir") {
        auto pkg_dir_storage_area = args[1];
        if (!valid_pkg_dir_storage_area(pkg_dir_storage_area) || args.size() != 4) {
            usage(argv[0]);
            return -1;
        }
        int uid = std::atoi(args[3].c_str());
        if (!make_storage_area_dir(user_id, pkg_dir_storage_area, uid)) return -1;
    } else if (args[0] == "lchown_storage_area_dir") {
        auto pkg_dir_storage_area = args[1];
        if (!valid_pkg_dir_storage_area(pkg_dir_storage_area) || args.size() != 4) {
            usage(argv[0]);
            return -1;
        }
        if (!small_int(args[3])) {
            usage(argv[0]);
            return -1;
        }
        int uid = std::atoi(args[3].c_str());
        if (!lchown_storage_area_dir(user_id, pkg_dir_storage_area, uid)) return -1;
    } else if (args[0] == "delete_storage_area_dir") {
        auto pkg_dir_storage_area = args[1];
        if (!valid_pkg_dir_storage_area(pkg_dir_storage_area) || args.size() != 3) {
            usage(argv[0]);
            return -1;
        }
        if (!delete_storage_area_dir(user_id, pkg_dir_storage_area)) return -1;
    } else {
        usage(argv[0]);
        return -1;
    }
    return 0;
}
