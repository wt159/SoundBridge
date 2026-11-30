# 拖放与文件选择在 AppUiTests 底座下的可测性事实（票 #375）

> 本文件是**时点快照**（2026-11-30，`master @ 74409701e`），不是规格承诺，不做裁决。
> 只读调查：未改生产代码、未改 CI 配置、未新增 ctest 目标；探针源码与产物均在仓库外临时目录（`%TEMP%/sbprobe375`）。
> 目的：为地图 #374（曲库入口与文件接入）下的「文件选择机制」与「拖放语义」两张裁决票（#377 / #378）提供事实清单。
> 结论分级：**[已证实]**（本机探针 / 代码逐行可查）、**[文档推断]**（Qt 5.14.2 头文件与文档语义）、**[待运行验证]**。

## 0. 环境口径

| 项 | 事实 | 证据 |
|---|---|---|
| Qt | 5.14.2，MinGW 7.3.0 | `D:/Qt/5.14.2/mingw73_64`（与 #224 快照一致） |
| 平台插件 | `QT_QPA_PLATFORM=offscreen`，`qoffscreen.dll` 随测试 exe POST_BUILD 部署 | `app/CMakeLists.txt:64-77` |
| ctest 注册 | 第 15 个目标 `sdk_app_ui_tests`，`TIMEOUT 120`，`ENVIRONMENT "QT_QPA_PLATFORM=offscreen;SDL_AUDIODRIVER=dummy;LD_LIBRARY_PATH=..."` | `app/CMakeLists.txt:87-91` |
| CI | 两个 workflow 均不另设 `QT_QPA_PLATFORM`，offscreen 完全由 ctest `ENVIRONMENT` 属性承载 | `.github/workflows/sdk-windows.yml:131`、`sdk-coverage.yml` |
| 探针 | 仓库外一次性 exe（Qt Widgets + printf），`QT_QPA_PLATFORM=offscreen` 下运行，exit 0 | `%TEMP%/sbprobe375/probe.cpp` |

## 1. QFileDialog 可测性

### 1.1 静态函数行为

- **[已证实]** `getOpenFileNames` 在 offscreen 下模态阻塞：探针在 `QTimer::singleShot(500, ...)` 里对弹出的对话框 `close()`，静态函数才返回（返回空列表），进程正常退出。期间 `QApplication::topLevelWidgets()` 能找到该 `QFileDialog` 对象——offscreen 平台插件**可以**创建非原生文件对话框顶层件。
- **[已证实]** 程序化收尾的两条路一通一死：
  - `close()`（`QDialog::closeEvent` 走 reject）→ 静态函数返回空列表。**只能测「取消」分支，不能注入正选择**。
  - `accept()` / `done()` 在 Qt 5.14.2 的 `QFileDialog` 里被覆写为 **protected**（`qfiledialog.h:291-292`），外部无法调它们注入「已接受的选择」。
  - 程序化点击对话框内建 default 按钮无法收尾对话框：探针变体挂死 16 分钟无返回（负性事实；stdout 无输出、挂点未细分，标 [待运行验证]）。
- **[文档推断]** 静态函数在 Windows 原生会话下默认走原生对话框，offscreen 平台不提供原生文件对话框 helper，Qt 自动回落非原生实现；显式传 `QFileDialog::DontUseNativeDialog`（`qfiledialog.h:98`）是确定性保障而非 offscreen 下的必需品（探针显式传了，未做不传的对照实验）。

### 1.2 程序化驱动（不 exec）

- **[已证实]** `QFileDialog` 对象 + `setDirectory` + `selectFile` 后**不 `show()`/`exec()`**，直接 `selectedFiles()` 返回注入路径（探针返回 `C:/sbprobe/a.mp3`）。API 声明：`qfiledialog.h:121-122`。
- **[已证实]** 生产代码目前**零** `QFileDialog` 使用（grep `QFileDialog|getOpenFileNames|getExistingDirectory` 全 `app/` 无命中）——「文件选择机制」是全新代码，注入缝留不留在接缝层是设计自由度。

### 1.3 「测试里怎么注入假选择」候选方案

| 方案 | 做法 | 可注入正选择？ | 改生产？ | 级别 |
|---|---|---|---|---|
| A. 接缝层注入 | 生产把「选取路径」抽成可注入口（如 `AppUiPorts` 增字段或虚函数），测试直接给假路径列表 | 是 | 是（一次 app 层公开面改动，与 ADR 0016 双缝同构） | [文档推断] |
| B. 对象程序化驱动 | 测试自建 `QFileDialog`，`setDirectory`/`selectFile` + 读 `selectedFiles()`，走「返回值 → 下发命令」接缝 | 是（前提：生产把对话框构造与消费拆开） | 否（同上前提） | **[已证实]**（§1.2 探针） |
| C. 静态函数 + 定时器 `close()` | `QTimer` 收尾模态对话框 | 否（只能得空结果，测取消分支） | 否 | **[已证实]**（§1.1） |

## 2. QDropEvent 合成可行性

### 2.1 构造与直投

- **[已证实]** 公开构造：`QDropEvent(const QPointF&, Qt::DropActions, const QMimeData*, Qt::MouseButtons, Qt::KeyboardModifiers, Type = Drop)`（`qevent.h:639-641`）；`QDragEnterEvent(const QPoint&, Qt::DropActions, const QMimeData*, buttons, modifiers)`（`qevent.h:693-694`）；`QDragMoveEvent` 同样公开（`qevent.h:673-674`）。
- **[已证实]** `QMimeData::setUrls` 后 `formats()` 含 `text/uri-list` 与 `text/plain`，`hasUrls()==1`；直接构造 `QDropEvent` 并**直接调用** `w.dropEvent(&drop)` → 处理器收到 `mimeData()->text()`；`dragEnterEvent` 同理。无需事件系统参与。
- **[文档推断]** 直接调用 handler 绕过事件系统的 `acceptDrops` 门——文档语义是「只有接受最近一次 dragEnter/dragMove 的 widget 才会收到 drop 事件」（QDropEvent 类文档），直接调用不经过该投递链，因此合成事件既可用来测「未开启 acceptDrops 时无反应」，也可在实现后直投处理器。

### 2.2 当前接收面

- **[已证实]** `MainWindow` 无任何拖放处理器：grep `drag|drop|Drop|Drag|acceptDrops|setAcceptDrops` 全 `app/` 仅命中测试文件里无关的 `s6_dragging_slider_*` 用例名。`setAcceptDrops` 未被调用 → `acceptDrops` 保持默认 `false`（探针实测 `acceptDrops default=0`；属性声明 `qwidget.h:177`）。
- **[已证实]** `QListWidget` 干扰面现状为零：`mListWidget` 未设置 `setDragDropMode`，默认 `NoDragDrop`（`qabstractitemview.h:178-184`）。
- **[文档推断]** 将来若为「列表内拖动排序」开 `InternalMove`/`DragDrop`，其拖放走 `QDrag` 自带 MIME，与「外部文件拖入」（`text/uri-list`）不同源；两类判据应分开写，直投合成事件不经过 `QListWidget` 内建拖放路径。

## 3. 既有底座事实

- **musicDirectory 注入缝**：`AppUiPorts::musicDirectory`（`app/playerport.h:79-86`），空缺省 = `applicationDirPath() + "/../../music"`（`mainwindow.cpp:150-153`）。构造期 `scanSongs()`（`mainwindow.cpp:182` → `:847-858`）：目录存在 ⇒ 下发一次 `addMusicDirectory`；不存在 ⇒ 仅 Warning 日志 `dir not exist`，零命令零弹窗。测试用法：`AppUiTests.cpp:85-92`（`makeWindow` 注入）；`l6_missing_music_dir_no_scan_no_modal`（`AppUiTests.cpp:598-613`）验证缺失目录零命令。
- **FakeCommandPort 记录机制**：`app/tests/FakeCommandPort.hpp:18-49`——`QList<FakeCall> calls` 记「命令名 + 参数表」，`countOf` / `lastArgOf` 查询；`addMusicDirectory` 覆写在 `:62-65` 记录路径字符串。新增命令（如将来 addFiles 类）= `PlayerCommandPort` 增虚方法 + fake 覆写记录，记录型注入对新增命令零障碍（但改 `playerport.h` 公开面属生产改动）。
- **QSettings 隔离**：测试 `main()`（`AppUiTests.cpp:1713-1741`）与生产同名组织/应用名（`app/main.cpp:106-107`），但 `QSettings::setDefaultFormat(IniFormat)` + `setPath(IniFormat, UserScope, %TEMP%/app_ui_tests_<pid>)` 把落盘指到 pid 化临时目录——注释明确「只有 IniFormat 下 setPath 才生效；Windows 默认 NativeFormat 会写注册表」（`AppUiTests.cpp:1728-1734`）。每用例 `init()` clear+sync+remove ini 文件（`:246-253`），测试结束 `removeRecursively`（`:1740`）。
- **平台插件部署**：Windows 下 `qoffscreen.dll` 不在 windeployqt 默认集，缺它时进程停在致命对话框、零日志、ctest 只见 124（`app/CMakeLists.txt:64-77` 注释，#249 实测）。

## 4. 判据可表达性

### 4.1 拖放的「可见结果」

- **[已证实]** 控件属性层面完全可观察：列表行数/文案（`mListWidget`）、命令下发（`FakeCommandPort`）、`isVisible`/`geometry`——现底座 67 条判据已全程使用同类断言（`AppUiTests.cpp` 各区）。
- **[已证实]** `QWidget::grab()` 在 offscreen 可用（探针 100×40 非空 pixmap）。但底座纪律明确「不做像素宽度/文本像素度量」（`AppUiTests.cpp:11`）——像素级截图判据与现纪律相抵，是否放宽属裁决票事项。
- 结论：**拖放判据无需截图**，控件属性 + 命令记录两层即闭环；合成事件直投即可驱动，无平台插件依赖。

### 4.2 文件选择的「可见结果」

- 真正的障碍是**模态阻塞**而非像素遮挡：`exec()` 阻塞测试线程，阻塞期间任何断言（含截图）都无法执行；offscreen 无真实屏幕合成，「对话框挡住主窗口截图」这一担心在 offscreen 下不成立 [文档推断]。三层绕法：
  1. **不弹对话框**（推荐层级）：只测「对话框返回值 → 下发命令」这层接缝——`QFileDialog` 对象程序化驱动（§1.3 方案 B）或接缝注入（方案 A），命令断言走 `FakeCommandPort`，与现底座完全同构。
  2. **弹但定时器收尾**：只能覆盖「取消/空结果」分支（§1.1 方案 C），`accept` 注入被 protected 挡死。
  3. **非模态 `show()`**：对话框可 `findChild`、目录与选中可属性断言，但不覆盖「模态返回值」语义 [待运行验证]。
- **与 ADR 0015 的关系（中立记录）**：`QFileDialog` 是 `QDialog` 子类；ADR 0015 否决的是「非模态 QDialog 作为**浮层底座**」（`docs/adr/0015-popup-base-and-list-mask-removal.md` 考虑过的替代方案 b），不是禁止测试或生产出现任何 QDialog 族控件。文件对话框是否受同一浮层纪律约束，属 #377/#378 裁决范围。测试侧事实：QDialog 族控件可程序化驱动，不构成自动化障碍（§1.2）。

## 5. 结论一览

| # | 结论 | 级别 |
|---|---|---|
| 1 | offscreen 下 `getOpenFileNames` 模态阻塞；`QTimer`+`close()` 可收尾但只能得空结果 | 已证实 |
| 2 | `QFileDialog` 对象 `setDirectory`/`selectFile` 不 exec 直接读 `selectedFiles()` 可注入假选择 | 已证实 |
| 3 | `accept()`/`done()` 在 `QFileDialog` 为 protected，外部无法注入已接受选择 | 已证实（编译期） |
| 4 | `QDropEvent`/`QDragEnterEvent` 可公开构造并直投 handler；`QMimeData::setUrls` 产出 `text/uri-list` | 已证实 |
| 5 | `MainWindow` 零拖放处理器、`acceptDrops` 默认 false、`mListWidget` 默认 NoDragDrop——干扰面为零 | 已证实 |
| 6 | `musicDirectory` 缝 / `FakeCommandPort` 记录 / QSettings pid 化 ini 三件套现状即够用，新增命令零障碍 | 已证实 |
| 7 | 拖放判据：控件属性 + 命令记录即闭环，无需截图 | 已证实 |
| 8 | 文件选择判据：模态阻塞是障碍，遮挡不成立；「不弹对话框测接缝」最贴现底座 | 已证实 / 文档推断 |
| 9 | 内建 Open 按钮点击收尾失败的具体机制 | 待运行验证 |
