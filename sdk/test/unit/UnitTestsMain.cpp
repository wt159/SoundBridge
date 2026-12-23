#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <LogWrapper.h>
// LogWrapper.h 定义了 `#define CHECK(x) assert(x)`；doctest.h 的同名宏会在其后触发
// `"CHECK" redefined` 告警（-Werror 下即构建失败）。测试入口不需要 LogWrapper 的 CHECK，
// 先撤掉再 include doctest；不改第三方 doctest.h，也不改 LogWrapper.h。
#undef CHECK
#include <TestProcess.hpp>
#include <doctest/doctest.h>
#include <string>

struct LogInit {
    LogInit()
    {
        constexpr int k10MBInBytes = 10 * 1024 * 1024;
        constexpr int k20InCounts  = 20;
        std::string logDir         = "./log";
        // 文件名带进程号：ctest -j 下多个 UnitTests 进程共用 ./log，
        // 秒级时间戳文件名会在同一秒启动时撞车（见 fixtures/TestProcess.hpp）。
        std::string logFileName    = "unittest_" + std::to_string(sb_test::processId());
        // prepareLogDir = 建目录 + 回收上一轮遗留的日志（#387）。
        sb_test::prepareLogDir(logDir);
        LogWrapper::getInstanceInitialize(logDir, logFileName, k10MBInBytes, k20InCounts);
    }
};

static LogInit g_logInit;
