/*
 * Copyright (C) 2008 The Android Open Source Project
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

#include <stdio.h>
#include <unistd.h>
#include <errno.h>
#include <string.h>
#include <fcntl.h>
#include <dirent.h>
#include <ctype.h>
#include <pwd.h>
#include <stdlib.h>
#include <poll.h>
#include <sys/stat.h>
#include <signal.h>

#define LOG_TAG "ProcessKiller"

#include <android-base/file.h>
#include <android-base/stringprintf.h>
#include <android-base/logging.h>
#include <cutils/log.h>

#include <vector>
#include <android-base/strings.h>
#include <sys/mount.h>
#include <sys/wait.h>

#include "Process.h"

using android::base::ReadFileToString;
using android::base::StringPrintf;

int Process::readSymLink(const char *path, char *link, size_t max) {
    struct stat s;
    int length;

    if (lstat(path, &s) < 0)
        return 0;
    if ((s.st_mode & S_IFMT) != S_IFLNK)
        return 0;

    // we have a symlink
    length = readlink(path, link, max- 1);
    if (length <= 0)
        return 0;
    link[length] = 0;
    return 1;
}

int Process::pathMatchesMountPoint(const char* path, const char* mountPoint) {
    int length = strlen(mountPoint);
    if (length > 1 && strncmp(path, mountPoint, length) == 0) {
        // we need to do extra checking if mountPoint does not end in a '/'
        if (mountPoint[length - 1] == '/')
            return 1;
        // if mountPoint does not have a trailing slash, we need to make sure
        // there is one in the path to avoid partial matches.
        return (path[length] == 0 || path[length] == '/');
    }
    
    return 0;
}

void Process::getProcessName(int pid, std::string& out_name) {
    if (!ReadFileToString(StringPrintf("/proc/%d/cmdline", pid), &out_name)) {
        out_name = "???";
    }
}

int Process::checkFileDescriptorSymLinks(int pid, const char *mountPoint) {
    return checkFileDescriptorSymLinks(pid, mountPoint, NULL, 0);
}

int Process::checkFileDescriptorSymLinks(int pid, const char *mountPoint, char *openFilename, size_t max) {


    // compute path to process's directory of open files
    char    path[PATH_MAX];
    snprintf(path, sizeof(path), "/proc/%d/fd", pid);
    DIR *dir = opendir(path);
    if (!dir)
        return 0;

    // remember length of the path
    int parent_length = strlen(path);
    // append a trailing '/'
    path[parent_length++] = '/';

    struct dirent* de;
    while ((de = readdir(dir))) {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")
                || strlen(de->d_name) + parent_length + 1 >= PATH_MAX)
            continue;
        
        // append the file name, after truncating to parent directory
        path[parent_length] = 0;
        strlcat(path, de->d_name, PATH_MAX);

        char link[PATH_MAX];

        if (readSymLink(path, link, sizeof(link)) && pathMatchesMountPoint(link, mountPoint)) {
            if (openFilename) {
                memset(openFilename, 0, max);
                strlcpy(openFilename, link, max);
            }
            closedir(dir);
            return 1;
        }
    }

    closedir(dir);
    return 0;
}

int Process::checkFileMaps(int pid, const char *mountPoint) {
    return checkFileMaps(pid, mountPoint, NULL, 0);
}

int Process::checkFileMaps(int pid, const char *mountPoint, char *openFilename, size_t max) {
    FILE *file;
    char buffer[PATH_MAX + 100];

    snprintf(buffer, sizeof(buffer), "/proc/%d/maps", pid);
    file = fopen(buffer, "re");
    if (!file)
        return 0;
    
    while (fgets(buffer, sizeof(buffer), file)) {
        // skip to the path
        const char* path = strchr(buffer, '/');
        if (path && pathMatchesMountPoint(path, mountPoint)) {
            if (openFilename) {
                memset(openFilename, 0, max);
                strlcpy(openFilename, path, max);
            }
            fclose(file);
            return 1;
        }
    }
    
    fclose(file);
    return 0;
}

int Process::checkSymLink(int pid, const char *mountPoint, const char *name) {
    char    path[PATH_MAX];
    char    link[PATH_MAX];

    snprintf(path, sizeof(path), "/proc/%d/%s", pid, name);
    if (readSymLink(path, link, sizeof(link)) && pathMatchesMountPoint(link, mountPoint)) 
        return 1;
    return 0;
}

static int SaneReadLinkAt(int dirfd, const char* path, char* buf, size_t bufsiz) {
    ssize_t len = readlinkat(dirfd, path, buf, bufsiz);
    if (len < 0 || len == (ssize_t) bufsiz) {
        return -1;
    } else {
        buf[len] = '\0';
        return 0;
    }
}

int Process::handleBusyMount(int dfd, int pid, const char *rootns,
    const char *cmdline, const char *mountpoint, int signal) {
    std::string path = std::to_string(pid) + "/mounts";
    // The process could end during traversing
    int fd = openat(dfd, path.c_str(), O_RDONLY);
    if (fd < 0)
        return -1;

    // Read & check if the process has the specific mount
    std::string mounts;
    int err = !android::base::ReadFdToString(fd, &mounts);
    close(fd);
    if (err) {
        SLOGE("Failed to read /proc/%d/mounts: %s", pid, strerror(errno));
        return -1;
    }

    bool skip = true;
    for(const auto &mnt : android::base::Split(mounts, "\n")) {
        if (android::base::Split(mnt, " ")[1] == mountpoint) {
            skip = false;
            break;
        }
    }

    if (skip)
        return -1;

    path = std::to_string(pid) + "/ns/mnt";
    // We purposefully leave the namespace open across the fork
    fd = openat(dfd, path.c_str(), O_RDONLY);
    if (fd < 0)
        return -1;

    SLOGD("Process %s (%d) has the mount %s", cmdline, pid, mountpoint);

    pid_t child;
    if (!(child = fork())) {
        if (setns(fd, CLONE_NEWNS) != 0)
            SLOGE("Failed to setns for %d : %s", pid, strerror(errno));
        else if (umount2(mountpoint, UMOUNT_NOFOLLOW) &&
            errno != EINVAL && errno != ENOENT)
            SLOGE("Failed to umount %s for %s (%d) : %s", mountpoint,
                cmdline, pid, strerror(errno));
        else {
            SLOGI("Successfully umount %s for %s (%d)", mountpoint, cmdline, pid);
            _exit(0);
        }

        char openfile[PATH_MAX];
        if (checkFileDescriptorSymLinks(pid, mountpoint, openfile, sizeof(openfile)))
            SLOGE("Process %s (%d) has open file %s", cmdline, pid, openfile);
        else if (checkFileMaps(pid, mountpoint, openfile, sizeof(openfile)))
            SLOGE("Process %s (%d) has open filemap for %s", cmdline, pid, openfile);
        else if (checkSymLink(pid, mountpoint, "cwd"))
            SLOGE("Process %s (%d) has cwd within %s", cmdline, pid, mountpoint);
        else if (checkSymLink(pid, mountpoint, "root"))
            SLOGE("Process %s (%d) has chroot within %s", cmdline, pid, mountpoint);
        else if (checkSymLink(pid, mountpoint, "exe"))
            SLOGE("Process %s (%d) has executable path within %s", cmdline, pid, mountpoint);
        else do {
            char ns[PATH_MAX];
            if (SaneReadLinkAt(dfd, path.c_str(), ns, PATH_MAX) == -1)
                SLOGW("Failed to read namespace for %s (%d) : %s", cmdline, pid, strerror(errno));
            else if (strcmp(rootns, ns)) {
                SLOGE("Process %s (%d) has busy mount %s", cmdline, pid, mountpoint);
                break;
            } else
                SLOGE("Process %s (%d) is skipped due to root namespace", cmdline, pid);
            _exit(0);
        } while(0);

        // send the signal immediately in order to save the total time
        if (signal) {
             SLOGW("Sending %s to process %d", strsignal(signal), pid);
             kill(pid, signal);
        }
        _exit(1);
    }
    close(fd);

    return child;
}


int Process::getPid(const char *s) {
    int result = 0;
    while (*s) {
        if (!isdigit(*s)) return -1;
        result = 10 * result + (*s++ - '0');
    }
    return result;
}

extern "C" void vold_killProcessesWithOpenFiles(const char *path, int signal) {
	Process::killProcessesWithOpenFiles(path, signal);
}

/*
 * Hunt down processes that have files open at the given mount point.
 */
int Process::killProcessesWithOpenFiles(const char *path, int signal) {
    int count = 0;
    DIR* dir;
    struct dirent* de;
    char rootns[PATH_MAX];
    std::vector<int> childs;

    if (!(dir = opendir("/proc"))) {
        SLOGE("opendir failed (%s)", strerror(errno));
        return count;
    }

    // Figure out root namespace to compare against below
    if (SaneReadLinkAt(dirfd(dir), "1/ns/mnt", rootns, PATH_MAX) == -1) {
        SLOGE("Failed to readlink root namespace: %s", strerror(errno));
        closedir(dir);
        return count;
    }

    SLOGD("Kill process opening %s", path);
    while ((de = readdir(dir))) {
        int pid = getPid(de->d_name);
        if (pid == -1)
            continue;

        std::string name;
        getProcessName(pid, name);

        // let's skip all kernel threads since it cannot be killed
        if (name.empty())
            continue;

        int child = handleBusyMount(dirfd(dir), pid, rootns, name.c_str(), path, signal);
        if (child >= 0)
            childs.push_back(child);
    }
    closedir(dir);

    for(const auto &child : childs) {
        int status;

        // Wait until current umount process ends
        TEMP_FAILURE_RETRY(waitpid(child, &status, 0));
        count += !!status;
    }
    return count;
}
