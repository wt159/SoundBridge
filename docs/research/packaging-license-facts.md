# 事实核对：第三方依赖与许可合规（issue #392）

> 时点快照：**2026-12-02**，`master` = `98714e0a5`，工作区干净。
> 取证方式：只读源码行号 + 只读 `grep` / `find` / `md5sum` / `objdump -p` / 二进制字符串 + 上游一手页面（ffmpeg.org、qt.io、gnu.org、qt/qtbase 5.14 分支）。
> **未改任何既有文件，未跑构建 / 测试，未动 git（无 checkout / branch / commit / push / stash），未建 worktree。** 本文是唯一新增文件。
> 体例：**事实**给 `文件:行` 或命令原文；**推断**显式标注；仓库内查不到的一律写「未能确证」并列出实际查过的路径。

## 0. 结论

1. **ffmpeg 不是 LGPL，是 GPLv3，而且在二进制里自称「nonfree and unredistributable」**。`sdk/3rdparty/ffmpeg-4.4.4/build.sh:32-34` 同时给了 `--enable-gpl --enable-version3 --enable-nonfree`；生成的 `config.h:5` 写死 `FFMPEG_LICENSE "nonfree and unredistributable"`，`config.h:642` 的 `CONFIG_GPLV3 1` 说明实际是 GPLv3。三份随包 DLL 里都能 grep 到这串许可字符串。
2. **没有任何第三方 notices**。根目录只有 MIT 的 `LICENSE`，全仓库 0 个 `NOTICE` / `THIRD-PARTY-NOTICES` 文件，CI 也没有生成或发布步骤（`.github/workflows/sdk-windows.yml` 到 `:174` 的缓存回写就结束）。
3. **`--enable-nonfree` 是空转的**：`config.h` 里 `CONFIG_LIBX264 / LIBFDK_AAC / OPENSSL / LIBMP3LAME / LIBVORBIS` 全为 `0`，唯一启用的外部库是 zlib（`CONFIG_ZLIB 1`）。所以「nonfree」不是由某个不可再分发库引起的，是 flag 本身让 configure 直接降级为不可再分发。
4. **GPL 代码是真编进去了，不只是挂了个 flag**：`CONFIG_EQ_FILTER / HQDN3D / SMARTBLUR / SPP / USPP / CROPDETECT` 均为 `1`，这些都是 FFmpeg `LICENSE.md` 明列的 GPL-only 滤镜，落在 `avfilter-7.dll` 里。
5. **Qt 侧零合规材料**：仓库内无 LGPLv3 文本、无 GPLv3 文本、无「使用 Qt/LGPL」声明、无源码获取途径。
6. **`package/SoundBridge_portable_v3` 目前跑不起来**：43 个 DLL + exe，**没有 `Qt5Core/Gui/Widgets.dll`，没有 `platforms/` 和 `styles/`，没有 MinGW 运行时**（`libgcc_s_seh-1 / libstdc++-6 / libwinpthread-1`），而 `objdump -p SoundBridge.exe` 明确导入这 6 个。

## 1. ffmpeg 构建配置（决定 LGPL vs GPL）

### 1.1 构建脚本原文

`sdk/3rdparty/ffmpeg-4.4.4/build.sh:28-41`：

```sh
./configure --pkg-config-flags="" \
    --prefix="$prefix_dir" \
    --ln_s="cp -f" \
    --enable-shared \
    --enable-gpl \
    --enable-version3 \
    --enable-nonfree \
    --disable-postproc \
    --disable-debug \
    --disable-doc \
    --disable-ffmpeg \
    --disable-ffplay \
    --disable-ffprobe \
    --disable-asm
```

同一份 flag 组合也出现在 ARM 分支脚本 `sdk/3rdparty/ffmpeg-4.4.4/build_linux_arm.sh:34-36`。

调用点：`sdk/3rdparty/CMakeLists.txt:79-84`（非 ARM 走 `build.sh`，`BUILD_OPTION_FFMPEG` 默认 `ON`，见 `sdk/3rdparty/build_option.cmake:8`）。

### 1.2 生成物自证（比脚本更硬）

仓库里保留了 configure 的真实产物 `sdk/3rdparty/ffmpeg-4.4.4/config.h` 与 `ffbuild/config.mak`，它们记录的是**实际编译用的那一组开关**，不是脚本的期望值。

| 取证 | 原文 |
| --- | --- |
| `config.h:4` | `#define FFMPEG_CONFIGURATION "--pkg-config-flags= --prefix=/d/workspace/SoundBridge/sdk/3rdparty/ffmpeg-4.4.4/../dist/windows_x86_64_gcc_debug ... --enable-shared --enable-gpl --enable-version3 --enable-nonfree ..."` |
| `config.h:5` | `#define FFMPEG_LICENSE "nonfree and unredistributable"` |
| `config.h:565-567` | `CONFIG_GPL 1` / `CONFIG_NONFREE 1` / `CONFIG_VERSION3 1` |
| `config.h:642` | `CONFIG_GPLV3 1` |
| `ffbuild/config.mak:709-711` | `CONFIG_GPL=yes` / `CONFIG_NONFREE=yes` / `CONFIG_VERSION3=yes` |
| `ffbuild/config.mak:786` | `CONFIG_GPLV3=yes` |

判定链条在 `configure:4180-4191`（原文）：

```
enabled version3 && { enabled gpl && enable gplv3 || enable lgplv3; }

if enabled nonfree; then
    license="nonfree and unredistributable"
elif enabled gplv3; then
    license="GPL version 3 or later"
...
```

即：**`--enable-nonfree` 的优先级最高**，只要传了它，无论有没有真的链进 nonfree 库，configure 都直接写 `nonfree and unredistributable`；否则因 `gpl + version3` 会是 `GPL version 3 or later`。两条路都不是 LGPL。

### 1.3 启用了哪些外部库

命令：`grep -nE "^#define CONFIG_LIB[A-Z0-9_]+ 1" config.h | wc -l` → `0`（无任何 `--enable-lib*` 库）。逐项核对（`config.h`）：

| 开关 | 值 | 行 |
| --- | --- | --- |
| `CONFIG_LIBX264` | 0 | 425 |
| `CONFIG_LIBFDK_AAC` | 0 | 431 |
| `CONFIG_OPENSSL` | 0 | 432 |
| `CONFIG_LIBMP3LAME` | 0 | 471 |
| `CONFIG_LIBVORBIS` | 0 | 500 |
| `CONFIG_ZLIB` | **1** | 530 |

**推断（高置信）**：`--enable-nonfree` 是从别处抄来的遗留 flag。FFmpeg 只在需要链 nonfree 库（FDK-AAC / OpenSSL 等）时才要求它，这里一个都没开。但它照样把许可标签打成了不可再分发。

### 1.4 GPL 代码是否真的进了二进制

`--enable-gpl` 会打开 FFmpeg `LICENSE.md` 列出的 GPL-only 滤镜。`config.h` 实测：

| 开关 | 值 | 行 | `LICENSE.md` 归类 |
| --- | --- | --- | --- |
| `CONFIG_EQ_FILTER` | 1 | 1885 | `vf_eq.c`（GPL） |
| `CONFIG_HQDN3D_FILTER` | 1 | 1919 | `vf_hqdn3d.c`（GPL） |
| `CONFIG_SMARTBLUR_FILTER` | 1 | 2048 | `vf_smartblur.c`（GPL） |
| `CONFIG_SPP_FILTER` | 1 | 2052 | `vf_spp.c`（GPL） |
| `CONFIG_USPP_FILTER` | 1 | 2086 | `vf_uspp.c`（GPL） |
| `CONFIG_CROPDETECT_FILTER` | 1 | 1849 | `vf_cropdetect.c`（GPL） |
| `CONFIG_BOXBLUR_FILTER` | 1 | 1820 | `vf_boxblur.c`（GPL） |

`CONFIG_GPL 1` 还会打开 `libavcodec/x86/flac_dsp_gpl.asm` 等 GPL 优化（`--disable-asm` 使 x86 asm 不参与，此项**未能确证**是否仍有 GPL 文件被编入，需看 `libavcodec/Makefile` 的具体条件；但上面的滤镜已足够定性）。

**结论（事实）**：`avfilter-7.dll` 内含 GPL 代码，整个 ffmpeg 组合按 GPLv3 处理；再叠加 `CONFIG_NONFREE`，产物被 FFmpeg 自身标为不可再分发。

### 1.5 随包 DLL 就是这套构建的产物

`sdk/3rdparty/dist/windows_x86_64_gcc_debug/bin/` 与 `package/SoundBridge_portable_v3/` 的二进制**逐字节相同**：

```
avcodec-58.dll  dist=63500014d6fbcc85ed9606712c9c93ef pkg=63500014d6fbcc85ed9606712c9c93ef SAME
avutil-56.dll   dist=ee3c69d71d45f976e0d708dab5ad0794 pkg=ee3c69d71d45f976e0d708dab5ad0794 SAME
SDL2d.dll       dist=291f4c14396edd1927657268244a180d pkg=291f4c14396edd1927657268244a180d SAME
libFLAC.dll     dist=560f5aa20940bf7b3fca6072f16b3e3b pkg=560f5aa20940bf7b3fca6072f16b3e3b SAME
```

二进制内字符串（`grep -a -o -m1 "nonfree and unredistributable"`）在三份 DLL 里都命中：`avcodec-58.dll`、`avutil-56.dll`、`avformat-58.dll`；版本串 `4.4.4` 同样命中。版本另外由 `ffmpeg-4.4.4/VERSION` 与 `RELEASE` 各写一行 `4.4.4` 佐证。

## 2. 随包组件清单与版本推断

清单基准 = `package/SoundBridge_portable_v3`（43 个 DLL + `SoundBridge.exe` + `music/`，共 45 项；命令 `ls | wc -l` → `45`，`ls *.dll | wc -l` → `43`）。

| 随包文件 | 上游项目 | 版本 | 版本取证 | 许可 | 仓库内许可文本 |
| --- | --- | --- | --- | --- | --- |
| `avcodec-58.dll` `avformat-58.dll` `avutil-56.dll` `avfilter-7.dll` `avdevice-58.dll` `swresample-3.dll` `swscale-5.dll` | FFmpeg | **4.4.4** | 目录名 `ffmpeg-4.4.4/`；`VERSION`/`RELEASE`；DLL 内 `4.4.4`；soname 58/58/56/7/58/3/5 与 4.4.x ABI 一致 | **GPLv3 + nonfree（不可再分发）**，见 §1 | `COPYING.GPLv3`、`COPYING.LGPLv3`、`COPYING.GPLv2`、`COPYING.LGPLv2.1`、`LICENSE.md` |
| `SDL2d.dll` | SDL2 | **2.28.1** | 目录名 `SDL-release-2.28.1/`；DLL 内字符串 `2.28.1`（另 2 处同值）；`d` 后缀 = Debug 构建 | zlib | `SDL-release-2.28.1/LICENSE.txt` |
| `libboost_*.dll`（atomic/chrono/container/context/filesystem/json/log/log_setup/regex/serialization/system/thread/wserialization，各含 `-d` 与 release 两套） | Boost | **1.81.0** | 文件名 `-1_81`；`dist/.../include/boost-1_81/boost/version.hpp` 的 `BOOST_VERSION 108100`、`BOOST_LIB_VERSION "1_81"`；目录 `boost_1_81_0/` | BSL-1.0 | `boost_1_81_0/LICENSE_1_0.txt` |
| `libg3log.dll` `libg3logrotate.dll` | g3log / g3sinks | **2.1.0**（g3log） | `sdk/3rdparty/build/CMakeCache.txt:812` `VERSION:UNINITIALIZED=2.1.0`（`Readme.md:35` 要求显式传 `-DVERSION=2.1.0`）；`g3log/CMakeLists.txt:72-73` MAJOR 2 / MINOR 1 | Unlicense（public domain） | `g3log/LICENSE`、`g3sinks/LICENSE` |
| `libFLAC.dll` `libFLAC++.dll` | FLAC | **1.4.3** | 目录名 `flac-1.4.3/`；两个 DLL 内均含 `1.4.3` | Xiph BSD（库）；命令行工具的 GPL 不适用 | `flac-1.4.3/COPYING.Xiph`（另有 `COPYING.GPL` / `COPYING.LGPL` / `COPYING.FDL`） |
| `libogg.dll` | libogg | **1.3.5** | 目录名 `ogg-1.3.5/`；DLL 内 `1.3.5` | Xiph BSD（3-clause 形式） | `ogg-1.3.5/COPYING` |
| `libvorbis.dll` `libvorbisenc.dll` `libvorbisfile.dll` | libvorbis | **1.3.7** | 目录名 `vorbis-1.3.7/`；DLL 内 `1.3.7` | Xiph BSD | `vorbis-1.3.7/COPYING` |
| `libzlib1.dll` | zlib | **1.2.13** | 目录 `zlib/`；DLL 内 `1.2.13` | zlib | `zlib/LICENSE` |
| `Qt5Core.dll` `Qt5Gui.dll` `Qt5Widgets.dll`（**当前不在包内**） | Qt | **5.14.2** | `cmake/toolchain/toolchain.windows_x86_64_mingw.cmake:20` `QT_VERSION "5.14.2"`；`build/CMakeCache.txt:424` `QT_MINGW_PATH=D:/Qt/5.14.2/mingw73_64`；`D:/Qt/5.14.2/mingw73_64/mkspecs/qconfig.pri:7` `QT_VERSION = 5.14.2`；`include/QtCore/qconfig.h:33` `QT_VERSION_STR "5.14.2"`；`aqtinstall.log` 记录下载 `qtbase 5.14.2-0-202003291224` | **LGPLv3**（Qt 开源首选许可）/ 商业 | **仓库内无**（aqt 精简安装不带许可文本，`ls /d/Qt/5.14.2/*.txt` 为空） |
| `libgcc_s_seh-1.dll` `libstdc++-6.dll` `libwinpthread-1.dll`（**当前不在包内**） | MinGW-w64 / GCC 7.3.0 | 7.3.0 | `ffmpeg-4.4.4/config.h:8` `CC_IDENT "gcc 7.3.0 (x86_64-posix-seh-rev0, Built by MinGW-W64 project)"`；`toolchain...cmake:21-22` `mingw73_64` / `mingw730_64` | libgcc/libstdc++：GPLv3 + GCC Runtime Library Exception；libwinpthread：**未能确证**（仓库内无文本） | **仓库内无** |

补充事实（与许可无关但影响「随包」判断）：

- `objdump -p package/SoundBridge_portable_v3/SoundBridge.exe | grep "DLL Name"` 的实际导入只有 18 项：`Qt5Core / Qt5Gui / Qt5Widgets / libgcc_s_seh-1 / KERNEL32 / msvcrt / libwinpthread-1 / api-ms-win-core-synch-l1-2-0 / USER32 / libstdc++-6 / avcodec-58 / avformat-58 / avutil-56 / libFLAC++ / libFLAC / SDL2d / swresample-3 / libvorbisfile`。
- 因此包里 **avdevice-58 / avfilter-7 / swscale-5 / 全部 libboost_* / libg3log* / libogg / libvorbis / libvorbisenc / libzlib1 都不是 exe 的直接依赖**（`libogg`/`libvorbis` 是 `libvorbisfile` 的传递依赖，属正常）。它们仍在分发目录里，**仍然要满足各自许可**；要么补 notices，要么从包里删掉。
- 第三个 3rdparty 构建是 Debug：`sdk/3rdparty/build/CMakeCache.txt:129` `CMAKE_BUILD_TYPE:STRING=Debug`，所以有 `SDL2d.dll` 与 `libboost_*-d-*.dll`。发 Release 前应换 Release 构建（体积从 ~187 MB 降到百兆内，也不会把 `d` 后缀的调试库发出去）。
- `sdk/3rdparty/build/CMakeCache.txt:45-60` 只记录了 `FLAC / G3LOG / OGG / SDL2 / VORBIS / ZLIB` 六个 ON，`BUILD_OPTION_BOOST` 与 `BUILD_OPTION_FFMPEG` 不在缓存里 → Boost 是走 `boost_1_81_0/windows_build.bat` 单独构建的，ffmpeg 由 `execute_process` 在 configure 阶段以子进程跑掉（不进 CMakeCache）。这就是「为什么缓存里看不到 ffmpeg flag」的原因，不影响 §1 的证据强度。

## 3. 仓库现有许可材料

### 3.1 根 LICENSE

`LICENSE:1-21`，全文 21 行，**MIT**：

```
MIT License

Copyright (c) 2023 weitping
...
```

MIT 与 GPLv3 兼容（可作为 GPLv3 作品的一部分再分发），但**MIT 不能覆盖随包的 ffmpeg/Qt**，也不能替代它们各自的义务。

### 3.2 有无 notices 类文件

```
$ find . -maxdepth 2 -iname "*notice*" -o -maxdepth 2 -iname "*third*party*" | grep -v 3rdparty/dist
（无输出）
```

`NOTICE` / `THIRD-PARTY-NOTICES` / `COPYING` 在仓库根、`docs/`、`app/`、`sdk/`（不含 `3rdparty` 供应商源码）**全部不存在**。`docs/research/` 下 22 篇既有文档也没有任何一篇覆盖打包许可（本次是首篇）。

### 3.3 `sdk/3rdparty` 内的许可文本实清单

命令（限深度，避开 `dist` 的数十万文件）：

```
$ cd sdk/3rdparty && find . -maxdepth 3 -path ./dist -prune -o -type f \
    \( -iname "COPYING*" -o -iname "LICENSE*" -o -iname "NOTICE*" \) -print | sort
```

输出（17 条，逐字）：

```
./SDL-release-2.28.1/LICENSE.txt
./SDL-release-2.28.1/test/COPYING
./SDL-release-2.28.1/visualtest/COPYING.txt
./boost_1_81_0/LICENSE_1_0.txt
./ffmpeg-4.4.4/COPYING.GPLv2
./ffmpeg-4.4.4/COPYING.GPLv3
./ffmpeg-4.4.4/COPYING.LGPLv2.1
./ffmpeg-4.4.4/COPYING.LGPLv3
./ffmpeg-4.4.4/LICENSE.md
./flac-1.4.3/COPYING.FDL
./flac-1.4.3/COPYING.GPL
./flac-1.4.3/COPYING.LGPL
./flac-1.4.3/COPYING.Xiph
./g3log/LICENSE
./g3sinks/LICENSE
./ogg-1.3.5/COPYING
./vorbis-1.3.7/COPYING
./zlib/LICENSE
```

要点：

- **缺 Qt**：Qt 的 `LICENSE.LGPLv3` / `LICENSE.GPL3` 不在仓库任何位置（`find . -iname "LICENSE.LGPLv3"` 无结果）——因为 Qt 是 aqt 装的二进制分发，qtbase 压缩包不含许可文本。
- **缺 MinGW 运行时许可**：`libgcc_s_seh-1.dll` / `libstdc++-6.dll` / `libwinpthread-1.dll` 的许可文本同样不在仓库里。
- `ffmpeg/LICENSE.md` 是**判断哪个子许可适用的权威文档**（它自己写明 `--enable-gpl` 后整体转 GPL v2+，`--enable-version3` 再升 v3，`--enable-nonfree` 后不可再分发），比 `COPYING.*` 更适合作为 notices 的说明来源。

### 3.4 FFmpeg 的 IJG 条款（容易被漏）

`ffmpeg-4.4.4/LICENSE.md` 原文：

> * The files `libavcodec/jfdctfst.c`, `libavcodec/jfdctint_template.c` and `libavcodec/jrevdct.c` are taken from libjpeg ... Specifically note that you must credit the IJG in the documentation accompanying your program if you only distribute executables. You must also indicate any changes including additions and deletions to those three files in the documentation.

这三个文件确实参与编译：`libavcodec/Makefile:86`（`OBJS-$(CONFIG_FDCTDSP) += fdctdsp.o jfdctfst.o jfdctint.o`）、`:105`（`... jrevdct.o`），且 `config.h:636` `CONFIG_FDCTDSP 1`、`:654` `CONFIG_IDCTDSP 1`。

→ **只发二进制也必须「在随包文档里致谢 IJG 并声明对这三文件的改动（本项目未改动，声明为无改动）」**。这是独立于 GPL 文本的一条硬性文字义务。

## 4. Qt 5.14.2 在 LGPLv3 下的合规动作

### 4.1 Qt 官方口径（一手）

qt.io 的《Obligations of the GPL and LGPL》（https://www.qt.io/development/open-source-lgpl-obligations ，抓取 2026-12-02）逐字：

> The primary open-source license is the GNU Lesser General Public License v. 3 ("LGPL").

> - Complete corresponding source code of the library used with the application or the device built using LGPL, including all modifications to the library, should be delivered with the application (or alternatively provide a written offer with instructions on how to get the source code). **It should be noted that the complete corresponding source code has to be delivered even if the library has not been modified at all.**
> - In case of dynamic linking, it is possible, but not mandatory, to keep application source code proprietary as long as it is "work that uses the library" – typically achieved via dynamic linking of the library.
> - The user is allowed to change and re-link the library used in the application or device – including reverse engineering. With LGPLv3 it is explicitly stated that the user also needs to be able to run the re-linked binary, and that sufficient installation information must be provided.
> - The user of an application or device created with LGPL library has to be notified of their rights by providing a copy of the LGPL license text to the user and displaying a **prominent notice** about using the LGPL library – i.e. it is not allowed to hide the fact the LGPL library is used.

Qt 5.14 分支自己的许可文件（https://raw.githubusercontent.com/qt/qtbase/5.14/LICENSE.LGPLv3 ，抓取 2026-12-02）开头逐字：

> GNU LESSER GENERAL PUBLIC LICENSE The Qt Toolkit is Copyright (C) 2016 The Qt Company Ltd. Contact: http://www.qt.io/licensing/ You may use, distribute and copy the Qt Toolkit under the terms of GNU Lesser General Public License version 3, which is displayed below. This license makes reference to the version 3 of the GNU General Public License, which you can find in the LICENSE.GPL3 file.

> 说明：`doc.qt.io` 的 `licensing.html`（qt-5 与 archives/qt-5.14 两个 URL）对本环境返回 `403 Forbidden`，故改用 qt.io 主站 + qtbase 5.14 分支文件两处一手来源，二者口径一致。

### 4.2 LGPLv3 §4 的实际要求（gnu.org 原文）

`https://www.gnu.org/licenses/lgpl-3.0.txt`（抓取 2026-12-02）§4：

> a) Give prominent notice with each copy of the Combined Work that the Library is used in it and that the Library and its use are covered by this License.
> b) Accompany the Combined Work with a copy of the GNU GPL and this license document.
> ...
> d) Do one of the following:
>    0) Convey the Minimal Corresponding Source ... and the Corresponding Application Code in a form suitable for, and under terms that permit, the user to recombine or relink ...
>    1) Use a suitable shared library mechanism for linking with the Library. A suitable mechanism is one that (a) uses at run time a copy of the Library already present on the user's computer system, and (b) will operate properly with a modified version of the Library that is interface-compatible with the Linked Version.
> e) Provide Installation Information, but only if you would otherwise be required to provide such information under section 6 of the GNU GPL ...

### 4.3 套到本项目

| 要求 | 本项目现状 | 结论 |
| --- | --- | --- |
| 动态链接（§4d1） | `objdump -p` 显示 exe 导入 `Qt5Core/Gui/Widgets.dll`，`cmake/package_portable.cmake:34` 用 `windeployqt --force --compiler-runtime` 把 DLL 放同目录 | **满足**（用户替换 DLL 即可重链接） |
| 附 GPLv3 + LGPLv3 全文（§4b） | 仓库内两份都没有 | **缺** |
| 显著声明「使用了 LGPL 库」（§4a） | About/README/包内均无 | **缺** |
| 对应源码（即使未修改） | 无声明、无链接 | **缺**（Qt 官方明确「未修改也要给」） |
| 修改声明 | Qt 未修改（项目只 `find_package(Qt5 Widgets)`，`app/CMakeLists.txt:46`；无 patch、无 `qtbase` 源码树、无 aqt patch 之外的改动——`aqtinstall.log` 里的 `Patching ...` 是 aqt 自己的路径重写，不是功能改动） | 需**显式写「未修改 Qt，使用官方 5.14.2 mingw73_64 二进制」**，不能默不作声 |
| Installation Information（§4e） | 桌面 Windows 应用，非 User Product（无锁死固件） | 不需要额外 tivoization 材料；但「能运行重链接后的二进制」靠 DLL 同目录替换即可满足 |
| 反向工程禁令 | 无 EULA | 不需要删（本来就没有禁止条款），**不要**在将来的 EULA 里加 |

**Qt 源码获取途径（可写进 notices 的三选一）**：
1. 官方归档 `https://download.qt.io/archive/qt/5.14/5.14.2/submodules/qtbase-everywhere-src-5.14.2.tar.xz`（Qt 官方归档路径，本次**未实际下载验证**，属未核实项）；
2. 与二进制同页面的镜像副本（推荐，Qt 官方也接受，见 §5 的同服务器要求类推）；
3. written offer（三年内有效，见 §5）。

## 5. LGPL 二进制分发的源码义务（只发二进制时的最小满足）

FFmpeg 官方的《License and Legal Considerations》（https://ffmpeg.org/legal.html ，抓取 2026-12-02）给了逐条 checklist，原文（01-08）：

> 01. Compile FFmpeg **without** "--enable-gpl" and **without** "--enable-nonfree".
> 02. Use dynamic linking (on windows, this means linking to dlls) for linking with FFmpeg libraries.
> 03. Distribute the source code of FFmpeg, no matter if you modified it or not.
> 04. Make sure the source code corresponds exactly to the library binaries you are distributing.
> 05. Run the command "git diff > changes.diff" in the root directory of the FFmpeg source code to create a file with only the changes.
> 06. Explain how you compiled FFmpeg, for example the configure line, in a text file added to the root directory of the source code.
> 07. Use tarball or a zip file for distributing the source code.
> 08. Host the FFmpeg source code on the same webserver as the binary you are distributing.

第 01 条直接判了本项目当前构建**不合规**（`--enable-gpl` 与 `--enable-nonfree` 都在）。

**「最小满足」的两条路（对 LGPL 组件通用，对 Qt 同样适用）**：

| 方式 | 具体动作 | 适用性 |
| --- | --- | --- |
| **A. 随包给源码**（推荐） | Release 附件里加 `ffmpeg-4.4.4-src.tar.xz`（含 `build.sh` 与 `changes.diff`，无改动则给空 diff + 一份 `BUILDING.txt` 抄 configure 行）；Qt 给 `qtbase-everywhere-src-5.14.2.tar.xz` 或指向官方归档的同服务器镜像 | 一次性、可审计，GitHub Releases 天然支持多附件 |
| **B. written offer** | 在 notices 里写明「本书面承诺有效期 3 年，任何人可来函索取上述源码，工本费不超过分发成本」，并提供可长期使用的联系地址 | LGPLv3 §4d0 / GPLv3 §6(b) 允许；但对个人项目是长期负债，不推荐作为首选 |

**注意点**：
- 「发二进制就得给源码」不等于「要公开本项目源码」。LGPL 下 `SoundBridge.exe`（MIT）可以闭源，因为它是 §4d1 的「work that uses the library」。
- **GPLv3 下就不成立了**：本项目当前 ffmpeg 是 GPLv3，若继续分发这套 ffmpeg，则整个 `SoundBridge.exe` 必须按 GPLv3 分发（MIT 兼容，可升级），并**必须提供完整对应源码**（含 `app/`、`sdk/` 全部源码 + 构建脚本）。这是「LGPL 只需给库源码」与「GPL 要给全部源码」的分水岭。
- 若走 A 路，源码 tarball 必须与**实际二进制**对应：`build.sh` 已固定 4.4.4 与那串 configure 参数，可复现；Boost/FLAC/ogg/vorbis/zlib/SDL 都是未修改的上游源码，给版本号 + 上游 URL（+ 同服务器镜像更稳）即可。

## 6. notices 生成：目前不存在

| 检查项 | 命令 / 位置 | 结果 |
| --- | --- | --- |
| 生成脚本 | `ls scripts/` → `coverage run_player.ps1 run_sdk_tests.ps1 setup_linux_env.sh setup_windows_env.ps1 ui.py` | 无 |
| CMake 中的生成步骤 | `grep -rn "notice\|NOTICE" CMakeLists.txt cmake/ app/ sdk/CMakeLists.txt` | 无 |
| CI 中的打包 / 发布步骤 | `.github/workflows/sdk-windows.yml`（全文 174 行）：`checkout → restore cache → setup → export PATH → drop build tree → Build → ctest → Report coverage matrix → save cache` | **无 `package_portable`、无 `upload-artifact`、无 `gh release`** |
| 另一条 CI | `.github/workflows/sdk-coverage.yml`（Linux 覆盖率门禁） | 与打包无关 |
| 包内文本文件 | `ls package/SoundBridge_portable_v3` | 只有 exe / 43 DLL / `music/`，**零文本文件**（连 LICENSE 都没有） |

→ 「notices 生成」是**从零起步**，不是改造现有流程。

## 7. 义务 → 动作 对照表

| # | 组件 | 许可 | 义务 | 最小动作 | 现状 |
| --- | --- | --- | --- | --- | --- |
| 1 | FFmpeg 4.4.4 | **GPLv3（+ nonfree 标记）** | ① 去掉 `--enable-gpl` / `--enable-nonfree` 重新编译，转 LGPLv2.1+；② 若坚持 GPLv3：全部源码 + 构建脚本 + GPLv3 全文 + 「无修改」声明 | **重新构建**（`build.sh:32-34` 删三行中的两行），再按 §5-A 附源码 | **不合规，且被自身标为不可再分发** |
| 2 | FFmpeg（IJG 三文件） | libjpeg 条款 | 随包文档致谢 IJG + 声明无改动 | notices 加一段固定文案 | 缺 |
| 3 | Qt 5.14.2 | **LGPLv3** | GPLv3 + LGPLv3 全文；显著声明；源码（即使未修改）；可重链接 | notices + `licenses/` 目录 + 官方源码附件 | 全缺 |
| 4 | SDL2 2.28.1 | zlib | 保留版权声明、不得谎称原创、修改版需标注 | notices 一条 | 缺 |
| 5 | Boost 1.81.0 | BSL-1.0 | 「copyright notices 与本许可全文必须包含在所有副本中」 | notices 附全文 | 缺 |
| 6 | g3log / g3sinks 2.1.0 | Unlicense | 无强制义务（建议仍致谢） | notices 一行 | 缺 |
| 7 | libFLAC / libFLAC++ 1.4.3 | Xiph BSD | 二进制分发须复现版权声明 + 免责声明 + 不许用作者名背书 | notices 附全文 | 缺 |
| 8 | libogg 1.3.5 / libvorbis 1.3.7 | Xiph BSD | 同上 | notices 附全文 | 缺 |
| 9 | zlib 1.2.13 | zlib | 不得移除声明、修改版标注 | notices 附全文 | 缺 |
| 10 | MinGW 运行时（libgcc/libstdc++） | GPLv3 + GCC Runtime Exception | 随包附 exception 文本（binary 分发常见做法） | notices 附 GCC Runtime Library Exception 3.1 | 缺 |
| 11 | 本项目自身 | MIT | 保留 `LICENSE` | 包内放一份 `LICENSE` | 包内无 |
| 12 | 全部 | — | 单一入口 `THIRD-PARTY-NOTICES` | 新建该文件并由 `package_portable` 复制进包 | 不存在 |

## 8. 本图必须随包的文件清单（Release 资产 / 包内文件）

以「包内可见 + 满足上述义务」为准，最小集合：

**A. 可直接运行的二进制（当前缺失，需 `package_portable` 重新生成）**
1. `SoundBridge.exe`
2. `Qt5Core.dll` / `Qt5Gui.dll` / `Qt5Widgets.dll`（windeployqt 产出）
3. `platforms/qwindows.dll`
4. `styles/qwindowsvistastyle.dll`（Qt Widgets 默认样式插件；windeployqt 会带，**本次未在包内验证**）
5. `libgcc_s_seh-1.dll` / `libstdc++-6.dll` / `libwinpthread-1.dll`（`windeployqt --compiler-runtime`，`cmake/package_portable.cmake:34`）
6. 若 Qt 走 dynamic GL：`opengl32sw.dll` 或 ANGLE 相关 DLL（**未核实**，以 windeployqt 实际输出为准）

**B. 第三方运行库（已在包内）**
7. `avcodec-58.dll` `avformat-58.dll` `avutil-56.dll` `swresample-3.dll`（+ 按需 `avfilter-7` / `swscale-5` / `avdevice-58`：exe 不导入，可删）
8. `SDL2d.dll`（Release 构建应为 `SDL2.dll`）
9. `libFLAC.dll` `libFLAC++.dll`
10. `libvorbisfile.dll` + `libvorbis.dll` + `libogg.dll`（传递依赖）
11. `libboost_*.dll` / `libg3log*.dll` / `libzlib1.dll`：**exe 未导入**，实测可删；保留则须进 notices

**C. 许可与说明文本（全部缺失，必须新增）**
12. `LICENSE`（本项目 MIT 全文）
13. `THIRD-PARTY-NOTICES.md`（逐组件：名称 / 版本 / 许可 / 版权行 / 许可全文或指向 `licenses/`）
14. `licenses/LGPL-3.0.txt` + `licenses/GPL-3.0.txt`（Qt）
15. `licenses/` 下其余全文：`BSL-1.0`（Boost）、`zlib`（zlib/SDL）、`BSD-3-Clause`（FLAC/ogg/vorbis）、`Unlicense`（g3log）、`GCC-Runtime-Exception-3.1`
16. `licenses/FFMPEG-*`（重建后按实际许可给 LGPLv2.1 或 GPLv3；当前构建应为 GPLv3）
17. `BUILDING-FFMPEG.txt`（configure 行 + 无改动声明 + 源码/镜像 URL）

**D. 源码（Release 附件，不进包内）**
18. `ffmpeg-4.4.4-src.tar.xz`（含 `build.sh`、`changes.diff`）
19. `qtbase-everywhere-src-5.14.2.tar.xz` 或同服务器镜像链接（LGPLv3 §4d0 的 written offer 替代方案）

## 9. 最高风险（按可执行性排序）

1. **`--enable-nonfree` → 产物被官方定义成「不可再分发」**。这不是「许可选错了」，是「法律上不能发」。修法只有一行：`build.sh:32-34` 删 `--enable-gpl` 与 `--enable-nonfree`（保留 `--enable-version3` 则得 LGPLv3，删掉则得 LGPLv2.1+），重编 3rdparty 并让 CI 缓存键自然失效。
2. **即使转 LGPL，`avfilter-7.dll` 里的 GPL 滤镜已编入**（`CONFIG_EQ_FILTER` 等 7 个 = 1，§1.4）。只删 flag 不重编不行，必须**重新 configure + 重编**，否则二进制里仍是 GPL 代码。
3. **Qt LGPLv3 的三件套（许可全文 / 显著声明 / 源码获取）一件都没有**，而 Qt 官方原话是「即使未修改也要给源码」。这是最容易被下游或权利人一键指出的缺口，且补起来只要几个文本文件。
4. （次高）**包内没有任何文本文件**，连自己的 MIT `LICENSE` 都没有；SDL/Boost/FLAC/ogg/vorbis/zlib 的「二进制分发须复现版权声明」全部未满足。

## 10. 未核实项

| 项 | 为什么没核实 | 已查过的路径 / 方式 |
| --- | --- | --- |
| Qt 5.14.2 官方源码归档 URL 是否仍可下载 | 未联网下载（避免落盘大文件、且非必需） | 只引用了 `download.qt.io/archive/...` 的常规路径形态，**未 curl 验证** |
| `windeployqt` 实际会复制哪些文件（是否含 `styles/`、`opengl32sw.dll`、`d3dcompiler_47.dll`） | 未运行 `package_portable`（约束禁止构建） | 读了 `cmake/package_portable.cmake:31-54`；包内实测 `ls -d platforms styles` → 都不存在 |
| `libwinpthread-1.dll` 的确切许可 | 仓库无文本；未抓 mingw-w64 上游 | `find sdk/3rdparty -iname "COPYING*"`（无）；`ls /d/Qt/5.14.2`（aqt 精简包不带） |
| GPL-only 汇编优化（`flac_dsp_gpl.asm`）在 `--disable-asm` 下是否仍被编入 | 需看 `libavcodec/Makefile` 的条件展开，未做完整推导 | `grep jfdct/jrevdct libavcodec/Makefile`；`CONFIG_FDCTDSP/IDCTDSP=1` 已确证（§3.4） |
| `libboost_*` / `libg3log*` / `libzlib1` 为何随包但 exe 不导入 | 未追 `find_package(Boost)` 的静态/动态选择（`sdk/log/CMakeLists.txt:19` 只写了 `G3::g3logrotate`） | `objdump -p SoundBridge.exe` 全量导入表（18 项，无 boost/g3log/zlib） |
| ffmpeg `--enable-nonfree` 在「实际未链 nonfree 库」时是否仍构成不可分发 | **法律判断，不是事实问题**，本文不给结论 | FFmpeg 官方 checklist 第 01 条只要求「不要传这个 flag」，未讨论「传了但没链」的例外；configure:4181 无条件降级 |
| 项目是否曾对外发布过带这批 DLL 的二进制 | 未查 Releases 历史（约束禁止外网写操作，且只读 `gh` 未使用） | 只看本地 `package/SoundBridge_portable_v3` 与 `.gitignore:5`（`package` 未入库） |
