#include "TestProcess.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <io.h>
#include <windows.h>
#else
#include <dirent.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/types.h>
#endif

namespace sb_test {

const char kUnitTestLogPrefix[] = "unittest";
const char kSuiteLogPrefix[]    = "sdk_test_suite";

namespace {

    struct LogFile {
        std::string name;
        long long stamp; // 最后写入时间，秒（排序用；同秒时退回名字序）
    };

    // 进程还在不在。Windows 用 OpenProcess 而不是「时间阈值」：阈值判不出
    // 一个跑了一小时还活着的测试进程，误删会让它的日志写到已删除的文件上。
    bool isProcessAlive(int pid)
    {
#ifdef _WIN32
        HANDLE handle
            = ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(pid));
        if (handle == nullptr) {
            // 进程号不存在 ⇒ INVALID_PARAMETER；进程活着但不让问 ⇒ ACCESS_DENIED。
            return ::GetLastError() == ERROR_ACCESS_DENIED;
        }
        DWORD exitCode   = 0;
        const bool alive = ::GetExitCodeProcess(handle, &exitCode) != 0 && exitCode == STILL_ACTIVE;
        ::CloseHandle(handle);
        return alive;
#else
        if (pid <= 0) {
            return false;
        }
        if (::kill(static_cast<pid_t>(pid), 0) == 0) {
            return true;
        }
        return errno == EPERM; // 进程存在，只是不归我们管
#endif
    }

    std::vector<LogFile> listLogFiles(const std::string &dir)
    {
        std::vector<LogFile> files;
#ifdef _WIN32
        const std::string pattern = dir + "/*.log";
        struct _finddata_t entry;
        const intptr_t handle = ::_findfirst(pattern.c_str(), &entry);
        if (handle == -1) {
            return files;
        }
        do {
            if ((entry.attrib & _A_SUBDIR) != 0) {
                continue;
            }
            LogFile file;
            file.name  = entry.name;
            file.stamp = static_cast<long long>(entry.time_write);
            files.push_back(file);
        } while (::_findnext(handle, &entry) == 0);
        ::_findclose(handle);
#else
        DIR *handle = ::opendir(dir.c_str());
        if (handle == nullptr) {
            return files;
        }
        while (struct dirent *entry = ::readdir(handle)) {
            const std::string name = entry->d_name;
            if (name.size() <= 4 || name.compare(name.size() - 4, 4, ".log") != 0) {
                continue;
            }
            struct stat info;
            if (::stat((dir + "/" + name).c_str(), &info) != 0 || !S_ISREG(info.st_mode)) {
                continue;
            }
            LogFile file;
            file.name  = name;
            file.stamp = static_cast<long long>(info.st_mtime);
            files.push_back(file);
        }
        ::closedir(handle);
#endif
        return files;
    }

    // `<prefix>_<进程号>_...` → 进程号。前缀不匹配、数字段缺失或后面不是分隔符
    // 一律返回 -1（= 外来文件，不参与回收）。
    int parsePid(const std::string &name, const std::string &prefix)
    {
        const std::string head = prefix + "_";
        if (name.size() <= head.size() || name.compare(0, head.size(), head) != 0) {
            return -1;
        }
        int pid  = 0;
        size_t i = head.size();
        while (i < name.size() && name[i] >= '0' && name[i] <= '9') {
            pid = pid * 10 + (name[i] - '0');
            if (pid > 100000000) { // 防御畸形名字，正常 Linux pid 上限是 2^22
                return -1;
            }
            ++i;
        }
        if (i == head.size()) {
            return -1;
        }
        if (i < name.size() && name[i] != '_') {
            return -1;
        }
        return pid;
    }

    int ownerPid(const std::string &name)
    {
        int pid = parsePid(name, kUnitTestLogPrefix);
        if (pid < 0) {
            pid = parsePid(name, kSuiteLogPrefix);
        }
        return pid;
    }

    bool olderFirst(const LogFile &lhs, const LogFile &rhs)
    {
        if (lhs.stamp != rhs.stamp) {
            return lhs.stamp < rhs.stamp;
        }
        return lhs.name < rhs.name;
    }

} // namespace

int pruneAbandonedLogs(const std::string &dir)
{
    const std::vector<LogFile> all = listLogFiles(dir);
    const int self                 = processId();
    std::vector<LogFile> abandoned;
    for (size_t i = 0; i < all.size(); ++i) {
        const int pid = ownerPid(all[i].name);
        if (pid <= 0 || pid == self) {
            continue; // 外来文件，或本进程自己的日志
        }
        if (isProcessAlive(pid)) {
            continue; // 正在并发跑的兄弟进程
        }
        abandoned.push_back(all[i]);
    }
    const int surplus = static_cast<int>(abandoned.size()) - kKeepAbandonedLogFiles;
    if (surplus <= 0) {
        return 0; // 没超上界：一个也不删，最近几轮的失败现场要留着
    }
    std::sort(abandoned.begin(), abandoned.end(), olderFirst);
    const size_t removeCount = static_cast<size_t>(surplus);
    int removed              = 0;
    for (size_t i = 0; i < removeCount; ++i) {
        // 删不掉（被占用 / 已被兄弟进程删掉）不算错：回收只是为了本地目录有界，
        // 不构成任何判据，失败时下一轮还会再试。
        if (std::remove((dir + "/" + abandoned[i].name).c_str()) == 0) {
            ++removed;
        }
    }
    return removed;
}

void prepareLogDir(const std::string &dir)
{
    ensureDirectory(dir);
    pruneAbandonedLogs(dir);
}

} // namespace sb_test
