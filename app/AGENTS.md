# APP KNOWLEDGE BASE

## OVERVIEW
`app/` 是 Qt Widgets 壳层：负责窗口、按钮、列表、设置持久化，以及把 SDK 状态翻译成界面状态。

## WHERE TO LOOK
| 任务 | 位置 | 备注 |
|------|------|------|
| 启动与字体 | `main.cpp` | 创建 `QApplication`，处理 CJK 字体降级 |
| 主界面布局/交互 | `mainwindow.cpp`, `mainwindow.h` | 按钮槽、列表刷新、错误提示、QSettings |
| 列表投影（过滤 / 映射 / 编辑锚点 / 排序态） | `playlistview.cpp`, `playlistview.h` | 纯模型，不依赖 QWidget；主列表与面板只把 `PlaylistRow` 画出来 |
| SDK 适配层 | `playercontroller.cpp`, `playercontroller.h` | `soundbridge::PlayerCallbacks` 汇总成 `PlayerViewState` |
| 浮层（音量 / 播放列表面板） | `popuppanel.cpp`, `popuppanel.h` | `PopupPanel` 自绘 `Qt::Popup` 底座，`VolumePopup` / `PlaylistPopup` 两个子类；选型与删除 `mListMask` 的理由见 `docs/adr/0015-popup-base-and-list-mask-removal.md` |
| subtitle 文案状态（切歌守卫 / 常驻提示 / 优先级） | `subtitlestate.cpp`, `subtitlestate.h` | 纯状态无时钟；150 ms 定时器留窗口，超窗当事件喂入 |
| 歌词加载会话（`.lrc` 优先 / 内嵌兜底 / 重载判定 / 三态结果） | `lyricssession.cpp`, `lyricssession.h` | 文件读取走可注入 seam；`MainWindow` 只把结果交给 `LyricsView` |
| 视图状态派生（title / 时长 / 位置格式化） | `viewstate.cpp`, `viewstate.h` | `deriveViewState()` 由 `PlayerController::publishViewState()` 与测试 `inject()` 共用 |
| 资源样式 | `res.qrc`, `style.qss`, `images/`, `fonts/` | UI 资源入口 |

## CONVENTIONS
- UI 代码不要直接摸底层 audio/extractor；统一经 `PlayerController` 调 `soundbridge::Player`。
- 列表的可见行 ↔ 全局下标映射、过滤与一次性编辑锚点只归 `PlaylistView`（`playlistview.{h,cpp}`）；不要把这些平行状态重新写回 `MainWindow` 字段，主列表与面板都只消费它给出的 `PlaylistRow` 与落点。
- `PlayerController` 负责把 `std::string` 转成 `QString`，以及把播放状态整理成 `PlayerViewState`；不要把这些转换散回 `MainWindow`。
- `MainWindow` 里已有大量旧式 `connect(... SIGNAL ... SLOT ...)`；在这个目录内改动时先跟随现状，不混入另一套信号风格造成半新半旧。
- 浮层一律挂在 `PopupPanel` 底座上：`Qt::Popup` + 自绘，关闭时机（点外 / Esc）、焦点回触发按钮、上方空间不足翻转都在底座里，子类只管内容。定位算式归 `placeNearAnchor` / `fitPopupHeight` 纯函数（只吃矩形与尺寸，不碰控件/屏幕）；子类只覆写 `initialFocusWidget()` 回答初始焦点，不重写 `popup()`，也不在 `showEvent` 里写焦点。`QMenu` / 非模态 `QDialog` **不得作为浮层底座**，也不要新增第二套浮层机制（ADR 0015）。模态文件/目录选择（`QFileDialog`，入口 `btn_add` 系列）不属浮层范畴，见 `doc/app-ui-spec.md` §8.10 与 ADR 0015 追加注记。
- `mNowPlayingSubtitle` 的唯一文案来源是 `SubtitleState`（`subtitlestate.{h,cpp}`）：优先级 `SWITCHING` > 常驻提示 > 状态 / 错误文案只在模型里定义；`MainWindow` 不直接 `setText` subtitle，也不另存守卫 / 提示字段，只在模型输出变化时写 label（`syncSubtitleLabel()`）。150 ms `QTimer` 仍归窗口，超窗作为事件喂入。
- 歌词来源选择与加载只归 `LyricsSession`（`lyricssession.{h,cpp}`）：`.lrc` 优先、内嵌兜底、不合并与 UTF-8 BOM 剥离都在会话里；`MainWindow::updateLyrics` 只把三态结果交给 `LyricsView` 并记日志，不在窗口里缓存身份键 / 内嵌原文或直接读 `.lrc` 文件。
- `title` / `formattedDuration` / `formattedPosition` 的派生只归 `deriveViewState()`（`viewstate.{h,cpp}`）：生产由 `PlayerController::publishViewState()` 调用，测试注入 `inject()` 也调用同一函数；测试只操纵下标 / 时长 / 位置等原始事实，不手填派生串。
- 持久化项集中在 `QSettings` 的三个命名区：`window/*`（窗口几何与最大化）、`playback/*`（播放参数：模式、autoSkip、音量、静音）、`library/*`（曲库级本地状态：收藏集合）。键表以 `doc/app-ui-spec.md` §6.1 为准，新增键必须先登记。

## ANTI-PATTERNS
- 不要在 `MainWindow` 里直接维护播放状态真相源；以 `PlayerViewState` 为准。
- 不要把打包、DLL/so 路径、toolchain 细节写回 `app/README.md`；这些归根文档管理。
- 不要假设任意系统都有中文字体；`main.cpp` 已有字体回退逻辑，相关修改要保留跨平台兜底。
- **不要给同一个控件在 qss 与代码里各写一份字号 / 尺寸**：qss 会覆盖 `setFont`，而 `gridSize` 之类是按代码那一份量测的，两处取值不同就会出现「量测用 A、渲染用 B」（`#mListWidget` 踩过：qss `15px` 压掉代码 16 px，2026-12-11 审计 #474）。字号只在 `mainwindow.cpp` 一处声明。
- **跨 TU 共享 `QColor` 一律用 `extern const` + 引用绑定，不要值拷贝**：`QColor(int,int,int,int)` 只有在实参是字面量时才被常量初始化；一旦色值改由另一常量的 `red()/green()/blue()` 派生，它就是动态初始化，值拷贝可能先跑而拿到无效色（实测：播放竖条静默消失、`UI-V4` 稳定红。先例 `listrow::kAccent` → `MainWindow::kRow*` 引用绑定）。

## LOCAL CHECKS
```bash
cmake --build build --target SoundBridge
ctest --test-dir build -R sdk_player_tests --output-on-failure
```

## NOTES
- `app/README.md` 只说明资源来源；构建/运行/打包说明以仓库根 `AGENTS.md` 和 `README.md` 为准。
- 曲库根解析顺序：`AppUiPorts::musicDirectory` > `library/music_root` > 默认探测（`<exe>/music` 存在则用，否则 `<exe>/../../music`）；改启动目录或打包路径时要同时顾及构建态与 portable 运行（`doc/app-ui-spec.md` §8.10）。
- 这个目录文件不多，但职责与 SDK 明显不同，适合单独挂本地说明。
