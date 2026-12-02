#pragma once

#include <QString>

// 运行期形态判定（doc/distribution-spec.md §4.1，ADR 0024）。
//
// `<exe>/portable.marker` 存在 ⇒ 便携态；否则安装态。缺省是安装态，方向刻意
// fail-safe：marker 丢失时宁可把状态落到 `%APPDATA%`（注册表），也不往可能不可写
// 的安装目录写。
//
// 否决「按目录可写性推断形态」：可写性随 ACL、只读 U 盘、OneDrive 占位而变，
// 同一二进制在不同机器会走不同分支，故障无法复现。

namespace sb_app {

// 便携态标记文件名（打包侧 `cmake/package_whitelist.txt` 与本处共用这一份定义）。
constexpr const char *kPortableMarkerName = "portable.marker";

// `<exe>/portable.marker` 的绝对路径。调用前必须有 QCoreApplication 实例
// （Qt 5 的 applicationDirPath() 在实例存在之前会告警并返回空串）。
QString portableMarkerPath();

// 是否为便携态。无 QCoreApplication 实例时按安装态处理（fail-safe）。
bool isPortableRuntime();

} // namespace sb_app
