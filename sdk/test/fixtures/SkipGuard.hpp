#pragma once

// 显式跳过：素材缺失 / 设备打不开时，用例必须走这条路径 —— 本地打印原因并计入
// skipped，CI 里直接判失败。
//
// 历史：issue #72「顺带清理」把裸 return 换成这套机制，但只落在
// `unit/test_player_integration.cpp` 一个文件里；#340 盘点发现全仓还有 141 处
// 「守卫 + 静默返回」，于是由 #351 提取到公共头（见 `doc/test-integrity-spec.md`
// §4.1）。裸 return 让绿色用例里藏着一批什么都没验证的路径，本头的作用就是让
// 「跳过」在 CI 上不可静默。
//
// C++11 约束：计数据用函数内静态（inline 函数的函数局部静态在程序内唯一），
// 不能用 inline 变量 —— 那是 C++17 才有的。

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include <doctest/doctest.h>

inline int &skipCounterRef()
{
    static int count = 0;
    return count;
}

inline int skippedCount()
{
    return skipCounterRef();
}

// 只认环境变量 CI ∈ {true, 1}：CI 上跳过等于失败，本地只打日志。
inline bool ciStrict()
{
    const char *ci = std::getenv("CI");
    return ci != nullptr && (std::strcmp(ci, "true") == 0 || std::strcmp(ci, "1") == 0);
}

// 多目标 / 多 TU 都会注册 atexit（头文件里的注册器落在匿名命名空间，每个 TU 一份），
// 用函数内静态保证只打印一行。
inline void printSkipSummary()
{
    static bool printed = false;
    if (printed)
        return;
    printed = true;
    std::printf("skipped=%d\n", skippedCount());
}

// reason 必须写清「哪个 fixture / 哪个能力」，否则 CI 红了也看不出缺什么。
inline void skipCase(const char *reason)
{
    std::printf("SKIP: %s\n", reason);
    ++skipCounterRef();
    if (ciStrict()) {
        // reason 必须先转 std::string：实测直接写 "..." << reason 打印出来的是指针
        // 地址（0x...），而不是原因文本 —— 这条路径只在 CI 上走，不做实证就等于没消息。
        FAIL_CHECK("skip not allowed in CI: " << std::string(reason));
    }
}

namespace {

struct SkipSummaryRegistrar {
    SkipSummaryRegistrar() { std::atexit(printSkipSummary); }
};

SkipSummaryRegistrar g_skipSummaryRegistrar;

} // namespace
