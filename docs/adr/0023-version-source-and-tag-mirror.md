# 0023 版本真源是根 `VERSION` 文件，tag 只是镜像

- 状态：已接受
- 日期：2026-12-02
- 来源：[地图：打包与分发（Windows 可发布全链路）](https://github.com/wt159/SoundBridge/issues/390)、裁决票 [版本号真源与 exe 元数据](https://github.com/wt159/SoundBridge/issues/393)。规格落点 [`doc/distribution-spec.md`](../../doc/distribution-spec.md) §2。

## 背景

仓库此前**没有版本号**：`CMakeLists.txt` 无 `project(... VERSION)`，`app/main.cpp:106-107` 只设了 organization / application name，没有 `setApplicationVersion`；无 `.rc`、无 `.ico`。三处后果同时成立——exe 属性页空白、日志无版本、发布产物无法命名与校验。

难点不在「加一个版本号」，在于**只加一处**。仓库结构挡住了最直觉的做法：

- `app/CMakeLists.txt:3` 又调用了一次 `project(SoundBridge)`，子目录内 `PROJECT_VERSION` 被重置为空；
- `app/CMakeLists.txt:52` 用 `${PROJECT_NAME}` 命名 exe。

两者叠加意味着：想去掉嵌套 `project()` 启用 `PROJECT_VERSION`，就必须同时把该行改成字面量，否则 exe 会变成 `SoundBridge_PROJECT.exe`，打断所有写死 `SoundBridge.exe` 的脚本（打包、CI、NSIS、文档）。

另有一条约束来自消费侧：`windres` 编译 `.rc` 时**不经过 C++ 预处理器**，如果版本号在 C++ 与 `.rc` 里各写一份，两份必然漂移，而漂移只在「exe 属性页与日志不一致」时暴露——没人会去核对。

## 决策

1. **真源 = 根目录单行 `VERSION` 文件。** 纯文本、无前导 `v`、LF 结尾。CMake 读它、CI `cat` 它、NSIS `!define /file` 直读它——**一个入口，三种消费者**。
2. **单一派生链**：`VERSION` ─`configure_file`→ `<build>/sb_version.h`，其同时被 C++ 与 `<build>/version.rc` `#include`。任何一处出现硬编码版本号即判失败。
3. **起始 `0.1.0`，SemVer 2.0.0**，预发布只允许 `-rc.N`。`0.x` 是唯一允许回调 minor 的诚实声明；1.0.0 一旦发出就没有退路。不引入 `+build` 元数据（不参与排序，却污染文件名字符集）。
4. **tag 是镜像，不是真源**：tag 名 = `v` + `VERSION` 全文；两者不一致时以 `VERSION` 为准，且发布流水线必须失败。已推送的 tag 不改写、不删除。
5. **`windres` 的 `--codepage=65001` 是硬要求**，作用域限 `app/` 子目录，不进共享工具链。同一份 UTF-8 `.rc`，默认读回 `鏈湴闊充箰鎾斁鍣?`（GBK 误读），加旗标才读回 `本地音乐播放器`——**不报错，只乱码**。
6. **元数据取值**：`CompanyName` 留空（无法律实体，填一个不存在的公司比留空更糟）；`LegalCopyright` 逐字对齐 `LICENSE:3` 的 `Copyright (c) 2023 weitping`，不另造「contributors」；数值 `FILEVERSION` 用四段（tweak 恒 `0`），预发布只在字符串字段可见。
7. **`setApplicationVersion` 设在 `QApplication` 之前**（与 `setOrganizationName` 同处）。用户可见面只有 exe 属性页与日志首行，**不加关于对话框**（[`doc/app-ui-spec.md`](../../doc/app-ui-spec.md) §10「关于对话框」条目明确界外）。**不把版本塞进 `LogConfig`**——那是 SDK 公开头，属于无谓的 ABI 变更。
8. **日志首行固定为** `SoundBridge <ver> starting (Qt <qVersion()> runtime, <build> build)`。带运行期 `qVersion()` 是刻意的：本 effort 的头号已证故障是「包里缺 / 装错 Qt DLL」，编译期版本与运行期不一致是这类问题唯一能从日志直读的信号。

## 考虑过的替代方案

**`project(... VERSION)` + `PROJECT_VERSION`。** 被 §背景 的结构挡死：要么改 `app/CMakeLists.txt:52` 的目标名（打断所有脚本），要么让子目录的版本为空。即使把嵌套 `project()` 拆掉，`PROJECT_VERSION` 也只能在 CMake 内消费，`.rc` 与 NSIS 仍要另找入口——等于多一条传递链。

**`git describe --tags` 作真源。** 需要完整 tag 历史（85k 文件的仓库要 `fetch-depth: 0` 全量克隆），且「未打 tag 的构建」拿不到版本、只能退化到 `0.0.0-<hash>`。构建产物随克隆深度变化，不可接受。

**手写 `version.h` 入库、CMake 与 `.rc` 各自 include。** 这是「一处写、两处读」，但改版本要改文件 + 打 tag 两步，且格式（宏 vs 字符串）会被 C++ 与 `windres` 的需求拉扯成两份定义。`configure_file` 生成的单一头同时满足两者——已用最小工程实测：`project(probe2 CXX)` + 只指定 gcc/g++ 即得到 `.rsrc` 段，生成的 `sb_version.h` 被 C++ 与 `windres` 双双消费成功。

**把版本写进 `LogConfig` 由 SDK 打印。** 改 SDK 公开头，无收益（app 自己能打日志首行）。

## 后果

- 改版本 = 改 `VERSION` 一行 + 打 tag；两者不一致时流水线红。
- 打包、CI、NSIS、文档共用同一字符串，产物文件名与 `VERSION` 可肉眼核对（不做 `-`→`_` 替换）。
- 暂存目录 `package/SoundBridge_portable_v3` 的 `v3` 会被读成「版本 3」⇒ 改名 `package/SoundBridge_portable`，版本只出现在产物文件名里。
- `sb_version.h` 与 `version.rc` 都是构建产物，不入库；`.gitignore` 不需改。
- 已知缺口：仓库零 `.ico`，exe 与安装器短期用默认图标（另起小票）。
