# 事实盘点：现有打包链路与 CI 发布能力（#391）

> 时点快照：**2026-12-02**，`master` = `98714e0a5`（2026-11-30）。取证票：#391。
> 取证方式：只读源码行号 + 只读 `git ls-files` / `git check-ignore` / `git log` + `objdump -p` 导入表 + `windeployqt --dry-run --list` + `gh run view --json jobs`（历史 run 步骤耗时）+ 目录 `du`/`ls`。
> **未改任何源码或既有文档，未跑构建、未跑测试、未装依赖，未动 git（无 checkout / branch / commit / push / stash / worktree）。** 本次只新建本文件；票里要求的 `research/packaging-current-state` 分支按硬约束**未创建**，文件留在工作区未提交。
> 事实与推断分开标注；行号会漂移，以「文件:行 + 原句」为准。

## 0. 结论（先看这 8 条）

1. **当前 `package/SoundBridge_portable_v3` 不可独立运行**：包里**一个 Qt DLL、一个 platforms 插件、一个 MinGW 运行时都没有**，而 `SoundBridge.exe` 的导入表明确要求 `Qt5Core/Qt5Gui/Qt5Widgets` + `libgcc_s_seh-1/libstdc++-6/libwinpthread-1`。
2. **根因是脚本 bug，不是「没跑」**：`package_portable.cmake:31` 把 exe 拷进包目录后，`:33-34` 仍对着**构建树路径** `$<TARGET_FILE:SoundBridge>`（即 `build/app/SoundBridge.exe`）调 `windeployqt`，于是 Qt 那一整套落在了 `build/app/`。`build/app` 里确实躺着 `Qt5*.dll` + `platforms/` + `imageformats/` + `styles/` + `translations/`（mtime 2026-11-01 18:06，与打包目标运行时刻吻合）。
3. **boost 两套 DLL 的来源已定位到三步链**，不是 glob 的锅也不全是：`windows_build.bat:52-54` 的 `b2` 未给 `variant=`（默认 debug+release 双套）→ `setup_windows_env.ps1:197-204` 把 `dist/lib/*.dll`（26 个）**全量**拷进 `dist/bin` → `package_portable.cmake:42-44` 的 `file(GLOB *.dll)` 把 `dist/bin` 的 43 个**全量**拷进包。包内 DLL 集合与 `dist/bin` 集合做 `diff` 为空，逐字节同源。
4. **26 个 boost DLL 全是死重**：exe 导入表里没有任何 boost 条目，递归闭包只有 10 个 DLL；不可达的 33 个 DLL 合计 **105.4 MB / 138.8 MB = 75%**，其中 debug（`-d-`）boost 独占 86.2 MB。
5. **`--compiler-runtime` 在 Qt 5.14.2 mingw 下确实部署 MinGW 三件套**（`libgcc_s_seh-1` / `libstdc++-6` / `libwinpthread-1`），但**只部署到它被指向的目录**——也就是 `build/app/`，所以包里依然没有。
6. **`app/CMakeLists.txt:68` 的 offscreen 注记现在仍然成立**：`windeployqt` 默认只放 `platforms/qwindows.dll`（`--dry-run` 清单 + `build/app/platforms` 实测），`qoffscreen.dll` 只由 `app/CMakeLists.txt:70-77` 的 POST_BUILD 补给 `AppUiTests`，与主程序包无关。
7. **CI 完全没有发布能力**：两个 workflow 只按 `push master` / `pull_request`（带 paths 过滤）/ `workflow_dispatch` 触发，**无 tag 触发、无 release、Windows 侧无 `upload-artifact`**；coverage 侧的 `upload-artifact` 只上传覆盖率 HTML。Windows job 已经编出 `build/app/SoundBridge.exe`，但从不调用 `package_portable`。
8. **8.5 万文件不是瓶颈**：checkout 实测 43s（热 run）/ 35s（冷 run）/ 16s（Linux），`84,713 / 85,063` 在 `sdk/3rdparty`。真正的时间在第三方源码构建：冷 21m11s、Linux 每次 12m16s（无缓存）。

## 1. Q1：`package_portable` 两端实际产出什么

### 1.1 目标定义

**事实**：Windows 与 Linux 各有一个同名 `package_portable` 自定义目标，各自走一份独立脚本；Windows 产物目录默认 `package/SoundBridge_portable_v3`，Linux 为 `package/SoundBridge_portable`（无版本后缀）。

**取证**：
- `CMakeLists.txt:55-58` `set(SOUNDBRIDGE_PACKAGE_DIR "${CMAKE_CURRENT_LIST_DIR}/package/SoundBridge_portable_v3" CACHE PATH ...)`。
- `CMakeLists.txt:71-81`：`add_custom_target(package_portable COMMAND ${CMAKE_COMMAND} -DAPP_EXE="$<TARGET_FILE:SoundBridge>" -DPACKAGE_DIR=... -DWINDEPLOYQT_EXECUTABLE=... -DTHIRD_PARTY_DLL_DIR="${3RDPARTY_DIST_DIR}/bin" -DMUSIC_DIR="${CMAKE_CURRENT_LIST_DIR}/music" -P .../package_portable.cmake DEPENDS SoundBridge)`。
- `CMakeLists.txt:85-99`：Linux 分支，`PACKAGE_DIR=.../package/SoundBridge_portable`，`THIRD_PARTY_LIB_DIR=${3RDPARTY_DIST_DIR}/lib`，`-P .../package_portable_linux.cmake`。

**影响**：两端共用「可执行文件名」，但目录名与依赖来源不同（Win 取 `bin`，Linux 取 `lib`）；文档/脚本里写 `package_portable` 时必须区分平台，否则 Linux 产物会覆盖到另一个目录名、Windows 侧缺失也不会报错。

### 1.2 Windows 脚本逐步（`cmake/package_portable.cmake`，57 行）

**事实**（按执行顺序，全部为原句要点）：

| 步 | 行号 | 动作 |
| --- | --- | --- |
| 1 | `:27-29` | `message(STATUS "Packaging to: ...")`；`file(REMOVE_RECURSE "${PACKAGE_DIR}")` + `file(MAKE_DIRECTORY)` → **每次全量重建，不做增量** |
| 2 | `:31` | `file(COPY "${APP_EXE}" DESTINATION "${PACKAGE_DIR}")` → 拷 exe（`file(COPY)` 保留源 mtime） |
| 3 | `:33-34` | `execute_process(COMMAND "${WINDEPLOYQT_EXECUTABLE}" --force --compiler-runtime "${APP_EXE}")` → **参数是构建树里的 exe，不是包里的副本** |
| 4 | `:41-44` | `file(GLOB _third_party_dlls "${THIRD_PARTY_DLL_DIR}/*.dll")` → `file(COPY ${_third_party_dlls} DESTINATION "${PACKAGE_DIR}")`，**无过滤** |
| 5 | `:52-54` | `file(COPY "${MUSIC_DIR}" DESTINATION "${PACKAGE_DIR}")` → 拷 `music/` 整目录 |

**取证（第 3 步是 bug 的直接证据）**：
- 参数来源 `CMakeLists.txt:73` = `-DAPP_EXE="$<TARGET_FILE:SoundBridge>"`，生成器表达式求值为 `build/app/SoundBridge.exe`；脚本内**从未**改成 `${PACKAGE_DIR}/SoundBridge.exe`。
- `build/app/` 实测：`Qt5Core.dll / Qt5Gui.dll / Qt5Svg.dll / Qt5Widgets.dll`（mtime `Mar 28 2020`，即 Qt 安装保留时间）+ `platforms/ imageformats/ iconengines/ styles/ translations/`（目录 mtime `2026-11-01 18:06`）+ `libGLESv2.dll / libEGL.dll / D3Dcompiler_47.dll / opengl32sw.dll / libgcc_s_seh-1.dll / libstdc++-6.dll / libwinpthread-1.dll`。
- 包目录里这些**全部缺失**（见 1.3）。除 `package_portable` 外仓库无任何 `windeployqt` 调用点（`grep -rn windeployqt` 命中仅 `cmake/package_portable.cmake`、`CMakeLists.txt`、文档）。

**推断**：包目录的 `Qt5*.dll` 缺失不是「有人删了」，而是 `windeployqt` 从头到尾把产物写进了 `build/app/`。

**影响**：`package_portable` 在 Windows 上**永远**产出不可运行的包；任何「跑通打包目标 → 冒烟启动包内 exe」的验收都会红（或更糟：本机 PATH 里有 Qt+DLL 目录时假绿）。修复面极小（改成对 `${PACKAGE_DIR}/SoundBridge.exe` 调用，或加 `--dir "${PACKAGE_DIR}"`），但它必须先修，否则后面的 zip 流水线只是打包一个坏包。

### 1.3 现有产物盘点（`package/SoundBridge_portable_v3`）

**事实**：

| 项 | 值 | 取证 |
| --- | --- | --- |
| 总文件数 | **64**（44 顶层 + 20 `music/`） | `find . -type f \| wc -l` → 64；`find . -maxdepth 1 -type f \| wc -l` → 44 |
| 顶层构成 | 1 个 `SoundBridge.exe` + 43 个 `.dll` | `ls *.dll \| wc -l` → 43 |
| 总体积 | **267,343,599 B ≈ 255 MiB**（`du -sh` 报 256M） | `du -sb` |
| 其中 music | 73 MB / 20 文件 | `du -sh music` |
| 其中 exe | 52,624,053 B（2026-11-01 18:04） | `ls -la` |
| 其中 DLL | 138,801,374 B | `du -cb *.dll` |
| 子目录 | **只有 `music/`**，无 `platforms/`、`imageformats/`、`styles/`、`translations/` | `find . -type d` |
| Qt DLL | **0 个** | `find . -iname "Qt5*.dll"` → 空 |
| MinGW 运行时 | `libgcc_s_seh-1.dll` / `libstdc++-6.dll` / `libwinpthread-1.dll` **均 ABSENT** | 逐个 `test -e` |

DLL 清单（43 个，按类归并）：

- FFmpeg：`avcodec-58` / `avformat-58` / `avutil-56` / `swresample-3` / `swscale-5` / `avfilter-7` / `avdevice-58`
- 音频编解码：`libFLAC` / `libFLAC++` / `libogg` / `libvorbis` / `libvorbisenc` / `libvorbisfile`
- SDL：`SDL2d.dll`（debug 命名）
- 日志：`libg3log` / `libg3logrotate`
- 压缩：`libzlib1`
- boost：26 个 = **13 个 debug（名含 `-d-`）+ 13 个 release**

**取证（boost 两套 = 13 对）**：`ls libboost_*-d-*.dll | wc -l` → **13**；`ls libboost_*-mt-x64-*.dll | wc -l` → **13**（不含 `-d-`）；去 `-d-` 后 `uniq -c` 得到 13 组基名各 2 份：`atomic / chrono / container / context / filesystem / json / log / log_setup / regex / serialization / system / thread / wserialization`（均 `-mgw7-mt[-d]-x64-1_81`）。

**事实：来源链（三步，缺一不可）**：

1. `sdk/3rdparty/boost_1_81_0/windows_build.bat:52-54`：
   ```
   b2.exe cxxflags="--std=gnu++11" -j %max_threads% ^
       --build-dir=%build_dir% --prefix=%prefix% ^
       address-model=64 link=static,shared runtime-link=shared ^
   ```
   **无 `variant=` 参数** → b2 默认 `debug,release` 两套都编；`link=static,shared` → 两套又各出静态与动态（`:50-51` 注释解释了为什么要 static+shared：「g3sinks 里写死了 Boost_USE_STATIC_LIBS=OFF，因此静态/动态两套都要产出」）。
2. `scripts/setup_windows_env.ps1:197-204`：`# Boost 的动态库被 b2 装到了 lib/，运行期和打包都期望它们在 bin/` → `Get-ChildItem (Join-Path $DistDir "lib") -Filter "*.dll"` 全量 `Copy-Item -Destination $binDir -Force`。
   实测：`dist/windows_x86_64_gcc_debug/lib/*.dll` = **26** 个，`bin/*.dll` = **43** 个（26 boost + FFmpeg 7 + FLAC 2 + ogg/vorbis 4 + SDL 1 + g3log 2 + zlib 1）。
3. `cmake/package_portable.cmake:42-44`：`file(GLOB _third_party_dlls "${THIRD_PARTY_DLL_DIR}/*.dll")` → 全量 `file(COPY ...)`。

**取证（glob 确实「原样搬运」）**：`diff <(ls dist/.../bin/*.dll | basename | sort) <(ls package/SoundBridge_portable_v3/*.dll | basename | sort)` → 无输出，两集合 43 个逐一相同。

**影响**：
- 包体积里 **93.4 MB 是 boost**（`du -cb libboost_*.dll` → 93,368,367 B），其中 debug 一套 86,204,048 B。而 exe 导入表**没有任何 boost 条目**（见 1.4），boost 实际是静态链进 `sdk`（`:UBoost_USE_STATIC_LIBS`，`scripts/setup_windows_env.ps1:183`；`sdk/log/CMakeLists.txt:6` 只 `find_package(Boost_filesystem REQUIRED)`），所以 26 个 boost DLL 全部是**不需要分发的死重**。
- 「debug 与 release 并存」不是打包脚本挑错目录，而是**上游 `dist/bin` 本来就同时有两套**（`dist` 只有 `windows_x86_64_gcc_debug` 一个目录，`ls sdk/3rdparty/dist/` 单条目）。要消掉它只能改 `b2` 调用或改 copy 策略，`file(GLOB)` 本身只是忠实的搬运工。

### 1.4 真实依赖闭包（判断「能删多少」的硬依据）

**事实**：从 `SoundBridge.exe` 出发递归解析 `objdump -p` 的 `DLL Name`（只认包内存在的文件），闭包 = **10 个**：`avcodec-58 / avformat-58 / avutil-56 / libFLAC / libFLAC++ / libogg / libvorbis / libvorbisfile / SDL2d / swresample-3`。

**取证**：
- `objdump -p SoundBridge.exe | grep "DLL Name"` → `KERNEL32 / Qt5Core / Qt5Gui / Qt5Widgets / SDL2d / api-ms-win-core-synch-l1-2-0 / avcodec-58 / avformat-58 / avutil-56 / libFLAC++ / libFLAC / libgcc_s_seh-1 / libstdc++-6 / libvorbisfile / libwinpthread-1 / msvcrt / swresample-3`（**无 boost、无 g3log、无 zlib**）。
- 递归闭包脚本输出 `本地闭包(10)`，即上面 10 项。
- 死重体积：`DLL 总 138,801,374` − `闭包 33,441,977` = **105,359,397 B（75%）**。
- 仓库代码里没有运行期动态加载：`grep -rn "QLibrary\|LoadLibrary\|dlopen" --include=*.cpp --include=*.h app sdk`（排除 3rdparty）→ 空。

**影响**：仅按「静态导入闭包」口径，包内 43 个 DLL 里 33 个可删；这条口径可以直接支撑「依赖集与体积口径」那张票，但见「未核实项 2」的口径局限。

### 1.5 产物新鲜度

**事实**：包是 **2026-11-01** 的快照，落后 HEAD 约一个月。

**取证**：包内 `SoundBridge.exe` mtime `2026-11-01 18:04`、52,624,053 B；`build/app/SoundBridge.exe` mtime `2026-11-28 23:30`、58,559,037 B。包内 `music/` 缺 `music-alac.m4a`，该文件由 `015dddc81`（2026-11-03「补 ALAC 素材」）引入。

**影响**：任何「按包内现状做体积/依赖结论」的统计都带着 11-01 的时点；`package` 目录被 gitignore（见 §5），所以它只是某个开发者机器上的残留，不代表可复现产物。

### 1.6 Linux 侧

**事实**：Linux 脚本用 `ldd` 反查依赖 + 全量拷 `lib/*.so*` + 生成 `run.sh`（`LD_LIBRARY_PATH` 指向包内 `lib/`），不做 Qt 插件部署（依赖系统 `qtbase5-dev` 提供的插件）。

**取证**：`cmake/package_portable_linux.cmake:34-42`（`ldd`）、`:45-61`（解析 `=> /path` 并跳过 `^/(lib|usr/lib($|/))` 系统库）、`:64-73`（`file(GLOB "${THIRD_PARTY_LIB_DIR}/*.so*")`）、`:81-89`（`file(WRITE run.sh ...)` + `file(CHMOD)`）。CI 侧系统 Qt 由 `sdk-coverage.yml:40` `apt-get install ... qtbase5-dev` 提供。

**影响**：Linux 包的可移植性依赖「运行机有兼容的 Qt/glibc」，与 Windows 的「全量自带」策略不对称；同一份「便携」口径不能两端复用。

## 2. Q2：`windeployqt --compiler-runtime` 到底部署了什么

**事实**：Qt 5.14.2 mingw73_64 + 本 exe（Widgets，静态 Svg 依赖）下，默认集共 **67 条**：4 个 Qt DLL + 4 个图形后端 + 3 个 MinGW 运行时 + 12 个插件 + 44 个翻译。

**取证**（`windeployqt --dry-run --list relative --compiler-runtime SoundBridge.exe`，总条目 67；`grep -v ^translations` 得 23 条）：

| 类别 | 部署内容 | 计数 |
| --- | --- | --- |
| Qt 库 | `Qt5Core.dll` `Qt5Gui.dll` `Qt5Svg.dll` `Qt5Widgets.dll` | 4 |
| 图形后端 | `libGLESv2.dll` `libEGL.dll` `D3Dcompiler_47.dll` `opengl32sw.dll` | 4 |
| **MinGW 运行时** | `libgcc_s_seh-1.dll` `libstdc++-6.dll` `libwinpthread-1.dll` | 3 |
| `platforms/` | **仅 `qwindows.dll`** | 1 |
| `imageformats/` | `qgif qicns qico qjpeg qsvg qtga qtiff qwbmp qwebp` | 9 |
| `styles/` | `qwindowsvistastyle.dll` | 1 |
| `iconengines/` | `qsvgicon.dll` | 1 |
| `audio/` | **无**（`plugins/audio/qtaudio_windows.dll` 存在但不部署） | 0 |
| `translations/` | `qt_*.qm` + `qtbase_*.qm` | 44 |

**补充取证**：
- 插件目录真实内容（`D:/Qt/5.14.2/mingw73_64/plugins`）：`platforms/` 有 `qdirect2d qminimal qoffscreen qwindows` 四个，`imageformats/` 9 个，`styles/` 1 个，`audio/` 1 个（`qtaudio_windows.dll`），`iconengines/` 1 个。**默认集只挑 `qwindows` 一个平台插件**，`qdirect2d/qminimal/qoffscreen` 均不进默认集。
- `--compiler-runtime` 的语义（`windeployqt --help`）：`Deploy compiler runtime (Desktop only)` / 反向开关 `--no-compiler-runtime`；实测其效果就是上表 3 个 MinGW DLL。
- `audio/` 为空是因为 app 不链 QtMultimedia：`app/CMakeLists.txt:43` 只 `find_package(Qt5 COMPONENTS Widgets Test REQUIRED)`，音频走 SDL2。

**事实：`app/CMakeLists.txt:68` 的 offscreen 注记现在依然成立，且与打包无关。**

**取证**：
- `app/CMakeLists.txt:68-69`「Windows 下 offscreen 平台插件不在 windeployqt 默认集，必须随测试 exe 部署（规格 §9.7.3：缺它进程停在致命对话框、不返回、零日志，timeout 只见 124）。」
- `app/CMakeLists.txt:70-77`：`if(WIN32 AND QT_MINGW_PATH AND EXISTS "${QT_MINGW_PATH}/plugins/platforms/qoffscreen.dll")` → POST_BUILD `copy_if_different .../qoffscreen.dll "$<TARGET_FILE_DIR:AppUiTests>/platforms/qoffscreen.dll"`，目标固定为 `AppUiTests`，**不涉及 `package_portable`**。
- 交叉验证：`build/app/platforms/` 里 `qoffscreen.dll` 与 `qwindows.dll` 并存，而 `--dry-run` 清单只列 `platforms\qwindows.dll` → `qoffscreen` 确实来自上面这段 POST_BUILD，而不是 `windeployqt`。

**影响**：即使修好 1.2 的 bug，主程序包也**不会**带 `qoffscreen`；只要将来有「无头启动/截图/UI 自测」需求，仍要单独补一条 copy 规则（现在只有 `AppUiTests` 有）。

**事实：MinGW 运行时「有」但「不在包里」。**

**取证**：`--dry-run` 清单含三件套；`build/app` 中 `libgcc_s_seh-1.dll`（74,240 B, mtime 2018-03-19）、`libstdc++-6.dll`（1,425,920 B）、`libwinpthread-1.dll`（52,224 B）实际存在；`package/SoundBridge_portable_v3` 中三者均 ABSENT（`test -e` 逐个验证）。

**影响**：`--compiler-runtime` 本身工作正常，缺口纯粹由 1.2 的部署目标错误造成。一旦修好，Windows 包自带 MinGW 运行时，无需依赖 `C:\Qt\Tools\mingw730_64\bin` 在 PATH。

## 3. Q3：CI 现状（`sdk-windows.yml` / `sdk-coverage.yml`）

### 3.1 触发条件

**事实**：两个 workflow 均只有 `push: branches: [master]`（带 paths 过滤）、`pull_request`（同 paths）、`workflow_dispatch`。**无 `tags:`、无 `schedule`、无 `release` 事件。**

**取证**：
- `sdk-windows.yml:16-35`：paths = `CMakeLists.txt`, `cmake/**`, `app/**`, `scripts/**`, `sdk/**`, `.github/workflows/sdk-windows.yml`；`workflow_dispatch` 在 `:35`。
- `sdk-coverage.yml:3-25`：同结构；`:4-5` 注释「push 只对 master 生效：分支上的提交已经由 pull_request 触发一次」。
- `grep -rn "release\|tags:\|upload-artifact\|package_portable" .github/` → 仅一条命中：`sdk-coverage.yml:72` `uses: actions/upload-artifact@v7`。

**影响**：想让「打 tag 出包」，得**新增** `tags:` 触发（或加 `release: types: [published]`）；现有一行都没有。注意 paths 过滤不含 `music/**`、`docs/**`——只改素材或文档不会触发打包，做发布流水线时要单独评估。

### 3.2 构建环境怎么来的

**事实**：Qt/MinGW/CMake 全部由仓库内脚本 `scripts/setup_windows_env.ps1` 用 aqt 装；ffmpeg 不打预编译包，走 `sdk/3rdparty` 源码构建，结果目录整体缓存。

**取证**：
- `sdk-windows.yml:77-94`：`./scripts/setup_windows_env.ps1 @params`，`QtRoot=C:\Qt`，`ToolsRoot=C:\tools`，`Jobs=4`，`QtMirror=https://download.qt.io`；`steps.dist.outputs.cache-hit == 'true'` 时传 `SkipThirdParty=$true`。
- `scripts/setup_windows_env.ps1:141-142`：`install-qt windows desktop 5.14.2 win64_mingw73 --archives qtbase`（**只装 qtbase**）；`:137-139` `-FullQt` 才 `install-qt ... win64_mingw73`（全模块）；`:137-144` 注释与 `:99-100` 注释：「判断 Qt 是否已装看 `qmake.exe`，不能看 `windeployqt.exe`：后者在 qttools 里，只装 qtbase 时不存在」。
- `scripts/setup_windows_env.ps1:148`：`install-tool windows desktop tools_mingw qt.tools.win64_mingw730`（MinGW 7.3.0）。
- `scripts/setup_windows_env.ps1:29`：`$CmakeVersion = "3.31.6"`（避开 runner 自带 CMake 4 对 `cmake_minimum_required(3.5)` 的报错，`sdk-windows.yml:51-53` 同述）。
- ffmpeg 来源：`sdk/3rdparty` 的 CMake 构建（`scripts/setup_windows_env.ps1:171-192`：`cmake .. -DBUILD_OPTION...` → `cmake --build . -j` → `cmake --install .`），产出 `sdk/3rdparty/dist/windows_x86_64_gcc_debug`。
- 缓存：`sdk-windows.yml:60-67` `actions/cache/restore@v4`，`path: sdk/3rdparty/dist/windows_x86_64_gcc_debug`，`key: 3rdparty-win-${{ hashFiles('sdk/3rdparty/CMakeLists.txt', 'sdk/3rdparty/build_option.cmake', 'cmake/toolchain/toolchain.windows_x86_64_mingw.cmake', 'sdk/3rdparty/ffmpeg-4.4.4/build.sh', 'sdk/3rdparty/boost_1_81_0/windows_build.bat', 'sdk/3rdparty/boost_1_81_0/bootstrap.bat', 'scripts/setup_windows_env.ps1') }}`；`:168-173` 用 `actions/cache/save@v4` 在失败时也回写（条件 `!cancelled() && steps.setup.outcome == 'success'`）。
- **Linux 侧无任何缓存**：`sdk-coverage.yml:42-61` 每次 `cmake -S sdk/3rdparty -B sdk/3rdparty/build ... && cmake --build && cmake --install`；全文无 `actions/cache`。

**影响**：Windows 的热缓存路径已经验证稳定（缓存键只含第三方构建输入，业务代码改动不影响命中，`sdk-windows.yml:7-9`）；Linux 每次白烧 12 分钟，是后续「发布流水线」若要顺手提速的最便宜一刀。

### 3.3 耗时（历史 run 实测，非估算）

**事实**：

| 场景 | 总时长 | 分解 | 取证 |
| --- | --- | --- | --- |
| Windows 冷缓存 | **24m05s**（含失败测试） | checkout 35s / setup(Qt+3rdparty 源码构建) **21m11s** / build 81s / tests 50s | run `42341337832` 05:07:01→05:31:06；步骤时间戳见下 |
| Windows 热缓存 | **6m05s** | checkout **43s** / restore cache 6s / setup 88s / build **2m21s** / tests **1m16s** / 报告 3s | run `46390912426`（`98714e0a5`，2026-11-30）09:28:54→09:34:57 |
| Linux coverage | **20m17s** | checkout **16s** / apt 22s / 3rdparty **12m16s** / build 6m57s / 上传 1s | run `46390912432` 09:28:54→09:49:09 |

**取证（原句时间戳，`gh run view <id> --json jobs`）**：
- `42341337832`：`Run actions/checkout@v7 05:07:04 → 05:07:39`；`Setup toolchain ... 05:07:40 → 05:28:51`；`Build 05:28:52 → 05:30:13`；`Run SDK tests ... failure 05:30:13 → 05:31:03`。
- `46390912426`：`checkout 09:28:57 → 09:29:40`；`Restore 3rdparty dist cache 09:29:40 → 09:29:46`；`Setup toolchain 09:29:46 → 09:31:14`；`Build 09:31:14 → 09:33:35`；`Run SDK tests 09:33:35 → 09:34:51`。
- workflow 自带记录与实测一致：`sdk-windows.yml:8-9`「run 42341337832 冷 24m05s，run 42346594655 热 7m33s」；复核 `42346594655` = 06:20:49→06:28:25 = **7m36s**、结论 success。
- `sdk-coverage.yml:5` 注释「14 分钟 × 2」是旧值，同日实测已到 20m17s。

**影响**：热缓存下 Windows job 只要 6 分钟，在它后面追加「打包 + 压缩 + 上传」的边际成本可控（打包本身是本地文件操作，估 1~2 分钟量级，未实测见「未核实项 5」）。

### 3.4 是否已有可用构建产物 / 是否上传

**事实**：
- Windows job 步骤里**已经产出 `build/app/SoundBridge.exe`**（`Build` 步骤 `cmake --build build --parallel`，`sdk-windows.yml:116-120`），但**没有** `upload-artifact`、没有 zip、没有调用 `package_portable`。
- 唯一的 artifact 是 Linux 覆盖率 HTML：`sdk-coverage.yml:71-75` `actions/upload-artifact@v7`，`name: sdk-coverage-html`，`path: build/coverage/html`。
- 无 `softprops/action-gh-release`、无 `gh release`、无 `GITHUB_TOKEN` 写权限声明（全文 grep 无 `permissions:`）。

**影响**：`upload-artifact` 在本仓「能用、用过」，所以缺的是接线不是能力；但 coverage 那个 artifact 与 Windows 二进制无关，不能当成「已有 Windows 产物」的证据。

### 3.5 大仓库对 checkout 的影响

**事实**：`actions/checkout@v7` **无 `with:`**，即默认 `fetch-depth: 1`（浅克隆），也未开 `lfs`。

**取证**：`sdk-windows.yml:56` / `sdk-coverage.yml:37` 均为裸 `- uses: actions/checkout@v7`；两文件全文无 `with:` 出现在 checkout 之后紧邻块（`sdk-windows.yml:56-58` 下一行即注释）。

**事实：文件数分布**：`git ls-files | wc -l` = **85,063**；顶层 `sdk` 84,910（其中 `sdk/3rdparty` **84,713**、`boost_1_81_0` 74,091、`ffmpeg-4.4.4` 7,457）；`docs` 47、`app` 35、`doc` 21、`music` 21。工作区（含未跟踪）109,827 文件，`.git` 356M。

**影响**：checkout 实测 16~43s，占 6 分钟热 run 的 ~12%，**不是瓶颈**；把 3rdparty 从 checkout 里摘出去（submodule / 预构建下载）收益有限，反而会打乱 `hashFiles` 缓存键。真正的成本是 `3rdparty` 的**编译**（21m），不是它的**检出**。

## 4. Q4：要产出一个可下载 Windows zip，还差哪几步

**事实（现状基线）**：hot run 结束时，磁盘上有 `build/app/SoundBridge.exe`（58.6MB，HEAD 构建）+ `build/app` 里那套 `windeployqt` 误放的 Qt 文件；`package/SoundBridge_portable_v3` 不存在（runner 是干净机，该目录被 `file(REMOVE_RECURSE)` 创建）——CI 从未调用 `package_portable`。

**按依赖顺序，最小改动面 5 步**：

| # | 缺什么 | 证据 / 落点 | 备注 |
| --- | --- | --- | --- |
| 1 | **`windeployqt` 不在 qtbase-only 环境里** | `scripts/setup_windows_env.ps1:141-142` 只 `--archives qtbase`；`:99-100` 注释断言「windeployqt 在 qttools 里，只装 qtbase 时不存在」；`sdk-windows.yml:15` 注释「需要 windeployqt 做便携打包时用脚本的 -FullQt」 | 现成开关 `-FullQt`（`:44`、`:137-139`），CI 里加一个参数即可；代价是下载 95MB→全量、setup 变慢（未实测） |
| 2 | **`package_portable` 把 Qt 部署到了构建树** | `cmake/package_portable.cmake:31` vs `:33-34`；`build/app` 有 Qt、包目录没有（§1.2/1.3） | 不修这步，后面全是打包坏包 |
| 3 | **CI 不调用打包目标** | 两个 workflow 全文无 `package_portable`（grep 命中 0） | 新增 `cmake --build build --target package_portable`（或 `ctest` 之外的自定义 step） |
| 4 | **没有压缩 + 没有 artifact** | `sdk-windows.yml` 无 `upload-artifact`（`:55-173` 全读）；对比 `sdk-coverage.yml:71-75` | `Compress-Archive`/`7z a` + `actions/upload-artifact`，两者 runner 上都是现成的 |
| 5 | **无 tag 触发 / 无 release** | `sdk-windows.yml:16-35`、`sdk-coverage.yml:3-25` 均无 `tags:`；`grep release .github/` 空 | 若要「打 tag 出正式包」，另加 `on.push.tags` + `permissions: contents: write` + release 步骤 |

**影响 / 判据**：
- 步骤 1~4 是「能下载到 zip」的**必要集**；步骤 5 只影响「怎么触发/是否挂 Release」，可以先只做 `workflow_dispatch` + artifact 验证链路。
- 修 1+2 之后，包体积预计从 255MB 降到 ~180MB（去掉 86MB debug boost、补回 ~48MB Qt 与 opengl32sw 一类），但这只是**加减估算**，没有实测（见「未核实项 5」）。
- 8.5 万文件不构成约束（§3.5）：checkout 43s，zip/upload 只处理几十个文件。
- `music/` 73MB 会占 zip 的大头（`package_portable.cmake:52-54` 无条件拷）；若发布包不该带示例曲库，这是第二个该动的开关，且与「体积口径」票耦合。

## 5. Q5：`package/` 是否被 git 跟踪

**事实**：**完全没有跟踪，且被显式忽略。**

**取证**：
- `git ls-files package` → 输出为空，计数 **0**。
- `git check-ignore -v package/SoundBridge_portable_v3/SoundBridge.exe` → `.gitignore:5:package	package/SoundBridge_portable_v3/SoundBridge.exe`（rc=0）。
- `.gitignore:4-6`：`build` / `package` / `sdk/3rdparty/build/**`。
- 全仓 tracked 二进制：`git ls-files '*.dll'` → **0**；`git ls-files '*.a'` → 0。

**附带的坑（值得写进裁决票）**：`.gitattributes:1-3` 声明了 `*.so` / `*.a` / `*.dll` 走 LFS（`filter=lfs diff=lfs merge=lfs -text`），但 `git lfs ls-files` 为空——即当前**没有任何 LFS 对象**，两个 workflow 的 checkout 也没开 `lfs: true`。今天无害；一旦有人 `git add` 一个 dll/zip 进仓库，文件会变成 LFS 指针，而 CI 不拉 LFS 内容 → 打包出一堆 3 行文本文件。

**影响**：产物进仓库这条路现在是堵死的（这是好事）；发布必须走 artifact/release，不能走「提交 zip」。同时 `.gitattributes` 的 LFS 陷阱要在「发布流水线」票里点明。

## 6. 对下一步裁决最关键的 3 条

1. **`package_portable.cmake:33-34` 的部署目标错误必须先进任何「发布」票的前置条件**：它让 Windows 打包目标在功能上等于「只拷 exe + 43 个第三方 DLL + music」，产出的包**缺 Qt 全套与 MinGW 运行时**。不修它，CI 加多少 upload-artifact 都是在流水线上生产坏包。
2. **`windeployqt` 与 `qtbase-only` 是互斥的**（`setup_windows_env.ps1:141-142` vs `sdk-windows.yml:15` 注释），CI 要出包就得接受 `-FullQt` 的下载/耗时代价，或改成「qtbase + 单独 qttools 归档」；这是发布流水线唯一的**新增外部依赖**，也是 setup 时长（当前热 88s、冷 21m）的分水岭。
3. **体积口径的真正杠杆不在打包脚本，而在 `dist/bin`**：26 个 boost DLL（93MB，其中 debug 86MB）来自 `b2` 未限 `variant`（`windows_build.bat:52-54`）被 `setup_windows_env.ps1:197-204` 搬进 `bin`；而 exe 的 10 个 DLL 闭包根本不需要它们。要「瘦包」应改 b2 参数或改 copy 白名单，而不是在打包脚本里做减法——但改 `dist` 会连带改变缓存键与本地开发环境，属于第二张票的范围。

## 7. 未核实项

1. **`windeployqt` 是否真在 qttools 归档、不在 qtbase 归档**：仅据 `scripts/setup_windows_env.ps1:99-100` 的注释与本机全量安装（`D:/Qt/5.14.2/mingw73_64/bin/windeployqt.exe` 存在，但本机是全量装，无法反证）。另存有 `docs/research/app-ui-test-ci-capability.md:32-42` 对 qtbase 归档（3351 文件）的清单核对，但当时 grep 的关键字未覆盖 `windeployqt`。**廉价验证**：在 qtbase-only 环境 `ls <Qt>/bin/windeployqt.exe`。
2. **DLL 死重判定用的是静态导入闭包**（`objdump -p` 递归），未做运行期验证（无 ProcMon、未运行 exe）。理论上 FFmpeg/SDL 若在运行期 `LoadLibrary` 其它模块会推翻部分结论；但 `grep QLibrary|LoadLibrary|dlopen` 在 `app/`、`sdk/`（排除 3rdparty）为空，支持当前判定。
3. **`translations/` 数量不一致**：`--dry-run --list` 列 44 条（`qt_*.qm` + `qtbase_*.qm`），而 `build/app/translations/` 实际只有 22 个 `qt_*.qm`（`ls | wc -l` = 22；Qt 安装目录共 269 个文件、其中 22 个 `qtbase_*`）。差异原因未查，与本票五个问题无交集。
4. **包内 exe 是 11-01 快照**（52.6MB / 落后 HEAD 一个月），所以「当前 `package_portable` 会产出什么」只能由「`build/app` 里 windeployqt 的实际落点 + 脚本逻辑」反推，没有一份刚跑出来的、完整正确的包可比对。
5. **打包/压缩在 CI 上的耗时未实测**：`package_portable` 从未在 Actions 上跑过；「1~2 分钟」「255MB → ~180MB」都是基于本地文件数与体积的推断。
6. **`-FullQt` 的下载体积与 setup 增量未实测**：只有 `sdk-windows.yml:12-14` 的注释记录（全量 20+ 模块约 95MB 下载、解压 561MB；qtbase 31MB/199MB，本地装 36s），未在当前 runner 上复测。
7. **两处 setup 时长的波动幅度**：`sdk-windows.yml:13-14` 记录「同一轮实测 141s ~ 992s」，本次只核了两个 run（88s 命中 / 21m11s 冷构建），未做分布统计。
