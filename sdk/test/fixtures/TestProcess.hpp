#pragma once

// 并行测试（ctest -j）下的进程隔离工具。
//
// ctest -j 会同时起多个测试进程，所有用「固定名字」落到共享位置的东西都会互相打架。
// 实测：`ctest -j4` 下四个 UnitTests 进程共用 `./log/unittest_<秒级时间戳>.log`，
// 同一秒启动就撞同一个文件名，先打开的那个轮转/删除时另一个 `open` 直接 EIO
// （`Failed to open file for writing: Input/output error`）。
// 约定：凡是测试进程写出去的路径，都必须带上 processId()。

#include <string>

#ifdef _WIN32
#include <direct.h>
#include <process.h>
#else
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#endif

namespace sb_test {

inline int processId()
{
#ifdef _WIN32
    return static_cast<int>(_getpid());
#else
    return static_cast<int>(getpid());
#endif
}

// 建目录，已存在不算错。g3log 的 LogRotate 内部是 exists() + create_directories()
// 两步，并发时中间被别的进程建好就会抛异常，所以调用方先建一次。
inline void ensureDirectory(const std::string &path)
{
#ifdef _WIN32
    _mkdir(path.c_str());
#else
    mkdir(path.c_str(), 0755);
#endif
}

// ---- 日志目录回收（#387）----
//
// 日志名 = `<前缀>_<进程号>_<时间戳>_<序号>.log`，前缀区分是哪个可执行文件写的。
// 带进程号是上面那条 EIO 事故换来的必要设计，代价是 LogRotate 的
// `maxArchiveLogCount` 只约束**同一个基名**：每轮 ctest 进程号都不同 ⇒ 基名不同
// ⇒ 目录里只增不减。
//
// 2026-11-30 实测：`sdk/test/log` 积到 10,402 个文件 / 1.9 GB 时，
// `sdk_badinput_rejection_tests` 的墙钟从 28 s 涨到 64 s（段内 30 个用例耗时合计
// 始终 28.9 s，差异全在进程启动与日志初始化/轮转），把 #369 收到的 60 s TIMEOUT
// 顶穿 —— 用例全过但目标超时，即假红。
//
// 回收策略（票 #387 裁决）：测试进程初始化日志前，把「写它的进程已经退出」的日志
// 删到只剩最新 kKeepAbandonedLogFiles 个。三条不变量：
//   1. 本进程的日志不动（自己是活的）；
//   2. 进程号仍然活着的日志不动（ctest -j 下正在跑的兄弟进程）；
//   3. 名字不是这两种前缀的一律不动（目录里的外来文件）。
// 基名里带时间戳，所以「进程号被复用」也不会误判成同一个文件：新进程的基名不同。
extern const char kUnitTestLogPrefix[];
extern const char kSuiteLogPrefix[];

// 保留多少个「写它的进程已经退出」的日志。一次 `ctest -R sdk_ -j4` 产生 15 个，
// 40 ≈ 最近 2–3 轮，够回看上一轮失败现场；目录上界 = 40 + 本轮同时在跑的进程数。
constexpr int kKeepAbandonedLogFiles = 40;

// 删除 dir 下「前缀匹配 + 进程已退出」的陈旧日志，只保留最新的
// kKeepAbandonedLogFiles 个；返回实际删除个数。目录不存在返回 0。
int pruneAbandonedLogs(const std::string &dir);

// 建目录 + 回收陈旧日志。测试进程初始化 LogWrapper 之前调用它，
// 不要再用裸 ensureDirectory —— 那正是目录无界的入口。
void prepareLogDir(const std::string &dir);

} // namespace sb_test
