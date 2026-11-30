// 测试日志目录回收的判据（票 #387）。
//
// 背景：日志名带进程号是 ctest -j 的必要设计，但 LogRotate 的 maxArchiveLogCount
// 只约束「同一个基名」，每轮进程号不同 ⇒ `sdk/test/log` 只增不减。积到 10,402 个
// 文件 / 1.9 GB 时，`sdk_badinput_rejection_tests` 每次运行多付 36 s，把 60 s
// TIMEOUT 顶穿 —— 用例全过但目标超时（假红）。
//
// 这些用例只碰本文件造的临时目录，不读也不动 cwd 下真实的 `./log`：那是本进程
// 自己正在写的目录，动它会引入与判据无关的耦合。
#include "../fixtures/TempMediaDir.hpp"
#include "../fixtures/TestProcess.hpp"
#include <cstdio>
#include <doctest/doctest.h>
#include <string>
#include <vector>

#ifdef _WIN32
#include <direct.h>
#include <io.h>
#else
#include <unistd.h>
#endif

namespace {

// 远大于 Linux 的 pid_max（2^22）和 Windows 实际 pid 区间 ⇒ 一定没有进程在跑。
const int kFirstDeadPid = 5000000;

std::string logName(int index)
{
    const std::string prefix
        = (index % 2 == 0) ? sb_test::kUnitTestLogPrefix : sb_test::kSuiteLogPrefix;
    char stamp[32];
    std::snprintf(stamp, sizeof(stamp), "20260101_%06d", index);
    return prefix + "_" + std::to_string(kFirstDeadPid + index) + "_" + stamp + "_00000.log";
}

// 名字里带 0001 年的时间戳 ⇒ 同时刻（同秒）按名字排序也排在最前，两种序都判它最旧。
std::string oldestLogName(const std::string &prefix, int pid)
{
    return prefix + "_" + std::to_string(pid) + "_00010101_000000_00000.log";
}

bool exists(const std::string &path)
{
    std::FILE *handle = std::fopen(path.c_str(), "rb");
    if (handle == nullptr) {
        return false;
    }
    std::fclose(handle);
    return true;
}

// 文件或目录是否存在。不能用 fopen 判目录：POSIX 上 fopen 一个目录是成功的。
bool pathExists(const std::string &path)
{
#ifdef _WIN32
    return ::_access(path.c_str(), 0) == 0;
#else
    return ::access(path.c_str(), F_OK) == 0;
#endif
}

bool makeFile(TempMediaDir &dir, const std::string &name)
{
    return dir.write(name, std::vector<char>(1, 'x')) != std::string();
}

bool makeFileAt(const std::string &path)
{
    std::FILE *handle = std::fopen(path.c_str(), "wb");
    if (handle == nullptr) {
        return false;
    }
    std::fclose(handle);
    return true;
}

// 一个一定活着的、且不是本进程的 pid：回收必须放过它。
int otherLivePid()
{
#ifdef _WIN32
    // System：拿得到句柄时退出码是 STILL_ACTIVE，拿不到时是 ACCESS_DENIED，两条都判活着。
    return 4;
#else
    // init / systemd：非 root 下 kill(1, 0) 返回 EPERM，同样判活着。
    return 1;
#endif
}

} // namespace

TEST_SUITE("TestLogHousekeeping")
{
    TEST_CASE("pruneAbandonedLogs keeps only the newest files")
    {
        TempMediaDir dir("log_prune_cap");
        const int total = sb_test::kKeepAbandonedLogFiles + 60;
        std::vector<std::string> names;
        for (int i = 0; i < total; ++i) {
            const std::string name = logName(i);
            REQUIRE(makeFile(dir, name));
            names.push_back(name);
        }

        const int removed = sb_test::pruneAbandonedLogs(dir.dir());

        REQUIRE(removed == total - sb_test::kKeepAbandonedLogFiles);
        const int boundary = total - sb_test::kKeepAbandonedLogFiles;
        // 删的是最旧的一批、留的是最新的一批：边界两侧各验一个，避免「删了 N 个」
        // 靠数目对上、实际删错文件。
        CHECK(!exists(dir.dir() + "/" + names[boundary - 1]));
        CHECK(exists(dir.dir() + "/" + names[boundary]));
        int kept = 0;
        for (size_t i = 0; i < names.size(); ++i) {
            if (exists(dir.dir() + "/" + names[i])) {
                ++kept;
            }
        }
        REQUIRE(kept == sb_test::kKeepAbandonedLogFiles);
    }

    TEST_CASE("pruneAbandonedLogs never touches this process or a live one")
    {
        TempMediaDir dir("log_prune_live");
        // 先造这两个，并给最小的时间戳名字 ⇒ 它们既最旧（按 mtime 与按名字都最旧）。
        // 少了存活性判断时它们会被当成最该删的那批，红色就落在这两条断言上。
        const std::string self
            = oldestLogName(sb_test::kUnitTestLogPrefix, sb_test::processId());
        const std::string live = oldestLogName(sb_test::kSuiteLogPrefix, otherLivePid());
        REQUIRE(makeFile(dir, self));
        REQUIRE(makeFile(dir, live));

        const int dead = 60;
        for (int i = 0; i < dead; ++i) {
            REQUIRE(makeFile(dir, logName(i)));
        }

        const int removed = sb_test::pruneAbandonedLogs(dir.dir());

        CHECK(exists(dir.dir() + "/" + self));
        CHECK(exists(dir.dir() + "/" + live));
        // 只有死进程的 60 个参与回收：留 kKeep 个、删掉多余的部分。
        REQUIRE(removed == dead - sb_test::kKeepAbandonedLogFiles);
    }

    TEST_CASE("pruneAbandonedLogs leaves files it does not own alone")
    {
        TempMediaDir dir("log_prune_foreign");
        const std::string note    = "notes.txt";
        const std::string foreign = "other_tool_5000000_20260101_000000_00000.log";
        REQUIRE(makeFile(dir, note));
        REQUIRE(makeFile(dir, foreign));

        const int dead = sb_test::kKeepAbandonedLogFiles + 60;
        for (int i = 0; i < dead; ++i) {
            REQUIRE(makeFile(dir, logName(i)));
        }

        const int removed = sb_test::pruneAbandonedLogs(dir.dir());

        REQUIRE(removed == dead - sb_test::kKeepAbandonedLogFiles);
        CHECK(exists(dir.dir() + "/" + note));
        CHECK(exists(dir.dir() + "/" + foreign));
    }

    TEST_CASE("pruneAbandonedLogs keeps a small directory intact")
    {
        TempMediaDir dir("log_prune_small");
        const int existing = 5;
        for (int i = 0; i < existing; ++i) {
            REQUIRE(makeFile(dir, logName(i)));
        }

        CHECK(sb_test::pruneAbandonedLogs(dir.dir()) == 0);
        CHECK(sb_test::pruneAbandonedLogs(dir.dir()) == 0); // 幂等

        int kept = 0;
        for (int i = 0; i < existing; ++i) {
            if (exists(dir.dir() + "/" + logName(i))) {
                ++kept;
            }
        }
        REQUIRE(kept == existing);
    }

    TEST_CASE("prepareLogDir creates the directory and tolerates a missing one")
    {
        TempMediaDir dir("log_prune_missing");
        const std::string missing = dir.dir() + "/not_there";

        // 目录不存在：不崩、返回 0，且不新建任何东西。
        CHECK(sb_test::pruneAbandonedLogs(missing) == 0);
        CHECK(!pathExists(missing));

        sb_test::prepareLogDir(missing);
        CHECK(pathExists(missing));

        const std::string probe = missing + "/" + logName(0);
        REQUIRE(makeFileAt(probe));
        CHECK(sb_test::pruneAbandonedLogs(missing) == 0);

        std::remove(probe.c_str());
#ifdef _WIN32
        ::_rmdir(missing.c_str());
#else
        ::rmdir(missing.c_str());
#endif
    }
}
