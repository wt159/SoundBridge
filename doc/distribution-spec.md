# Windows 分发契约：打包 / 安装 / 发布

- 状态：定稿（2026-12-02）
- 来源：地图 [#390](https://github.com/wt159/SoundBridge/issues/390) 及其十张子票——研究 [#391](https://github.com/wt159/SoundBridge/issues/391) / [#392](https://github.com/wt159/SoundBridge/issues/392)，裁决 [#393](https://github.com/wt159/SoundBridge/issues/393) / [#394](https://github.com/wt159/SoundBridge/issues/394) / [#395](https://github.com/wt159/SoundBridge/issues/395) / [#396](https://github.com/wt159/SoundBridge/issues/396) / [#397](https://github.com/wt159/SoundBridge/issues/397) / [#398](https://github.com/wt159/SoundBridge/issues/398) / [#400](https://github.com/wt159/SoundBridge/issues/400)；图外执行票 [#402](https://github.com/wt159/SoundBridge/issues/402)–[#408](https://github.com/wt159/SoundBridge/issues/408)
- 相关 ADR：[0023](../docs/adr/0023-version-source-and-tag-mirror.md)（版本真源）、[0024](../docs/adr/0024-distribution-shape-and-runtime-state.md)（分发形态与运行期状态落点）
- 适用范围：Windows x86_64（MinGW GCC 7.3.0 + Qt 5.14.2 + CMake ≥ 3.5）。**Linux 维持现状便携 tar，不在本契约内**。
- 关系：本文管「交付物如何构建、包含什么、如何发布、如何验收」。app 行为面以 [`app-ui-spec.md`](app-ui-spec.md) 为准，本文只在**形态相关**处向该文件追加指针注记；命令与操作以根 `README.md` 为准，**文本冲突时以本契约为准**（README 随执行票修正）。
- 事实基线：`master @ 98714e0a5` + 2026-12-02 实测（`package/SoundBridge_portable_v3`、`sdk/3rdparty/dist`、Qt 5.14.2 安装树、CI run `46390912426` 分步耗时）。
- 术语：**stage** = 压缩前的包目录；**形态** = 便携 / 安装；**义务主体** = 必须披露的第三方组件；**门禁** = 发布流水线里的硬判据。

## 1. 范围与真源

### 1.1 本契约管什么

| 面 | 内容 | 章节 |
| --- | --- | --- |
| 版本 | 真源文件、派生链、tag 语义、exe 元数据 | §2 |
| 依赖集 | 白名单、不随包清单、插件解析、flavor、体积 | §3 |
| 运行形态 | 便携 / 安装的判定与状态落点 | §4 |
| 安装器 | 选型、落点与权限、行为、许可呈现 | §5 |
| 许可 | 义务主体、随包布局、源码提供、LGPL 落位 | §6 |
| 发布 | 流水线结构、门禁、产物命名、正文 | §7 |
| 验收 | `PKG-` 判据、接入方式、落地状态 | §8 |

**不管**：UI 行为与锚点（`app-ui-spec.md`）、SDK 公开契约（`player-state-contract.md`）、Linux 分发形态升级、代码签名与自动更新（§9）。

### 1.2 三处真源的分工

| 真源 | 形态 | 谁读 | 谁不能改 |
| --- | --- | --- | --- |
| 根 `VERSION` | 单行纯文本 | CMake、CI、NSIS | 任何脚本不得写入（只读） |
| `cmake/package_whitelist.txt` | 数据表（每行一个相对路径 + `#` 依据） | 打包脚本、`verify_package.ps1` | 逻辑不得写进数据表 |
| `cmake/license_components.txt` + `license_checksums.txt` | 数据表（12 行 8 列 / 10 行哈希） | `verify_package.ps1` | 同上 |

**改依赖集只改数据行，不改脚本**；反之亦然。这条分法是「打包可审计」的前提：包内容的变化在 diff 里必然表现为数据表的一行增删。

### 1.3 现状基线（2026-12-02）

本契约描述的是**目标状态**。落地前的现状与之相反，逐条列在此处，避免把契约读成现状：

| 面 | 现状 | 取证 |
| --- | --- | --- |
| 可运行性 | 现有便携包**跑不起来**：包内 Qt5 DLL 为 0、无 `platforms/`、无 MinGW 三件套，而 exe 导入表要求它们 | `objdump -p package/SoundBridge_portable_v3/SoundBridge.exe`；根因 `cmake/package_portable.cmake:33-34` 把 `windeployqt` 指向 `build/app` |
| 体积 | 64 文件 / **256 MB**，其中 133 MB DLL 里 97.5 MB 从未被加载（boost 26 个零引用） | 导入闭包实测 16 个非系统 DLL / 58.94 MB |
| 构建配置 | **全仓库只有 Debug**：`dist/` 只有 `windows_x86_64_gcc_debug`，SDL2 只有 `SDL2d.dll`；CI 缓存键与 README 三处配置全为 Debug | `ls sdk/3rdparty/dist/`、`.github/workflows/sdk-windows.yml:64-67` |
| 许可 | ffmpeg 以 `--enable-gpl --enable-version3 --enable-nonfree` 构建，`config.h` 自标 `nonfree and unredistributable` | `sdk/3rdparty/ffmpeg-4.4.4/build.sh:32-34` |
| 版本 | 无真源：`CMakeLists.txt:2` 无 `VERSION`，`app/main.cpp:106-107` 无 `setApplicationVersion`，无 `.rc`、无 `.ico` | 全仓 `find -iname "*.ico"` 零命中 |
| 发布 | `sdk-windows.yml` 无 tag 触发、无 artifact 上传 | `.github/workflows/` |
| 许可文本 | 包内**零许可文本**；根 `LICENSE` 为 MIT；仓库 0 个 `NOTICE` | `docs/research/packaging-license-facts.md` |

## 2. 版本与构建配置

### 2.1 版本真源

- 根目录 **`VERSION`**：单行、无前导 `v`、无空行、LF 结尾。初值 **`0.1.0`**。
- 语义：**SemVer 2.0.0**。`0.x` 是唯一允许回调 minor 的诚实声明——1.0.0 发出去就不可能退回 0.x。
- 预发布：只允许 `-rc.N`（`0.2.0-rc.1`）。不引入 `+build` 元数据（它不参与排序，却会污染文件名字符集）。

**不用 `project(... VERSION)` 的理由**：`app/CMakeLists.txt:3` 又调用了一次 `project(SoundBridge)`，子目录内 `PROJECT_VERSION` 被重置；且 `:52` 用 `${PROJECT_NAME}` 命名 exe，去掉嵌套 `project()` 就得把该行改成字面量，打断所有写死 `SoundBridge.exe` 的脚本。纯文本 `VERSION` 另有两个附带收益：NSIS 可 `!define /file` 直读、CI 可 `cat`——少一条可偏离的传递链。

### 2.2 派生链

```
VERSION ──configure_file──> <build>/sb_version.h ──┬──> C++（setApplicationVersion / 日志首行）
                                                  └──> <build>/version.rc ──windres──> exe .rsrc
```

**单一字面量的判据**：`sb_version.h` 是唯一生成物，`.rc` 与 C++ 都 `#include` 它。任何一处出现硬编码版本号即失败（`PKG-A10`）。

- 生成物落**构建目录**，不入库；`.gitignore` 不需改。
- `windres` 由 CMake **自动解析**（`CMAKE_RC_COMPILER` 指向工具链的 `windres.exe`），不需要手工指定——已用最小工程实测：`project(probe2 CXX)` + 只指定 gcc/g++ 即得到 `.rsrc` 段，且单个生成头同时被 C++ 与 `windres` 消费成功。
- **`CMAKE_RC_FLAGS` 必须含 `--codepage=65001`**，作用域限 `app/` 子目录，不进共享工具链。同一份 UTF-8 `.rc`，默认读回 `鏈湴闊充箰鎾斁鍣?`（GBK 误读），加旗标才读回 `本地音乐播放器`。这个坑不报错、只乱码，不实测发现不了。

### 2.3 tag 语义

- tag 名 = `v` + `VERSION` 全文（`v0.1.0`、`v0.2.0-rc.1`）。
- **tag 是镜像，不是真源**。真源永远是 `VERSION`；tag 与它不一致时以 `VERSION` 为准，且流水线必须失败（§7.4 G1）。
- 已推送的 tag 不改写、不删除（`src-deps-*` 另有「永不删除」的更强约束，见 §6.3）。

### 2.4 exe 元数据

| 字段 | 值 | 说明 |
| --- | --- | --- |
| `FILEVERSION` / `PRODUCTVERSION` | 四段（`MAJOR,MINOR,PATCH,TWEAK`，tweak 恒 `0`） | 数值字段只能是四段；预发布信息只在字符串字段可见 |
| `ProductName` | `SoundBridge` | |
| `FileDescription` | `SoundBridge 音乐播放器` | 中文，依赖 `--codepage=65001` |
| `CompanyName` | **留空** | 无法律实体；填一个不存在的公司比留空更糟 |
| `LegalCopyright` | `Copyright (c) 2023 weitping` | **逐字**对齐 `LICENSE:3`，不另造「contributors」 |
| `OriginalFilename` / `InternalName` | `SoundBridge.exe` / `SoundBridge` | 供卸载器比对与将来签名引用 |
| `FileVersion` / `ProductVersion`（字符串） | `VERSION` 全文 | 预发布后缀只在此可见 |

**版本的用户可见面只有两处**：exe 属性页、日志首行。**不加关于对话框**（`app-ui-spec.md` §10「关于对话框」条目明确界外）。日志首行固定为：

```
SoundBridge <SB_VERSION> starting (Qt <qVersion()> runtime, <Debug|Release> build)
```

带运行期 `qVersion()` 是刻意的：本图头号已证故障就是「包里缺 / 装错 Qt DLL」，编译期版本与运行期不一致是这类问题唯一能从日志直读的信号。

### 2.5 构建配置与 3rdparty dist

- `CMAKE_BUILD_TYPE` ∈ {`Debug`, `Release`}；`CMAKE_TARGET_3RDPARTY_NAME` 含 build type ⇒ 两种配置各自对应一份 dist（`windows_x86_64_gcc_debug` / `windows_x86_64_gcc_release`）。
- **发布只用 `Release`**。Debug 包不可发布（调试运行时 ABI 不兼容、体积翻倍、含 `assert`）。
- Release 侧白名单里 `SDL2d.dll` 必须换成 `SDL2.dll`（占位符 `${SDL2_NAME}`，见 §3.1）。

## 3. 依赖集与产物

### 3.1 白名单

**`cmake/package_whitelist.txt`：22 行 = 20 个 DLL + exe + `qt.conf`**，分 10 类。打包脚本按本表逐项拷贝，`windeployqt` **不参与决策**（其默认集含 32.25 MB 可证无用项，见 §3.2）。

| 类 | 文件 | 依据 | Debug 实测 | Release 预估 |
| --- | --- | --- | --- | --- |
| 本体 | `SoundBridge.exe` | — | 50.2 MB | ≤ 14 MB |
| 配置 | `qt.conf` | 插件根 = exe 目录 | 1 KB | 1 KB |
| Qt 运行时 | `Qt5Core.dll` `Qt5Gui.dll` `Qt5Widgets.dll` | exe 直接导入 | 25.57 MB | 25.57 MB |
| 平台插件 | `platforms/qwindows.dll` | 缺则进程起不来（"could not find or load the Qt platform plugin windows"） | 2.72 MB | 2.72 MB |
| 样式插件 | `styles/qwindowsvistastyle.dll` | 缺则**静默回落 Fusion**——视觉契约变化，不是崩溃 | 0.30 MB | 0.30 MB |
| 图像插件 | `imageformats/qjpeg.dll` `imageformats/qico.dll` | 唯一会让外部文件进进程的路径是封面（§10 界外但必然落地）；删它等于给未来埋静默失败 | 0.54 MB | 0.54 MB |
| MinGW 运行时 | `libgcc_s_seh-1.dll` `libstdc++-6.dll` `libwinpthread-1.dll` | exe 直接导入 | 1.48 MB | 1.48 MB |
| 解码 | `avcodec-58.dll` `avformat-58.dll` `avutil-56.dll` `swresample-3.dll` | exe 直接导入 | 16.43 MB | ≤ 18 MB |
| 编解码 | `libFLAC.dll` `libFLAC++.dll` `libvorbis.dll` `libvorbisfile.dll` `libogg.dll` | exe 直接导入（`libFLAC++` / `libvorbisfile` 是直接导入，不是传递） | 4.09 MB | ≤ 4 MB |
| 音频输出 | `${SDL2_NAME}` | exe 直接导入（Debug `SDL2d.dll` / Release `SDL2.dll`） | 11.38 MB | ≤ 2 MB |

- 每行 `#` 前缀写依据，改依赖集只改数据行。
- **不放通配**（`Qt5*.dll` 即「再想想」）：通配会让新增模块静默进包。
- `avfilter` / `avdevice` / `swscale` 不在表内：`sdk` / `app` 内 grep 零命中，exe 导入表也没有（#400 已从构建口径裁掉）。

### 3.2 明确不随包

| 项 | 体积 | 理由 |
| --- | --- | --- |
| `boost_*.dll` ×26（debug + release 两套） | **93 MB** | 导入闭包零引用（SDK 静态链入，exe 内 `boost::log` 命中 438 次），是「133 MB DLL 里 97.5 MB 从未被加载」的主项 |
| `opengl32sw.dll` | 19.95 MB | 软件光栅化 OpenGL；本应用是 Qt Widgets 栅格绘制，无 GL 表面 |
| `libGLESv2.dll` + `libEGL.dll` + `D3Dcompiler_47.dll` | 10.11 MB | ANGLE 及其着色器编译器，同上无 GL 上下文 |
| `Qt5Svg.dll` + `qsvg` + `qsvgicon` | 0.71 MB | 应用零 SVG（`app/res.qrc` 与 `style.qss` 只引用 PNG，`grep -i "\.svg" app` 零命中） |
| `qgif qicns qtga qtiff qwbmp qwebp` | 1.46 MB | 无任何代码路径加载这些格式 |
| `libvorbisenc` / `libzlib1` / `libg3log*` | — | 无人导入（编码路径不用；zlib 静态编入 avcodec；日志后端是 `boost_log`） |
| `avfilter-7` / `avdevice-58` / `swscale-5` | — | 零引用，且 GPL-only 滤镜的宿主（#400） |
| `music/` 回归素材 | 74 MB | SDK 回归素材（`.nsp` / `.wsig` / `.mkv`），不是示例曲目；改由 `music/README.txt` 占位（§4.4） |

`libFLAC*` / `libvorbis*` / `libogg` 与 avcodec 内置解码器**功能重复但保留**：`libFLAC++.dll` 是 exe 的直接导入（SDK 有独立的 FLAC 提取器路径），裁撤要改 SDK 解码路径，登记为 SDK 欠账，本契约不裁。

### 3.3 插件解析

产物根放一行 `qt.conf`：

```ini
[Paths]
Plugins=.
```

**不用 `windeployqt` 的 `qt_prfxpath` 补丁**：它本质是改写 `Qt5Core.dll` 的二进制，不可审计、不可复现；`qt.conf` 是明文、可 diff、可在包内直接读。生效判据：删掉 `platforms/` 应报 "could not find or load the Qt platform plugin windows"，放回正常（说明确实按 `qt.conf` 找，而不是回落到编译期前缀）。

### 3.4 flavor 判据

- 白名单**不区分 flavor**，flavor 由 `CMAKE_BUILD_TYPE` 决定（`${SDL2_NAME}` 占位符）。
- **「包内出现 `-d-` 依赖或 `SDL2d.dll`」是硬失败，不是过滤项**。判据不是「把它删掉」，而是「它不该被生成」：出现了说明构建配置与打包配置不一致，删掉只会把不一致藏起来，运行期变成随机崩溃。
- **否决「按文件名 `-d-` 过滤 dist」**：它会把 Debug 构建一起弄坏（Debug 包正当需要 `-d-` 依赖），且对 `SDL2d.dll`（无 `-d-` 模式）无效——现有包正是从这条缝里漏过去的。

### 3.5 体积预算

| 口径 | 上限 | 依据 |
| --- | --- | --- |
| stage 目录（压缩前） | **≤ 70 MB** | 分项上限之和：exe 14 + Qt 26 + 插件 4 + MinGW 2 + ffmpeg 18 + codecs 4 + SDL2 2 |
| 便携 zip（deflate） | **≤ 36 MB** | deflate 对 PE 约 0.5 |
| 安装器 setup（LZMA solid） | **≤ 28 MB** | LZMA solid 约 0.35 |

相对今天 256 MB，stage 降幅约 **73%**。`music/` 的 74 MB 已裁，不计入预算。

**超限处置顺序（严格按序，前一步不奏效才走下一步）**：

1. 先确认构建配置：是不是 `Release`、有没有 debug 残留、`qt.conf` 是否生效（未生效会让 Qt 回落到编译期前缀，看起来像「多带了东西」）。
2. 再裁组件：唯一还没裁的大项是 `libFLAC*`，要动 SDK ⇒ 不做。
3. 再换压缩：zip deflate → LZMA。
4. 然后**停手并报备**。**禁止拿 Qt 插件开刀**——`platforms/qwindows` 缺了进程起不来，`styles` 缺了静默变外观，`imageformats` 缺了是未来的静默失败。宁可超限并公开说明，不做「用户看不出但会出事」的减法。

release 侧分项数字目前是**预估**（release dist 尚不存在）；首次 Release 构建后回填，若某项显著超出，按上述顺序处理，**不回头改预算数字**。

**回填（2026-12-03，首次发布干跑 `46943426319`，Release dist + NSIS 3.10 + 7-Zip）**：

| 口径 | 实测 | 预算 | 偏差 |
| --- | --- | --- | --- |
| stage 目录 | **76.32 MB**（36 个文件） | 70 MB | +6.32 MB（+9%） |
| 便携 zip（`7z -tzip -mm=Deflate -mx=9`） | **36.78 MB** | 36 MB | +0.78 MB（+2%） |
| 安装器 setup（LZMA solid） | **27.31 MB** | 28 MB | −0.69 MB |

分项偏差的**唯一主因是 exe**：实测 22.40 MB，预估 14 MB（+8.4）。已按处置顺序走过前两步：第 1 步确认构建配置无误——`CMAKE_BUILD_TYPE=Release`、链接的是非 `-d` 的 Boost 静态库（`libboost_log-mgw7-mt-x64-1_81.a` 等 8 个）、`strip` 后只减 1.37 MB（6 个 debug 节），因此**不是 debug 残留也不是符号膨胀**，是静态链接 Boost.Log 与 Qt 头模板实例化后的真实代码量；第 2 步唯一可裁项 `libFLAC*` 按 §3.2 不裁。第 3 步（zip 换 LZMA）**判定不可用**：zip 里的 LZMA 条目 Windows 资源管理器不认，"解压即用"的便携包会变成必须先装 7-Zip，属于「用户会出事」的减法。故停在**第 4 步：超限并公开说明**——数字写进 Release 正文的「已知限制」，自动检查只在 2 倍预算处硬失败（防退回 256 MB）。判据落点：stage 在 `scripts/verify_package.ps1` 的 `PKG-BUDGET`，zip 与 setup 在发布流水线的 `Size budget report` 步骤。

### 3.6 stage 结构

```
<stage>/
  SoundBridge.exe
  qt.conf
  Qt5Core.dll  Qt5Gui.dll  Qt5Widgets.dll
  platforms/qwindows.dll
  styles/qwindowsvistastyle.dll
  imageformats/qjpeg.dll  imageformats/qico.dll
  libgcc_s_seh-1.dll  libstdc++-6.dll  libwinpthread-1.dll
  avcodec-58.dll  avformat-58.dll  avutil-56.dll  swresample-3.dll
  libFLAC.dll  libFLAC++.dll  libvorbis.dll  libvorbisfile.dll  libogg.dll
  <SDL2 名>
  music/README.txt
  LICENSE
  THIRD-PARTY-NOTICES.txt
  licenses/            ← 10 份
  portable.marker      ← 仅便携 zip（§4.1）
```

stage 的完整内容 = 白名单 22 + 许可 12（`LICENSE` + `THIRD-PARTY-NOTICES.txt` + `licenses/*` 10 份）+ `music/README.txt` + 可选 marker。**不在这四组里的文件即未认领项**（`PKG-A9`）。

## 4. 运行形态

### 4.1 判定

- **`<exe>/portable.marker` 存在 ⇒ 便携态；否则安装态。缺省是安装态。**
- fail-safe 方向是刻意的：marker 丢失时宁可把状态落到 `%APPDATA%`，也不往可能不可写的目录写。
- **否决「按目录可写性推断」**：可写性随 ACL、只读 U 盘、OneDrive 占位而变，同一二进制在不同机器走不同分支，故障无法复现。
- 同一二进制自适应，**不新增构建变体**。

### 4.2 状态落点

| 形态 | `QSettings` 落点 | 实现 |
| --- | --- | --- |
| 安装态 | `HKCU\Software\SoundBridge\SoundBridge`（**不变**） | 零改动 |
| 便携态 | `<exe>\SoundBridge\SoundBridge.ini`（`IniFormat`） | 启动期 `setDefaultFormat(IniFormat)` + `setPath(IniFormat, UserScope, <exe>)` |

- 六处无参 `QSettings`（`app/mainwindow.cpp:578/634/652/722/941/1021`）**一行不改**，只在启动期加两行。
- **安装态不改用 `%APPDATA%` 下的 ini**，理由是硬的：`QStringList` 在 `IniFormat` 下按逗号分隔存读，而 `library/favorites` 存的是绝对路径，Windows 文件名合法含逗号——路径里出现 `, ` 就会被切成两条。
- 便携态接受同一条限制并登记为已知代价（不修）。
- 键表本身（`app-ui-spec.md` §6.1）不因形态而变；写入档位（变更即写 / 关闭时）也不变。

### 4.3 日志落点

- 两形态都 `<exe>/log`；仅在不可写时兜底 `%LOCALAPPDATA%\SoundBridge\log`。
- 不对称是刻意的：**日志是诊断产物、跟二进制走**（用户拷走目录时日志一起走）；**状态必须活过卸载**（卸载默认保留设置）。两者语义不同，不强行统一。

### 4.4 曲库根

| 形态 | 优先级 |
| --- | --- |
| 便携态 | `AppUiPorts::musicDirectory` 注入 > `library/music_root` 键 > 默认探测（`<exe>/music` 存在则用，否则 `<exe>/../../music`） |
| 安装态 | 前两级相同；**不做默认探测**（空根 ⇒ 不扫描、不告警、不弹窗） |

- **空根守卫是硬要求**：`scanLibraryRoot()` 现无守卫（启动路径 `app/mainwindow.cpp:919→922`；`restartLibraryScan()` 的 `:956` 才有），而 `QDir("").absolutePath()` 会落到**进程工作目录**且 `.exists()` 为真——安装态首次启动会去扫 cwd。判据：安装态下 `addMusicDirectory` 零调用。
- 便携包放 `music/README.txt` 占位，使一级探测（`<exe>/music`）必然命中：用户把音乐放进该目录即开箱可用，不必赌解压后 `<exe>/../../music` 恰好存在。
- 「根为空」与「根存在但目录缺失」必须区分：前者静默（正常状态），后者按 `app-ui-spec.md` §3.5 走 Warning + 空列表、不弹窗。

**注（2026-12-12，地图 [#498](https://github.com/wt159/SoundBridge/issues/498) / 裁决 [#499](https://github.com/wt159/SoundBridge/issues/499)、[#502](https://github.com/wt159/SoundBridge/issues/502)）**：上列最后一条的「前者静默（正常状态）」**读作「不告警、不弹窗、不写 Warning、不阻塞」**，不含「界面不得有任何文字」。自本日起两档在列表区各有一条**状态标识**（`app-ui-spec.md` §8.13）：空根显示 `NO LIBRARY FOLDER`，根存在但目录缺失显示 `LIBRARY FOLDER MISSING` 并保留 Warning。形态判定与 §4.1 的判据不变——**安装态仍不做默认探测，空根仍是终态、不是错误**；文案只陈述配置事实，不构成告警通道，也不新增任何键。

## 5. 安装器

### 5.1 选型

**NSIS 3.10 + MUI2 + LZMA solid + Unicode**，脚本落 `installer/windows/SoundBridge.nsi`。

- 依据是实测：CI 的 `windows-2022` 镜像预装 NSIS 3.10 / Inno 6.7.1 / WiX 3.14 / 7zip；**本机三样都没装**（执行期需 `choco install nsis`，或只走 CI 验证）。
- 否决 WiX：per-user MSI 复杂且无企业分发需求。否决 Qt IFW：runner 未预装。否决 CPack+NSIS：仓库目前零 `install()` 规则。
- `cmake/` 只放模块、`package/` 被 `.gitignore:5` 忽略，都不能放源文件 ⇒ 新建 `installer/windows/`。

### 5.2 落点与权限

- `RequestExecutionLevel user`（**免 UAC**），`InstallDir $LOCALAPPDATA\Programs\SoundBridge`。
- 卸载登记写 `HKCU\Software\Microsoft\Windows\CurrentVersion\Uninstall\SoundBridge`。
- 顺带消掉一个下游问题：安装目录对当前用户可写 ⇒ `<exe>/log` 与 `<exe>/music` 探测在安装态天然可用，「`Program Files` 不可写」的压力不存在。

### 5.3 行为

| 项 | 决定 |
| --- | --- |
| 开始菜单 | **必建** |
| 桌面快捷方式 | **默认不勾** |
| 覆盖升级 | 直接覆盖，**保留数据与设置** |
| 卸载 | **默认保留设置**（`HKCU\Software\SoundBridge` 不删）；程序目录与卸载键删除 |
| 运行中安装 | `tasklist` 检测 `SoundBridge.exe` 并**提示退出**，**不杀进程**（杀进程会丢未落盘的设置） |
| 静默 | 支持 `/S` 与 `/D=` |
| 界面语言 | SimpChinese |
| 文件关联 | **不做**（Win10+ 由用户在「默认应用」显式选择；安装器写入只会污染「打开方式」） |

> **注记（2026-12-03）｜运行中卸载必须有判据（#412）**：
> 上表「运行中安装」一行只约束安装器。卸载侧原本没有任何检测，实测（`v0.1.0` 产物）会进入
> **半卸载**：`RMDir /r` 对被占用的文件静默跳过，而卸载键、开始菜单与 `uninstall.exe` 已先被删除，
> 于是「应用和功能」里没有入口、目录里也没有卸载器，用户只能手工删目录（残留 22 个文件 / 约 68 MB）。
> 现行为：`un.onInit` 复用安装侧的 `tasklist` 判定，运行中**拒绝卸载并保持安装完整**（交互式提示退出后
> 重试，不杀进程；静默 `Abort`）；`Section "Uninstall"` 在清理后校验目录是否已空，仍有文件时恢复
> `uninstall.exe`、保留快捷方式与卸载键，**不再产生「入口消失但文件还在」的中间态**。
> 一个必须记住的限制：`SetErrorLevel` 只作用于卸载器的内层副本（卸载器会把自己复制到 `%TEMP%` 再执行），
> 外部调用方拿到的是 launcher 的 `0`——脚本化场景**不能靠退出码判断成败**，只能判卸载后的实际状态。

### 5.4 许可呈现

- **不做「必须接受」的许可页**：MIT / LGPL 都不要求接受；对第三方文本要求「接受」可能被解读为**在 LGPL 之上附加限制**（LGPLv3 §10 禁止），反造风险。
- 改为 `MUI_FINISHPAGE_SHOWREADME "$INSTDIR\THIRD-PARTY-NOTICES.txt"`（**默认勾选**）+ 开始菜单「第三方许可」条目，满足 LGPLv3 §4a 的「显著通知」。
- 证据等级如实标注：NSIS 官方 MUI2 文档页当前 404，依据是 Wiki 实例与 MUI 脚本的 `ExecShell` 行为，属 wiki 级；退路是自定义 FinishPage 复选框。

### 5.5 签名

- 本契约**不要求签名**；SmartScreen 首启警告登记为已知代价（`PKG-M2`）。
- 预留三个挂钩点：exe、setup、**卸载器**。其中卸载器的成本容易被低估：签名需要「编译 → 装到临时目录 → 取卸载器 → 签名 → 用签名后的卸载器再编译」**两遍**。

## 6. 许可合规

### 6.1 义务主体（12 个）

| # | 组件 | 版本 | SPDX | 链接方式 | 进入二进制的证据 |
| --- | --- | --- | --- | --- | --- |
| 1 | SoundBridge 本体 | — | MIT | 本体 | `LICENSE:3` |
| 2 | Qt（Core/Gui/Widgets + 4 插件） | 5.14.2 | LGPL-3.0-or-later | 动态 | exe 导入表前 3 项 |
| 3 | FFmpeg | 4.4.4 | LGPL-3.0-or-later | 动态 | exe 导入 4 库 |
| 4 | FFmpeg 内 IJG 三文件 | 随 4.4.4 | libjpeg 条款 | 编入 avcodec | `CONFIG_FDCTDSP/IDCTDSP=1` |
| 5 | Boost | 1.81.0 | BSL-1.0 | **静态** | `linkLibs.rsp` 8 个 `.a`；exe 内 `boost::log` 命中 438 次 |
| 6 | zlib | **1.2.11** | Zlib | **静态编入 avcodec** | 全包无 `zlib1.dll` 导入；avcodec 内含 `inflate 1.2.11` |
| 7 | FLAC / FLAC++ | 1.4.3 | BSD-3-Clause | 动态 | exe 直接导入 |
| 8 | libogg | 1.3.5 | BSD-3-Clause | 动态 | `libvorbisfile` 的传递依赖 |
| 9 | libvorbis | 1.3.7 | BSD-3-Clause | 动态 | exe 直接导入 `libvorbisfile` |
| 10 | SDL2 | 2.28.1 | Zlib | 动态 | exe 直接导入（Release 为 `SDL2.dll`） |
| 11 | MinGW `libgcc_s_seh-1` / `libstdc++-6` | GCC 7.3.0 | GPL-3.0-or-later **WITH** GCC-exception-3.1 | 动态 | exe 直接导入 |
| 12 | MinGW `libwinpthread-1` | mingw-w64 | MIT | 动态 | exe 与 `avutil-56` 均导入 |

**三处「白名单反向枚举必漏」的项**：#5 只以静态库形式存在、#6 静态编入别人的 DLL、#1 是本体。所以必须有一份独立组件清单，不能从包内文件反推。

**两个「零义务」的确认**（防止审计时被误加，也防止将来悄悄复活）：`g3log` / `g3::LogMessage` 在 exe 内**各 0 命中**（日志后端是 `sdk/log/boost_log/`）；doctest 只在测试目标、不随包。二者在 notices 里以「不随包」显式排除。

### 6.2 随包布局

```
LICENSE                     ← 根 LICENSE 逐字复制（MIT）
THIRD-PARTY-NOTICES.txt     ← 唯一人类可读入口：中文正文 + 英文版权行，UTF-8 无 BOM 纯文本
licenses/                   ← 10 份逐字全文
  LGPL-3.0.txt  GPL-3.0.txt  GCC-Runtime-Exception-3.1.txt
  BSL-1.0.txt   Zlib.txt     Zlib-SDL2.txt
  BSD-3-Clause-FLAC.txt  BSD-3-Clause-libogg.txt  BSD-3-Clause-libvorbis.txt
  MIT-winpthread.txt
```

四条取舍：

1. **不合并成单文件**。LGPLv3 §4b 要求附 GPL 与本许可的副本，内联 674 行 GPLv3 会把 notices 变成不可读文本；更关键的是分文件才能做「逐文件存在 + 逐文件哈希」校验，单文件被截断发现不了。
2. **`licenses/` 用「许可名 + 组件后缀」**：FLAC / libogg / libvorbis 同为 BSD-3-Clause 但版权行与免责段落**逐字不同**（md5 `0c978edb` / `2004960d` / `714bafc2`），合并即违反「复现其版权声明」。
3. **不引入 Qt 自带 `LICENSE.LGPLv3`**：该文件 = Qt 版权前言 + FSF 正文；§4b 要的是 FSF 正文，Qt 的版权归属写进 notices 组件行。全包只留**一份** LGPLv3，不会出现两处近似文本各自漂移。
4. **格式**：`licenses/*` 一律 ASCII 原文逐字（不做换行归一）；notices 为纯文本、**禁用 Markdown 表格与链接语法**（要能在记事本里直接读，且安装器用 `ShellExec` 打开），文末注明「本文件为纯文本，请勿以 Markdown 渲染器阅读」。

体积：10 份全文 56.3 KB + `LICENSE` 1.1 KB ≈ 57.5 KB，占 70 MB 预算的 0.08%。

### 6.3 源码提供

**用固定 tag 的 Release 承载源码，不用 written offer。**

- tag **`src-deps-v1`**，独立于应用版本号，内容只随依赖版本变化：`qtbase-everywhere-src-5.14.2.tar.xz`（47.6 MB，实测 HTTP 200）、`ffmpeg-4.4.4.tar.xz`（9.1 MB，实测 200）、`SHA256SUMS`、`BUILDING.txt`（ffmpeg 的 configure 行 + 「未修改源码」声明 + 空的 `changes.diff`）。
- notices 给出固定 URL：`https://github.com/wt159/SoundBridge/releases/tag/src-deps-v1`。
- **为什么不用 written offer**：LGPLv3 §4d0 允许书面承诺（三年有效），但对个人项目是三年负债，且需要一个三年内不失效的收件地址。一次性上传约 56.7 MB，把长期义务换成一次性动作。
- **为什么 ffmpeg 必须给源码**：我们用的是**自定 configure 行**，二进制与 ffmpeg.org 官方产物不对应；FFmpeg 官方 checklist 要求「分发源码，无论是否修改」「源码必须与所分发二进制精确对应」「用文本文件说明如何编译」。
- **为什么 Qt 也给**：Qt 官方口径是「即使完全未修改也必须交付完整对应源码」；动态链接只免除「应用代码开源」，不自动免除源码交付。
- **版本漂移规则**：任一依赖升版 ⇒ 新建 `src-deps-v2` 并在 notices 改 URL；**旧 tag 永不删除**（删除即断链，等于撤销源码提供）。

> **注记（2026-12-03，归档前实测）**｜第一条里的「空的 `changes.diff`」与事实不符，**以上原文不改，以本注记为准**。
> 把 `ffmpeg-4.4.4.tar.xz` 与构建所用源码树（`sdk/3rdparty/ffmpeg-4.4.4/`）逐文件比对，7,455 个共有文件中
> **唯一实质差异是 `ffbuild/library.mak`**（其余 7,427 个仅行尾不同，27 个逐字节相同；仓库多出的 3,792 个
> 全是 `configure` 生成物与两个构建脚本）。差异内容：上游该文件的共享库规则走 MSVC 风格的
> `$(SLIB_CREATE_DEF_CMD)`，本项目自 `4535043ca`（2023-04-16，「添加 ffmpeg 在 Windows 上用
> bash.exe + mingw32 编译」）起在 `Windows_NT` 分支改用 `compat/windows/makedef` 生成 `.def`，
> 并把 `$(SHLIBOBJS)`/`$(STLIBOBJS)` 收入静态归档——2 处 hunk、+25/−2 行、**不含 `libav*` 代码改动**。
> 因此 `changes.diff` 非空且属**必须项**：漏掉它，「源码与所分发二进制精确对应」即为不成立。
> 已按此归档：`src-deps-v1` 附 5 件（两份 tarball、`changes.diff`、`BUILDING.txt`、`SHA256SUMS`），
> 补丁已在纯净解压包上验证 `patch -p1` 可干净应用并逐字节复现构建所用文件。Qt 侧无补丁，
> 归档 tarball 的 SHA256 与 Qt 官方 `.sha256` 一致（`48b9e792…b28a`）。
> **复核入口**：`python scripts/audit_src_deps.py --tarball <tarball> --tree <构建树> --diff-out <diff>`，
> 它做「tarball + diff == 构建树」的闭环证明；差异分类与本次人工核查一致（27 逐字节同 / 7,427 仅行尾 /
> 1 实质差异），产出的 diff 与本归档的 `changes.diff` 逐字节相同。依赖升版时先跑它，再建 `src-deps-v2`。

### 6.4 LGPLv3 五条落位

| 条款 | 落点 |
| --- | --- |
| §4a 显著通知 | notices「LGPL 组件声明」段 + 安装完成页默认勾选 + 开始菜单「第三方许可」+ README 一段 |
| §4b 两份全文 | `licenses/LGPL-3.0.txt` + `licenses/GPL-3.0.txt` |
| §4c 运行期版权显示 | **不适用**：本项目无关于对话框（`app-ui-spec.md` §10「关于对话框」界外），登记为已知状态 |
| §4d 可重链接 | 动态链接 + 同目录 DLL 可整包替换（exe 不校验签名/哈希）+ §6.3 源码附件 |
| §4e Installation Information | **不适用**：桌面 Windows 应用非 User Product；「运行重链接后的二进制」由 DLL 同目录替换满足 |

**必须写进 notices 的一句**（否则 §4a 落空）：可重链接的具体操作是「用同接口的修改版 DLL 替换安装目录中的同名文件，程序下次启动即使用新库」，而不是只说「允许反向工程」。

**GPL 连带不成立**：ffmpeg 为 LGPL-3.0-or-later 且以动态链接使用，`SoundBridge.exe` 属「work that uses the Library」，继续按 MIT 分发；根 `LICENSE` 不动、不加兼容性声明。但 `licenses/GPL-3.0.txt` **仍须随包**（§4b 引用），notices 必须写消歧句：

> 本包内含 GNU GPL v3 全文，原因是 GNU LGPL v3 第 4(b) 条要求随附该文本；本项目自身代码仍以 MIT 许可分发，不因该文件而适用 GPL。

反向约束：**不得重新引入 `--enable-gpl`**。若引入，唯一合法路径是把 `app/` + `sdk/` 整体转 GPLv3 并公开全部源码。

## 7. 发布流水线

### 7.1 文件与权限

- **新文件 `.github/workflows/release-windows.yml`，不复用 `sdk-windows.yml`**。首因不是耗时而是**权限**：后者由 `pull_request` 触发，给它 `contents: write` 等于让任意 PR 拿到写仓库的令牌。
- 仓库默认工作流令牌是**只读**（`default_workflow_permissions: read`）⇒ 发布 job 必须显式提权。
- `runs-on` **钉 `windows-2022`**（防 `windows-latest` 漂移）。

### 7.2 触发

- 只有 `push: tags: ['v*']`。
- `workflow_dispatch` 保留但**降级为干跑**：只到上传 artifact，永不创建 Release。

### 7.3 三 job

| job | runner | 权限 | 职责 | 耗时 |
| --- | --- | --- | --- | --- |
| `preflight` | ubuntu | 只读 | G1 / G2 / G3 | ~30 s |
| `build` | windows-2022 | 只读 | 造 dist → 构建 → ctest → 打包 → A1–A11 → 上传 artifact | 热 ~9 min / 冷 ~33 min |
| `publish` | ubuntu | **`contents: write`** | 下载 artifact → A12 → `gh release create --draft` | < 1 min |

**写权限与构建隔离**：`publish` **不 checkout、不跑仓库脚本**，只做 `gh release create`。即使构建被投毒也拿不到写令牌。

### 7.4 门禁

| 门禁 | 判据 | 执行者 |
| --- | --- | --- |
| **G0** | **#401 法务闸门关闭**（公开前）——`app/mainwindow.{h,cpp}` 的第三方 `All rights reserved` 头必须有合法处置（取得授权 / 重写 / 改终点），见 [#401](https://github.com/wt159/SoundBridge/issues/401) | 人 |
| G1 | `v$(cat VERSION) == $GITHUB_REF_NAME` | `preflight` |
| G2 | tag 的 commit 在 master 上（compare API `status ∈ {identical, behind}`），挡「从功能分支直接打 tag」 | `preflight` |
| G3 | 该 SHA 上 `sdk-windows` 与 `sdk-coverage` 均 success | `preflight` |
| G4 | **Release 配置**上 ctest 15/15 + `PKG-A1`–`PKG-A13` 全绿 | `build` |

- **master 无分支保护**（2026-12-02 实测 `gh api .../branches/master/protection` → 404）⇒ 「双平台绿」不能靠保护隐含保证，G3 是唯一兑现处。
- **G4 必须在 Release 配置上跑**：`assert` 被去掉、`-O2` 打开、整批 3rdparty DLL 都换了，Debug 全绿对 Release 不构成证据。已知风险：Release 配置的 15/15 **从未跑过**，首次大概率暴露真实缺陷；失败不得靠跳过用例规避。

> **注记（2026-12-03）｜源码归档的公开顺序**：`G0`–`G4` 都**不检查** `src-deps-v1` 是否已公开，但包内 `THIRD-PARTY-NOTICES.txt` 把它写成固定 URL——**公开的二进制若指向一个未公开的源码标签，源码提供义务即为未履行**，且这不会被任何自动判据发现。因此发布顺序固定为：先公开 `src-deps-v1`，再公开应用版本（或同时公开）。执行现状：`src-deps-v1` 已于 2026-12-03 公开（tag 在 `c3a00047d`，5 件附件，匿名下载已验证），`v0.1.0` 仍为草稿。
> **同日补记**：`src-deps-v1` 公开后即成为仓库的「Latest」（GitHub 按 `created_at` 取最新的非草稿非预发布，它的创建时间晚于 `v0.1.0`），且对「唯一已发布 Release」设 `--latest=false` **无效**（已实测被忽略）。故 `v0.1.0` 转公开时必须显式指定：`gh release edit v0.1.0 --draft=false --latest`，否则仓库首页会一直把源码归档显示为最新版本。
> **状态更正（2026-12-04）**：上一段的「执行现状」只描述 **2026-12-03 当时**——`v0.1.0`（`0d2ce64a7`）与 `v0.1.1`（`4979541a9`）此后均已公开，仓库 latest 现为 `v0.1.1`，`src-deps-v1` 不再是最新。原文保留不改，是为留下顺序决策当时的依据。
> **同日补记（2026-12-05）｜`v0.1.2` 已公开**：`v0.1.2`（tag 指向 `ab679ab38`）于 2026-12-05 公开，发布流水线 run `47491239535` 三 job 全绿（preflight / build / publish），转公开时显式带 `--latest`，仓库 latest 现为 `v0.1.2`。这是首个只含 UI 修复的补丁版：相对 `v0.1.1` 的唯一代码差异是 `311be2b91`（移除列表项固定高度，修复选中行与行槽错位）。附件体积 zip 36.78 MB / setup 27.31 MB，与 §3.5 记录值一致，预算口径不变。

> **更正（2026-12-05）｜`v0.1.2` 的差异范围以本条为准**：上一段「相对 `v0.1.1` 的唯一代码差异是 `311be2b91`」不成立。
> `git log v0.1.1..v0.1.2` 共 5 个提交，影响产物内容的是 `311be2b91`（`app/style.qss` 删 1 行）与 `VERSION` 升号（`ab679ab38`）；
> 同批还含 **`d47045b68`**（`release-windows.yml`：修正变更列表基线占位符未替换，并把守卫扩到 `${...}` 形态）——
> 它不改产物字节，却决定 Release 正文的变更列表生成，`v0.1.2` 正文「变更」段的两条正是修复后逻辑的产物；
> 其余为两处 doc 提交（`b8e17e33c` / `a5818d053`）。
> 打包配置（`cmake/`、`installer/`、`sdk/3rdparty` 构建输入）未变，故「打包行为结论可沿用」仍成立，「唯一差异」的表述作废。
> 上一段原文保留不改，是时点快照；差异核对与验收记录见 [#415](https://github.com/wt159/SoundBridge/issues/415)。

### 7.5 产物命名与结构

```
SoundBridge-<version>-win64-portable.zip
SoundBridge-<version>-win64-setup.exe
SHA256SUMS.txt
```

- `<version>` 取 `VERSION` **全文**（含 `-rc.N`），**不做 `-`→`_` 替换**：替换会让文件名与 `VERSION` 对不上，破坏肉眼核对。
- **zip 内不套同名目录**：Explorer「全部解压缩」会自动建同名文件夹，再套一层就双重嵌套；`portable.marker` 与 exe 同级，任何解压方式都成立。
- `SHA256SUMS.txt` 用 `sha256␠␠文件名` 格式，覆盖 zip 与 setup，**不含源码 tarball**（源码在 `src-deps-v1`，用另一份 `SHA256SUMS`）。

### 7.6 Release 正文

**`installer/windows/RELEASE_TEMPLATE.md` 六段固定结构**：安装 / 变更 / 已知限制 / 许可与源码 / 校验 / 已知风险。变更列表由 compare API 自动生成（基线用 `git ls-remote --tags` 取，避免为 85k 文件付 `fetch-depth: 0` 的全量克隆），过滤 `Merge ` 与 `ci:` / `docs:` / `chore:` / `test:` 前缀；首版无基线写「首个公开版本」。

**否决手写 `docs/release-notes/<ver>.md`**：两个入口等于两个真相源。

### 7.7 缓存

- release 前缀 **`3rdparty-rel-win-`**，debug 保持 `3rdparty-win-`。**前缀必须在第一个连字符后即分叉**：写成 `3rdparty-win-release-` 会让 release 命中 `restore-keys: 3rdparty-win-`，把 debug dist 恢复到 release 路径——目录名对、内容错，包能构建、能启动，运行期随机崩。
- 三层防护缺一不可：前缀分叉（配置）+ `build.sh` 的 `rm -rf "$prefix_dir"`（脚本）+ `PKG-A2` flavor 断言（产物）。

**注记（2026-12-03，#403 执行期更正）**：上一行的 `rm -rf "$prefix_dir"` **不能照字面实现**。`$prefix_dir` 是 Boost / FLAC / SDL2 / Ogg / Vorbis 共用的安装前缀，而 `sdk/3rdparty/CMakeLists.txt` 里 ffmpeg 排在 Boost 之后——整删会把本轮刚装好的 Boost 一并抹掉，报错要到链接阶段才出现。实际实现（`sdk/3rdparty/ffmpeg-4.4.4/build.sh` 与 `build_linux_arm.sh`）改为**逐文件删 ffmpeg 自己的安装物**：`bin/` 下的 `av*`/`sw*`/`postproc` DLL 与 `.lib`、`lib/` 下的同名库与 `pkgconfig/*.pc`、`include/` 下的八个头目录。防的目标不变（`make install` 不删已从 configure 移除的库），防护层级仍是三层，`PKG-A2` 仍是最终仲裁。

### 7.8 耗时基线

热缓存一轮实测 **6.4 min**（run `46390912426`：checkout 0.7 + setup 1.5 + build 2.4 + ctest 1.3 + 杂 0.5）。发布流水线因多出 Release 3rdparty 与打包，热 ≈ 9–11 min，冷 ≈ 32–38 min。仓库为 public ⇒ Actions 不计费 ⇒ **没有为省时间砍门禁的动机**。

## 8. 判据与验收

### 8.1 编号与执行器

- 编号 `PKG-<类><序号>`：`A` = 自动（脚本可判），`M` = 人工（必须人做并留证）。
- 共 **21 条**：`PKG-A1`–`PKG-A13`、`PKG-M1`–`PKG-M8`。
- 每条一个执行器，**一条判据只判一件事**（合并分句会让「红了是哪半条」不可判）。

### 8.2 A 类（自动）

| 编号 | 判据 | 执行器 |
| --- | --- | --- |
| `PKG-A1` | 包内 `*.dll` / `*.exe` / `qt.conf` 集合 == 白名单（**双向**：缺项与多项分别列出并失败） | `verify_package.ps1` |
| `PKG-A2` | flavor 一致：Release 下无 `*-d-*`、无 `SDL2d.dll` | 同上（`-ExpectRelease`） |
| `PKG-A3` | 包内导入闭包自洽：每个 PE 的非系统依赖都能**在包内**解析（不许回落到 Qt 安装目录） | 同上 |
| `PKG-A4` | `qt.conf` 存在且含 `[Paths]` / `Plugins=.` | 同上 |
| `PKG-A5` | 无音频素材：`music/` 只有 `README.txt`，包内无 `*.mp3|flac|ogg|wav|m4a|ape` | 同上 |
| `PKG-A6` | 许可文件集合 == `license_components.txt` 的许可列（双向） | 同上 |
| `PKG-A7` | `licenses/*` 逐文件 SHA256 == `license_checksums.txt` | 同上 |
| `PKG-A8` | notices 覆盖 12 主体，且无 `TODO` / `TBD` / `XXX`、无 Markdown 表格语法 | 同上 |
| `PKG-A9` | 无未认领文件：stage 全量清单 == 白名单 22 + 许可 12 + `music/README.txt`（+ 便携 marker） | 同上 |
| `PKG-A10` | 版本一致：包内 exe 的 `FileVersion` / `ProductVersion` == `VERSION`（四段归一），且包内 exe 的 SHA256 == 本次构建产物 | 同上 |
| `PKG-A11` | 安装 / 卸载结构冒烟：`/S /D=` 装到临时目录 → 文件集合 == stage、**无 marker**、卸载键与开始菜单项存在 → 卸载 → 目录清空、卸载键删除、设置键保留 | `smoke_install.ps1` |
| `PKG-A12` | 分发件结构：zip 无同名顶层目录、`portable.marker` 与 exe 同级、`SHA256SUMS.txt` 覆盖 zip 与 setup 且校验通过 | release workflow 内联 |
| `PKG-A13` | 数据表交叉一致：白名单每个二进制都在许可清单里有归属；许可清单引用的文本都在哈希清单里 | `verify_package.ps1 -DataOnly` |

**A11 不含「启动 GUI」**：CI runner 无交互桌面会话，GUI 启停不可靠（已证：缺 `platforms/qoffscreen.dll` 时进程停在致命对话框、不返回、不写日志，`timeout` 只见退出码 124）。启动能力由 `PKG-M1` / `PKG-M7` 的人工作业承担，A11 只判结构。

> **注记（2026-12-03）｜A11 追加两段卸载判据（#412）**：
> 原有 A11 只覆盖「应用未运行」的卸载，这正是它发现不了半卸载的原因。现追加：
> ① **运行中卸载必须被拒绝**——把 `ping.exe` 复制成 `SoundBridge.exe` 提供同名 shim 进程（仍然**不启 GUI**），
> 静默跑卸载后断言 12 秒观察窗口内安装树、卸载键、开始菜单与 `uninstall.exe` 一个都不变；
> ② **清理不完整时不得半卸载**——用 `FileShare::None` 独占包内 `SoundBridge.exe` 让 `RMDir /r` 失败，
> 断言卸载键与 `uninstall.exe` 都还在（用户仍能重试）。
> 两段都是**行为判据、不看退出码**（理由见 §5.3 注记）。**不新增编号**：这是同一条「安装/卸载结构冒烟」
> 链路上的分支，§8.1 的 21 条不变。

**A10 的取证陷阱**：`.VersionInfo` 在部分字段尾部会多显示一个 `X`（`0.1.0X`），原始 UTF-16LE 字节干净。脚本按 `^(\d+(?:\.\d+){2,3})` 提取前缀再做四段归一，不直接字符串相等。

### 8.3 M 类（人工）

前置：一台**干净机器**（无 Qt / MinGW / VC++ 运行库）；Win10 22H2 与 Win11 各一次。

| 编号 | 判据 | 留证 |
| --- | --- | --- |
| `PKG-M1` | 干净机器双击便携版可直接运行；日志首行含 `qVersion()` 且与预期 Qt 版本一致 | 日志首行截图 |
| `PKG-M2` | SmartScreen 首启表现如实记录（有无「更多信息 → 仍要运行」）——**登记不消除** | 截图 |
| `PKG-M3` | 安装落点 `%LOCALAPPDATA%\Programs\SoundBridge`；开始菜单有项；桌面默认**不建**；全程**无 UAC** 提示 | 截图 ×2 |
| `PKG-M4` | 形态隔离：同机先安装再解压 zip ⇒ 两形态状态互不污染（便携版不写注册表，安装版不读 ini） | 注册表导出 + ini 文件 |
| `PKG-M5` | 覆盖升级保留数据：旧版 → 改设置 → 升级 ⇒ 设置仍在；**运行中**跑安装器 ⇒ 提示退出且不杀进程 | 截图 + 日志 |
| `PKG-M6` | 卸载后残留审计：程序目录与卸载键消失；**设置键保留是刻意的**；`licenses/` 随目录删除 | 注册表导出 + 目录列表 |
| `PKG-M7` | 安装态首次启动**不扫进程工作目录**：曲库为空 ⇒ 列表为空、无告警；日志无「扫描 cwd」 | 日志 |
| `PKG-M8` | **公开前法务闸门**：`#401` 关闭（人工裁定），否则草稿不得转公开 | 票状态 |

M 类逐条勾在 Release 草稿说明里，**全部勾完且 M8 通过才允许转公开**。

> **注记（2026-12-03）｜`v0.1.0` 的实际覆盖，不把「已公开」读成「已全覆盖」**：
> 本轮在 **Windows 10 Pro 22H2（build 19045）** 上以发布产物实测，`M1`/`M3`/`M4`/`M6`/`M7`/`M8` 通过；
> `M5` 的静默路径（退出码 2、进程未被杀）与「设置跨安装→卸载→再安装保留」已实测，**弹框交互**未看。
> **`M2` 的 SmartScreen 表现未在实机会话中观察**，按「登记不消除」处理，登记在正文「已知限制」；
> **《前置》要求的 Win11 那一轮未做**。三项均随 `v0.1.0` 正文的「发布验收记录」如实登记。
> 另：验收过程暴露「**运行中卸载**」这一场景不在任何判据覆盖范围内（`A11` 与 `M6` 都以应用未运行为前提），
> 实测会进入半卸载状态（卸载入口与卸载器消失、目录残留约 68 MB），缺陷与补测建议见 #412。

> **注记（2026-12-04）｜`v0.1.1` 的覆盖，以及 `M2` 的实测形态**：`v0.1.1`（tag `4979541a9`）在同一台
> Win10 22H2 上以发布产物重跑 `M1`/`M3`/`M4`/`M5`/`M6`/`M7`/`M8` 全过（明细见该 Release 正文），
> **《前置》要求的 Win11 那一轮仍未做**。
> `M2` 已观察，且形态与预期不同：给安装器字节注入 MotW（`:Zone.Identifier`、`ZoneId=3`）后经 shell 执行链启动，
> 出现的是 Attachment Manager 的「**打开文件 - 安全警告**」（`无法验证发布者。你确定要运行此软件吗?`，
> 按钮 `运行(&R)` / `保存(&S)` / `取消`），**不是** SmartScreen 的「更多信息 → 仍要运行」；点「取消」会中止启动
> （调用方收到「操作已被用户取消」），同一二进制去掉 MotW 后 0.6 s 直接进入安装向导、无任何提示。
> 复现要点：`CreateProcess` 完全绕过该检查，`explorer.exe <exe>` 与 `ShellExec_RunDLL` 在本机均未触发，
> 只有 `ShellExecuteEx`（即 shell 执行链）会被拦——因此判这条必须走 shell 路径，否则会得出「没有任何提示」的错误结论。
> 至于拦截落在 AFS 还是 SmartScreen，取决于「检查应用和文件」的设置与信誉服务可达性；本机表现为 AFS，未进一步区分。

> **注记（2026-12-05）｜Win11 一轮已补做，`M1`–`M7` 全过，附三项环境偏离**：环境为 **Windows 11 专业版 26H2（build 26300）**，
> Hyper-V Gen2 虚拟机（4 vCPU / 启动内存 4 GB / 64 GB 动态 VHDX / vTPM），干净基线逐项核实：无 `C:\Qt`、`C:\Program Files\Qt`、
> `C:\MinGW`、`msys64` 与 VS 安装目录；已安装程序中 Qt / MinGW / VC++ 可再发行包零匹配；`System32` 只有 .NET CLR 内置的
> `vcruntime140_clr0400.dll` / `msvcp140_clr0400.dll`，`vcruntime140.dll` / `msvcp140.dll` 不存在。
> 验收对象为 **`v0.1.1` 的发布字节**（`sha256sum -c SHA256SUMS.txt` 两件均 OK），会话是非提权过滤令牌
> （Medium 完整性、`IsAdminRole=False`，UAC 全默认：`EnableLUA=1` / `ConsentPromptBehaviorAdmin=5`）。
> 结果：`M1`/`M3`/`M4`/`M5`/`M6`/`M7` 通过，`M2` 按「如实记录」观察，`M8` 不重做。关键量：便携版日志首行
> `SoundBridge 0.1.1 starting (Qt 5.14.2 runtime, Release build)`；`M3` 全程 `consent.exe` 未出现、落点
> `%LOCALAPPDATA%\Programs\SoundBridge`、开始菜单 3 项、桌面不建、HKLM 零写入；`M4` 双向隔离（便携版前后 `HKCU` 快照
> sha256 一致；植入冲突 ini 后安装版仍用注册表值，ini 的 mtime 与 sha256 一字未改）；`M5` 升级后设置快照 sha256
> `860A0EFA…4A795C` 前后完全一致，运行中跑安装器弹出两段提示（「请先退出程序再继续安装（安装器不会替你结束进程…）」
> 与「仍在运行，安装已取消」）、退出码 `2`、进程存活；`M6` 39 文件 / 72.85 MB 与 `licenses/` 全清、卸载键与开始菜单消失、
> 设置键逐字节保留；`M7` 首启日志 scan 关键词命中 `0`、空曲库无告警。
> **`M2` 在本机表现为「完全没有提示」**，与上一段注记的 AFS 形态不同：MotW 注入已复核（131 B、`ZoneId=3`），
> 经 `Start-Process`（`ShellExecuteEx`）启动后 6 秒内直接进入安装向导；已采集 `EnableWebContentEvaluation=1`、Defender 全开、
> `SmartScreenEnabled` 为空、Zone 3 的 `1806` 为空、`smartscreen.microsoft.com` 探测返回 `502`（代理网关）作为归因材料，
> **只登记不定因**。
> 三项环境偏离：① **26H2 的 ISO 存在介质缺陷**——El Torito UEFI 映像 `efisys.bin`（FAT12 / 1440 KB）内含 1,037,120 字节的
> 链式 stub（与 `cdboot.efi` 同大小），它要加载的 `\efi\microsoft\boot\bootmgfw.efi` 在该 ISO 上不存在（3015 KB 的
> `bootmgfw.efi` 被放在根目录，旁证为根目录的 `__chunk_data`），该盘在任何 UEFI 机器上都无法引导；关闭 Secure Boot 后
> 同样失败，可排除验签；② 因此 **Secure Boot 被关闭并在验收期间保持关闭**，且 vTPM 只有宿主机侧 `Enable-VMTPM` 成功记录，
> guest 内 `Get-Tpm` / `Win32_Tpm` 在非提权会话均「拒绝访问」，**不当作已验证**；③ **系统改用 `install.wim` + `bcdboot`
> 部署并注入 `unattend.xml`**（跳过 OOBE、建本地管理员、开自动登录与 PSRemoting），「干净机器」由上述基线核查保证，
> 而非由安装方式保证。三项都不改变判据对象（判的是 SoundBridge 安装包行为）与结论。明细与留证见
> [#414](https://github.com/wt159/SoundBridge/issues/414)。

> **注记（2026-12-05）｜`v0.1.2` 的双平台一轮已跑，`M6` 在 Win10 侧留了个「未验证」**：对象为 `v0.1.2` 发布字节
> （setup `644DDCC1…` / zip `A10B317B…`，两端哈希交叉一致）。Win11 侧见上一段注记；Win10 22H2 侧本轮
> `M1`/`M3`/`M4`/`M5`/`M7` 通过，`M2` 按「登记不消除」观察，`M6` **未验证**。关键量：`M4` 便携 ini
> 323 B→305 B（sha `22C92D2C…`→`6B2F942F…`）而 `HKCU` 结构化快照仍 `2f7a3675…`；植入冲突 ini 后安装版
> scan 关键词 0 命中、ini 字节与 mtime 一字未动。`M5` 0.1.1→0.1.2 升级后设置快照 `9a72cf44…` 逐字节一致
> （exe sha `87652D12…` 与便携包内二进制相同），运行中安装器两段提示 + `rc=2` + 进程存活。`M7` 空根
> 0 命中 / 同目录设为根后 `updateMusicList list size:2`（阳性对照，AAC ADTS 48000 Hz 10.048 s + WAV 16000 Hz 24.869 s）。
>
> 两条对判据本身有意义的观察：① **`M2` 的呈现高度依赖机器状态**——Win11 是「完全没有提示」，Win10 是
> 「被拦（`1223`）但拦截宿主 `ApplicationFrameWindow` 不渲染、无 Win32 子控件、读不到文案」，又与 `v0.1.1` 轮
> 记录过的 AFS `#32770` 对话框不同；该条只能登记，不能当稳定性判据。② **`M6` 的失败路径是确定的**：程序目录
> 被外部进程持有句柄时，`RMDir /r` 只清文件、不移目录（对该目录 `rename` 返回 `ERROR_SHARING_VIOLATION`），
> 而校验分支 `${FileExists} "$INSTDIR\*.*"` 对**已清空的目录**同样为真（`FindFirstFile` 会返回 `.`/`..`），
> 于是「回填 `uninstall.exe` + 保留卸载键与开始菜单」会稳定复现；判 `M6` 前应**先确认目录可删**，否则
> 测到的是 #412 的保护行为，不是「卸载失败」。明细与留证见 [#415](https://github.com/wt159/SoundBridge/issues/415)。

> **注记（2026-12-06）｜`M6` 的 Win10 侧「未验证」已由复验关闭，上一段的两条观察不因此改变**：
> 复验仍在同一台 Win10 22H2（build 19045）上进行，先确认目录可删——对 `%LOCALAPPDATA%\Programs\SoundBridge`
> 做 `rename` 往返成功（前一日同一操作返回 `ERROR_SHARING_VIOLATION 32`，说明持锁方是会话内进程，随进程退出释放）。
> 随后静默装 `v0.1.2`（`rc=0`、4.0 s、36 文件 / 76,374,275 B / 72.84 MB，`licenses/`、开始菜单三项、卸载键齐备），
> 再静默卸载（launcher `rc=0`）：**1.4 s 内程序目录消失**，`licenses/`、开始菜单项、卸载键一并移除，桌面快捷方式
> 全程未创建（`M3` 已判「桌面不建」）。设置树 `HKCU\Software\SoundBridge\SoundBridge` 卸载前后 sha256 均为
> `1b7b460c…`，**逐字节一致**；该值与上一段的 `2f7a3675…` 不同，差异只有一项——`M7` 阳性对照写入的
> `library\music_root`（`D:/workspace/SoundBridge/music`），复验后已删除，哈希回到 `2f7a3675…`。
> 唯一残留是 `%TEMP%\~nsu1.tmp`（0 字节，NSIS 自解压副本，不在程序目录内）。
>
> 结论：`M6` 在 `v0.1.2` 上**双平台齐**。上一段②的失败路径仍然成立，但它是「外部句柄在场」时的确定性行为；
> 操作顺序仍是「先验目录可删，再判 `M6`」，本次复验正是按这个顺序做的。留证见
> [#416](https://github.com/wt159/SoundBridge/issues/416)（程序目录、设置树导出与哈希均在 `D:/hyperv/win10/evidence/`）。

### 8.4 接入方式

**不新增 ctest 目标**（ADR [0017](../docs/adr/0017-app-ui-test-host-and-target-budget.md) 的 15 个不动）。

| 判据 | 接入点 | 何时跑 |
| --- | --- | --- |
| `PKG-A1`–`A10` | `package_portable` 目标的**最后一条 `COMMAND`**（失败即目标失败） | 任何人打包时 |
| `PKG-A13` | `sdk-windows.yml` 增一步 `verify_package.ps1 -DataOnly`（零依赖，约 +5 s） | PR |
| `PKG-A11` | `build` job 末尾（setup 建好后） | 发布 |
| `PKG-A12` | `publish` job 里、`gh release create` 之前 | 发布 |
| `PKG-M1`–`M8` | Release 草稿说明的清单 | 公开前 |

「打包」与「校验」因此**不可分离**：任何人打出来的包都已被 A1–A10 校验过。代价是**打包回归不能靠 PR 拦住**（PR CI 不装 `-FullQt`、也没有 Release dist），只能靠 A13 的静态半边 + 发布前的完整校验；这条缺口已登记，不假装不存在。

### 8.5 落地状态（2026-12-02）

**21 条判据全部不满足**——本契约是目标状态，当前仓库连可运行的包都产不出（§1.3）。落地按下表拆成七张图外执行票，**只有 X1 / X2 / X5 可独立合入**（其余三张各自依赖前置，见「前置」列）。

| 票 | 内容 | 覆盖判据 | 前置 |
| --- | --- | --- | --- |
| [X1 #402](https://github.com/wt159/SoundBridge/issues/402) | 版本真源与 exe 元数据 | `A10` | — |
| [X2 #403](https://github.com/wt159/SoundBridge/issues/403) | Release 3rdparty 可再分发重建 | `A2`（数据面） | — |
| [X3 #404](https://github.com/wt159/SoundBridge/issues/404) | 打包重写与依赖集收敛 | `A1`–`A5`、`A9`、`A10`、`A13` | X1、X2 |
| [X4 #405](https://github.com/wt159/SoundBridge/issues/405) | 许可合规随包 | `A6`–`A8` | X3 |
| [X5 #406](https://github.com/wt159/SoundBridge/issues/406) | 运行期形态（便携 vs 安装） | `M4` / `M7` 的前提 | — |
| [X6 #407](https://github.com/wt159/SoundBridge/issues/407) | NSIS 安装器与安装冒烟 | `A11`、`M1`–`M6` | X3、X4、X5 |
| [X7 #408](https://github.com/wt159/SoundBridge/issues/408) | Windows 发布流水线 | `A12`、`G1`–`G4`、`M8` | X1–X6 |

## 9. 界外与已知雾

**界外**（本契约不管，各属别的图）：

- 文件关联 / 默认程序注册（§5.3 已裁不做）。
- Linux 分发形态升级（deb / rpm / AppImage / Flatpak）；macOS 打包与公证。
- 应用内「检查更新」UI 与更新服务端；崩溃上报 / 遥测。
- 多语言安装界面（依赖尚未启动的多语言 effort）。
- 依赖静态链接（消灭 DLL 目录、单文件分发）。
- 代码签名（§5.5 预留挂钩，不在本契约）。
- 既有 `app-ui-spec.md` §10 界外项：视觉重设计、快捷键与 Tab 顺序、列表搜索/排序/重排、元数据编辑、封面加载。

**已知雾**（已登记，不阻塞）：

| 项 | 现状 |
| --- | --- |
| 应用图标 | 仓库零 `.ico`（`app/images/` 仅 18 个 PNG）⇒ exe 与安装器短期用默认图标。补图标需一份多尺寸 `.ico` + `.rc` 的 `ICON` 行 |
| 符号包 | Release 去 DWARF 后线上崩溃无法符号化 |
| 可复现构建 | zip 哈希随环境变，`SHA256SUMS` 只保证完整性 |
| 只读介质上的便携态 | ini 写失败按既有 `warnIfSettingsWriteFailed` 只写 Warning 日志，不额外设计 |
| zlib 1.2.11 来源 | 版本与仓库内 1.2.13 不符，来源不可追；建议 ffmpeg 重建时 `--disable-zlib` 或显式指向 1.2.13（只进重建清单，不改 §6.1） |
| 专利 | AAC / MP3 不受 LGPL 覆盖，公开分发存在专利风险（本契约不处置） |
| Qt 5.14.2 | 已 EOL；升级另起 effort |

## 10. 变更记录

- 2026-12-02：定稿。地图 [#390](https://github.com/wt159/SoundBridge/issues/390) 收口；十张子票的裁决凝为本文件，零代码。同时向 [`app-ui-spec.md`](app-ui-spec.md) 追加 §10 定向解除注记与四条形态指针注记（§6.1 / §6.3 / §8.10 / §9.2），既有行一字未改。ADR [0023](../docs/adr/0023-version-source-and-tag-mirror.md) / [0024](../docs/adr/0024-distribution-shape-and-runtime-state.md) 同批落地。

> **时点注记（2026-12-18，地图 #628 / 裁决 #631 · #632 / 落地 #633）**：本文件正文写于 2026-12-02，以下两处事实此后发生变化，原文保留不改：
> ① `master` 已于 2026-12-17（#579）启用 classic branch protection（required 仅 `invariants`、`enforce_admins=true`、禁 force push/删分支），§7.4 的「master 无分支保护」是 2026-12-02 的实测时点陈述、现已不成立；但 required 未包含 `sdk-windows`/`sdk-coverage`，双平台 success 仍由 G3 在打 tag 时兑现。
> ② `release-windows.yml` 的 `build` job 实际执行 ctest 15/15 + `PKG-A1`–`PKG-A11`（`PKG-A12` 在 `publish` job；`PKG-A13` 挂在 PR 的 `sdk-windows.yml` `-DataOnly` 步，非 `-DataOnly` 调用（含 `package_portable`）也先跑 A13），§7.4 表中 G4 的 `PKG-A1`–`PKG-A13` 为跨 job 合计口径。
