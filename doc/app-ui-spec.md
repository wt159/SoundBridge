# app 层界面契约

- 状态：定稿（2026-11-21）
- 来源：[地图：app 层 UI 契约](https://github.com/wt159/SoundBridge/issues/216)；决策票 [#217](https://github.com/wt159/SoundBridge/issues/217) / [#218](https://github.com/wt159/SoundBridge/issues/218) / [#219](https://github.com/wt159/SoundBridge/issues/219) / [#220](https://github.com/wt159/SoundBridge/issues/220) / [#221](https://github.com/wt159/SoundBridge/issues/221) / [#222](https://github.com/wt159/SoundBridge/issues/222)；判据票 [#223](https://github.com/wt159/SoundBridge/issues/223)；研究 [#224](https://github.com/wt159/SoundBridge/issues/224)
- 事实基线：`master @ b0543e3ce` + 2026-11-21 实跑截图（1200×720，SDL dummy 设备）
- 关系：SDK 公开契约仍以 [`player-state-contract.md`](player-state-contract.md) 为准；本文只覆盖 `app/`。既有 SDK 规格的既有行一字不动，只在该文件 §1 加一行纯新增指针。
- 术语：**界面状态**（`PlayerViewState` 的值）、**可见状态**（截图/控件属性可观察到的结果）、**判据锚点**（被本文锁定的 `objectName`）、**占位控件**（已存在但功能未实现的控件）。
- 增补（2026-11-21）：三控件转正来自地图 [占位控件转正](https://github.com/wt159/SoundBridge/issues/235) 下的决策票 [#238](https://github.com/wt159/SoundBridge/issues/238) / [#239](https://github.com/wt159/SoundBridge/issues/239) / [#240](https://github.com/wt159/SoundBridge/issues/240) / [#241](https://github.com/wt159/SoundBridge/issues/241) / [#242](https://github.com/wt159/SoundBridge/issues/242) / [#243](https://github.com/wt159/SoundBridge/issues/243) / [#244](https://github.com/wt159/SoundBridge/issues/244) 与研究 [#236](https://github.com/wt159/SoundBridge/issues/236) / [#237](https://github.com/wt159/SoundBridge/issues/237)。
- 增补（2026-11-30，地图 [#374](https://github.com/wt159/SoundBridge/issues/374)）：曲库入口与文件接入（打开文件/目录、外部拖放、曲库根配置与重扫），范围见 §8.10。
- 增补（2026-12-02，地图 [#390](https://github.com/wt159/SoundBridge/issues/390)）：Windows 分发契约另立 [`distribution-spec.md`](distribution-spec.md)。本文只在形态相关处追加指针注记（§6.1 / §6.3 / §8.10 / §9.2）与 §10 定向解除，既有行一字未改。

## 1. 边界、真相源与锚点

### 1.1 三层真相源

| 层 | 内容 | 谁写 | 谁读 | 本规格是否锁定 |
|---|---|---|---|---|
| 播放器事实 | 状态、当前曲目、时长、位置、错误码、播放列表 | `soundbridge::Player` 经 `PlayerCallbacks` 发出 | `PlayerController` | 否；以 SDK 规格为准 |
| UI 缓存 | `PlayerViewState` 的全部字段 | 仅 `PlayerController` 的回调实现 | `MainWindow` | 只锁**可见结果**，不锁字段结构 |
| 控件外观 | 按钮勾选、文本、列表行、滑块位置 | 仅 `MainWindow::renderPlayerViewState()` | 人 | 是；见 §2–§8 |
| 本地偏好 | 音量、静音、收藏集合 | `MainWindow`（经 `QSettings` 读写） | `MainWindow` | 是；见 §6.1 与 §8.4–§8.6 |

**注（2026-11-21，地图 [#235](https://github.com/wt159/SoundBridge/issues/235)）**：标题的「三层」指播放器侧的真相源链；本地偏好是并列的第四条，**不在这条链上**——它不进 `PlayerViewState`，也不由回调驱动（裁定见 ADR [0014](../docs/adr/0014-track-identity-and-favorites-ownership.md)）。因此不变量 2 对它不适用：界面写本地偏好是允许的，写播放状态仍然禁止。

三条不变量：

1. `MainWindow` 不直接持有 `soundbridge::Player`，只经 `PlayerController` 下发命令。
2. 界面不得反向写播放状态；控件点击只表达意图，结果以回调为准。
3. 回调在 SDK 单线程发出，跨到 UI 线程靠 Qt 队列连接按值拷贝；`renderPlayerViewState()` 只在 UI 线程执行。

### 1.2 本文锁定与不锁定

- **锁定**：可见结果（文案、勾选、列表标记、滑块位置）、判据锚点、持久化键名、错误文案分档。
- **不锁定**：`PlayerViewState` 的字段增删、`PlayerController` 的内部结构、具体像素与色值、控件实现方式（允许将来换实现，只要可见结果与锚点不变）。
- 字段语义若变化（例如新增字段并改变既有字段含义），必须回改本文；仅新增未被 UI 消费的字段不算破坏契约。

### 1.3 判据锚点

锚点即 `objectName`。**改名 = 破坏契约**；qss 选择器必须使用锚点，不允许指向不存在的名字。

| 锚点 | 类型 | 现状 | 角色 |
|---|---|---|---|
| `mListWidget` | `QListWidget` | 已有 | 曲目列表 |
| `mListMask` | `QWidget` | 已有（高度 0、隐藏） | 列表底部遮罩；不要求可见，但不得拦截鼠标 |
| `mDurationSlider` | `QSlider` | 已有 | 播放进度 |
| `mAutoSkipCheck` | `QCheckBox` | 已有 | 自动跳过开关 |
| `btn_previous` | `QPushButton` | 已有 | 上一首 |
| `btn_play` | `QPushButton` | 已有（checkable） | 播放/暂停 |
| `btn_next` | `QPushButton` | 已有 | 下一首 |
| `btn_favorite` | `QPushButton` | 已有 | 占位（§8） |
| `btn_mode` | `QPushButton` | 已有 | 播放模式 |
| `btn_menu` | `QPushButton` | 已有 | 占位（§8） |
| `btn_volume` | `QPushButton` | 已有 | 占位（§8） |
| `mNowPlayingTitle` | `QLabel` | **待补** | 当前曲目标题 |
| `mNowPlayingSubtitle` | `QLabel` | **待补** | 状态/错误副标题 |
| `mPositionLabel` | `QLabel` | **待补** | 已播放时间 |
| `mDurationLabel` | `QLabel` | **待补** | 总时长 |
| `mVolumePopup` | `QWidget`（`Qt::Popup`） | 新增 | 音量浮层容器 |
| `mVolumeSlider` | `QSlider` | 新增 | 音量 0–100 |
| `btn_mute` | `QPushButton`（checkable） | 新增 | 静音开关 |
| `mPlaylistPopup` | `QWidget`（`Qt::Popup`） | 新增 | 播放列表面板容器 |
| `mPanelList` | `QListWidget` | 新增 | 面板内的只读列表视图 |
| `btn_clear` | `QPushButton` | 新增 | 面板底部「清空整个列表」（§8.9） |
| `mPanelConfirm` | `QWidget` | 新增 | 面板内嵌确认条容器，默认隐藏（§8.9） |
| `btn_confirmClear` | `QPushButton` | 新增 | 确认条的确认按钮（§8.9） |
| `btn_cancelClear` | `QPushButton` | 新增 | 确认条的取消按钮（§8.9） |
| `btn_add` | `QPushButton` | 新增 | 「添加音乐」入口，弹 `mAddPopup`（§8.10） |
| `mAddPopup` | `QWidget`（`Qt::Popup`） | 新增 | 添加音乐菜单浮层容器（§8.10） |
| `btn_addFiles` | `QPushButton` | 新增 | 菜单项「打开文件」（§8.10） |
| `btn_addDir` | `QPushButton` | 新增 | 菜单项「设为曲库文件夹」（§8.10） |
| `btn_rescan` | `QPushButton` | 新增 | 菜单项「重扫曲库」（§8.10） |
| `btn_addUrl` | `QPushButton` | 新增 | 菜单项「打开 URL」（§8.11） |
| `mUrlPopup` | `QWidget`（`Qt::Popup`） | 新增 | URL 输入浮层容器（§8.11） |
| `mUrlEdit` | `QLineEdit` | 新增 | URL 文本输入框（§8.11） |
| `btn_urlConfirm` | `QPushButton` | 新增 | URL 浮层的确认按钮（§8.11） |
| `btn_urlCancel` | `QPushButton` | 新增 | URL 浮层的取消按钮（§8.11） |
| `mLyricsView` | `QWidget` 子类（`LyricsView`，自绘） | 新增 | 歌词区，占原封面位（§8.12） |
| `mEmptyHint` | `QLabel` | 新增 | 空列表的状态标识，叠层于 `mListWidget` 视口内居中（§8.13） |
| `mSearchEdit` | `QLineEdit` | 新增 | 列表过滤的查询输入，列表上方常驻（§8.15） |
| `btn_sort` | `QPushButton` | 新增 | 列表排序的入口与唯一指示，搜索行右端（§8.16） |
| `btn_moveUp` | `QPushButton` | 新增 | 面板底部操作条「上移一行」（§8.14） |
| `btn_moveDown` | `QPushButton` | 新增 | 面板底部操作条「下移一行」（§8.14） |

**注（2026-11-21，地图 [#235](https://github.com/wt159/SoundBridge/issues/235)）**：`btn_favorite` / `btn_menu` / `btn_volume` 三行的「角色」列保留时点原文（占位），现行角色以 §8.4–§8.6 为准；`mListMask` 行随死代码删除作废，见 §7 更正四。

「待补」由图外执行票补齐；补齐前，依赖这四个锚点的判据标「未满足」。

**注（2026-12-12，地图 [#498](https://github.com/wt159/SoundBridge/issues/498)）**：末行 `mEmptyHint` 标「新增」是**登记在先、实现随后**——本图零生产代码，锚点由图表外的执行票落地。落地前 `UI-L12` 标「未满足」、`UI-A1`（锚点集合比对）必然红，属预期；`AppUiTests.cpp` 的 `kAnchors` 常量同批追加。现役锚点计数 **34 → 35**。

**注（2026-12-13，地图 [#535](https://github.com/wt159/SoundBridge/issues/535) / 裁决 [#541](https://github.com/wt159/SoundBridge/issues/541) / [#542](https://github.com/wt159/SoundBridge/issues/542) / [#539](https://github.com/wt159/SoundBridge/issues/539)）**：上表末尾四行（`mSearchEdit` / `btn_sort` / `btn_moveUp` / `btn_moveDown`）为列表视图能力批量登记，现役锚点 **35 → 39**。上条（2026-12-12）的「末行 `mEmptyHint`」是**时点表述**，本批起表末为该四行，原文保留。

- 处理方式与 `mEmptyHint` 同批：**登记在先、实现随后**。本图零生产代码，四个锚点由图表外的执行票落地；落地前 `UI-A1`（锚点集合比对）必然红，`AppUiTests.cpp` 的 `kAnchors` 常量须**同批**由 35 追加到 39，属预期。
- 四条均**不新增注入缝**：`mSearchEdit` 是非模态 `QLineEdit`（`findChild` + `setText` 可驱动，与 §8.11 `mUrlEdit` 同理），三个按钮走 `click()`。`AppUiPorts` 仍四字段。
- 归属：`mSearchEdit` / `btn_sort` 在**主列表上方**（视图操作轴：过滤、排序）；`btn_moveUp` / `btn_moveDown` 在**面板底部操作条**（条目编辑轴：重排、删除、清空）。两轴各自成组，不混排（§8.14 / §8.15 / §8.16）。

### 1.4 文案语言

- 界面文案锁定为**英文**：`IDLE`、`NOW PLAYING`、错误文案（§5.2）、`Auto skip on error`、模式名（§4.4）、`Not implemented`。
- 不引入 `tr()` 与语言资源；中文只出现在日志与代码注释。
- 文案大小写与连字符按本文逐字取；改字视为破坏契约。
- **解锁控件文案（2026-11-21，地图 [#235](https://github.com/wt159/SoundBridge/issues/235)）**：`Volume: <n>%`（`<n>` 为 0–100 的十进制、无前导零）、`Volume: muted`、`MUTE`（`btn_mute` 文本）、`Favorite` / `Favorited`（`btn_favorite` 提示）、`Playlist`（`btn_menu` 提示）。`Not implemented` 不再是任何控件的提示文案。
- **列表编辑文案（2026-11-22，地图 [#260](https://github.com/wt159/SoundBridge/issues/260)）**：`CLEAR`（`btn_clear` 文本）、`CANCEL`（`btn_cancelClear` 文本）、`Clear all <n> tracks?`（`mPanelConfirm` 的提示，`<n>` 为剩余条数的十进制、无前导零，与 `Volume: <n>%` 同一格式约定）、`CLEAR`（`btn_confirmClear` 文本，与触发按钮同名，不引入第二套词汇）。`Delete` 键不设控件文案——键盘手势没有控件，且不为列表行增加装饰（§8.6「不显示序号、时长、收藏标记、失败标记」同精神）。
- **曲库入口文案（2026-11-30，地图 [#374](https://github.com/wt159/SoundBridge/issues/374)）**：`Add music`（`btn_add` 文本与提示）、`Open files`（`btn_addFiles` 文本）、`Set library folder`（`btn_addDir` 文本）、`Rescan library`（`btn_rescan` 文本）。四条均为按钮/菜单项文本，无前缀、无标点。剔除汇总文案 `N FILES IGNORED - UNSUPPORTED FORMAT` 属 subtitle 档，逐字定义见 §5.2 注记（`N` 为十进制、无前导零）。
- **歌词文案（2026-12-06，地图 [#427](https://github.com/wt159/SoundBridge/issues/427) / 执行票 [#438](https://github.com/wt159/SoundBridge/issues/438)）**：`NO LYRICS`（`mLyricsView` 在「有当前曲目但无可读歌词」档的占位，全大写、无标点，与 `IDLE` / `NOW PLAYING` / `SWITCHING` 同一大小写档）。无当前曲目时**不显示任何文案**，对齐 §2.5 的沉默口径。歌词正文与行文本逐字来自 `.lrc` 文件，属用户数据，不属锁定文案。
- **网络音频源入口文案（2026-12-06，地图 [#417](https://github.com/wt159/SoundBridge/issues/417)）**：`Open URL`（`btn_addUrl` 文本，与 `Open files` 同一句式）、`OPEN`（`btn_urlConfirm` 文本）、`CANCEL`（`btn_urlCancel` 文本）。后两条取**已在大写动作词表内**的 `OPEN` / `CANCEL`（`CANCEL` 与 `btn_cancelClear` 同词同写法），不引入第二套大小写词汇。`mUrlEdit` 的占位提示不属锁定文案。
- **空态文案（2026-12-12，地图 [#498](https://github.com/wt159/SoundBridge/issues/498)）**：`NO LIBRARY FOLDER`（档 1：未配置曲库根）、`LIBRARY FOLDER MISSING`（档 2：配置的目录不可用），分档与逐字见 §8.13。全大写、无标点、无连字符，与 `IDLE` / `NOW PLAYING` / `SWITCHING` / `NO LYRICS` 同一大小写档；名词取 `library folder`，与 §8.10 的 `Set library folder` 同词，不引入 `music folder` 第二套词汇。两档互斥，数据态**不显示任何文案**。属**状态标识**，不带动作指向（§10 第 9 条不解除，边界见 §7 更正十）。
- **列表视图文案（2026-12-13，地图 [#535](https://github.com/wt159/SoundBridge/issues/535) / 裁决 [#539](https://github.com/wt159/SoundBridge/issues/539) / [#540](https://github.com/wt159/SoundBridge/issues/540) / [#541](https://github.com/wt159/SoundBridge/issues/541)）**：
  - `NO MATCHES`（`mEmptyHint` 的第四档，判定见 §8.15）：全大写、无标点、无连字符，与 `NO LIBRARY FOLDER` / `LIBRARY FOLDER MISSING` / `NO LYRICS` / `IDLE` 同一大小写档。**只用于「曲库非空且查询零命中」**，不得复用于曲库为空的配置档（全量为空时「没有匹配」是假陈述）。
  - `SORT` / `SORT ASC` / `SORT DESC`（`btn_sort` 的三态文本）：全大写、无标点、**不用箭头字形**（`↑` / `↓` 不在本词表内，字体覆盖与 offscreen 文本断言都会多一条不确定项），不设 tooltip。三态是必要的：只有两态时第一下必须预先声称 `ASC`，而初始态无处安放。
  - `MOVE UP` / `MOVE DOWN`（`btn_moveUp` / `btn_moveDown`）：取**已在大写动作词表内**的动词式（`CLEAR` / `CANCEL` / `OPEN` / `MUTE` 同档），不引入 `UP` / `DOWN` 两字短式——短式会与排序方向指示（`SORT ASC` / `SORT DESC`）撞词，把「移动条目」与「排列顺序」两个概念混成一个词。
  - `mSearchEdit` 的占位符**不属锁定文案**（`mUrlEdit` 先例）：取值自由，判据不锁其文本；但不得写下一步建议、快捷键提示或按钮名（§10 第 9 条不解除）。搜索框**不设 tooltip**。

### 1.5 新增控件流程

1. 先在本文登记：锚点名、类型、角色、所属章节与判据。
2. 再改代码，并保证锚点与 qss 选择器一致。
3. 未登记的控件不得出现在界面上（判据 A1 的集合比对）。

## 2. 状态与时间

### 2.1 三态映射

| `PlayerState` | `btn_play` checked | subtitle | 其它 |
|---|---|---|---|
| `Playing` | `true` | `NOW PLAYING` | — |
| `Paused` | `false` | `NOW PLAYING` | — |
| `Stopped` | `false` | `IDLE` | 标题与时长**保留**，不清空 |

- 勾选状态只由最近一次状态回调决定；点击造成的瞬时勾选若与状态不符，在下一次回调时纠正。
- **停止态保留上下文**（裁定）：`Stopped` 不清标题、不清时长；「未在播放」已由 subtitle 的 `IDLE` 表达。代价是停止态会显示「上次那首」，这是有意为之。

### 2.2 错误文案的保留

- 错误 subtitle 一经写入，`onStateChanged` 不得覆盖，直到 `onTrackChanged` 清除。
- 同曲重播是否清除，取决于 SDK 是否发 `onTrackChanged`；本文不作额外承诺，判据只覆盖「换曲后清除」。

### 2.3 标题

- `title = playlist[currentTrackIndex]`（原样字符串）。
- `currentTrackIndex < 0`、`playlist` 为空或索引越界 → `—`（U+2014）。
- 标题不得由 UI 从路径重新拼装或截断；视觉省略由控件负责。

### 2.4 时间与进度条

- 格式：`mm:ss`，`mm` 为**总分钟数**（两位补零，≥100 原样），`ss` 两位补零；**不进位到小时**（3600 s 显示 `60:00`）。
- 时长为 0：两个标签均 `00:00`，滑块范围 `0..0`，位置回调不改变标签。
- 滑块范围：`0..floor(durationMs / 1000)`；滑块值：`floor(positionMs / 1000)`，仅在用户未按住滑块时回写。
- 拖动中：滑块值 = 用户当前位置；时间标签仍显示**播放位置**，不显示拖动目标（裁定：标签是「已播到哪」的读数，拖动预览属界外）。
- `sliderReleased` 时按滑块值 seek（秒粒度，`value × 1000 ms`）；seek 后标签由下一次位置回调更新。
- 位置大于时长（异常数据）：滑块值被控件钳制到最大值，标签仍显示回调原值。

**注记（2026-12-06，裁决 [#439](https://github.com/wt159/SoundBridge/issues/439)，地图 [#427](https://github.com/wt159/SoundBridge/issues/427) 第三个裁决）**：位置帧的**通道形态**已裁定为**保持单帧**——不新增 `positionChanged(qulonglong)` 窄信号，也不把 `playlist` / `trackIds` 改为共享只读。裁定依据是实跑数据而非推断（offscreen，`renderPlayerViewState` 计入渲染体，每档 2000 帧，2026-12-06 本机）：

| 曲目数 | 位置帧（身份不变） | 改列表那一帧 |
|---|---|---|
| 10 | 20.5 µs | 0.27 ms |
| 100 | 18.9 µs | 1.22 ms |
| 1000 | 18.5 µs | 11.1 ms |
| 5000 | 18.2 µs | 57.7 ms |

1. **位置帧成本与列表规模无关**（17.7–20.5 µs 无趋势，100 Hz 下折合约 0.2% 单核）；改列表那一帧线性随规模（≈11 µs/条），但只在列表真变时发生。原判断「千曲 = 100 Hz 全量深拷贝」不成立：`QStringList` / `QString` 隐式共享，值传递只是引用计数自增（实测 63 ns/次），列表比较在两侧同源时走 `QList::operator==` 的 `d == l.d` 快路径（1.8 ns）。
2. **同一帧经信号派发与直接调用的差值 < 1 µs**（18.6 vs 18.5 µs @1000 曲）。窄信号能省掉的是这几十纳秒，而 19 µs 的渲染体（滑块 / 两个标签 / 收藏态 / 歌词当前行）照旧要跑——收益与代价不成比例。
3. **单帧发布使「位置与身份同一次事件到达」结构性成立**：不存在「新会话已到、旧位置后到」的顺序窗口。若拆窄信号，该窗口必须另行定义顺序规则与 `uid` 校验（本票待裁问题 2 / 3 正是由此产生），而它今天不需要存在。

由此固定两条不变量，由 `UI-S11` 钉住：位置帧**只推行位置**（滑块值 / 位置标签 / 歌词当前行），**不重建列表、不改身份**（标题 / subtitle / 收藏键 / `currentTrackIndex` / 行状态标记）。

**重开条件**（任一成立即再立票，非「将来再看看」）：位置帧实测 ≥ 1% 单核（约 100 µs/帧 @100 Hz）；或位置帧上出现列表重建 / 读盘。

### 2.5 空列表

| 元素 | 期望 |
|---|---|
| 列表 | 空，无占位提示 |
| 标题 | `—` |
| subtitle | `IDLE`（若错误文案保留期则显示错误） |
| 时间 | `00:00` / `00:00`，滑块 `0..0` |
| 播放按钮 | `unchecked` |
| 上一首/下一首/播放 | 点击无可见变化（允许一次状态回调纠正勾选） |

不新增空状态引导文案（界外：§10）。

**注（2026-11-22，地图 [#260](https://github.com/wt159/SoundBridge/issues/260)）**：本表原本只描述「启动时无曲目」。列表编辑能力落地后，列表可能在**运行期**被删空，期望与本表逐字相同（标题 `—`、`IDLE`、`00:00`、播放按钮 `unchecked`），并且多一条：**面板若可见必须关闭**（§8.9）——否则会出现 §8.6 声明不存在的「空面板」。

**注（2026-12-12，地图 [#498](https://github.com/wt159/SoundBridge/issues/498) / 裁决 [#499](https://github.com/wt159/SoundBridge/issues/499)、[#501](https://github.com/wt159/SoundBridge/issues/501)、[#502](https://github.com/wt159/SoundBridge/issues/502)）**：本表首行（`列表 | 空，无占位提示`）与紧随的一行（`不新增空状态引导文案（界外：§10）`）的**判定对象**按本条改写；两处原文保留（时点 2026-11-21），§10 第 9 条**不解除**，口径依据见 §7 更正十。

1. 列表区**可以不显示任何东西，也可以显示一条状态标识档英文短句**（`NO LIBRARY FOLDER` / `LIBRARY FOLDER MISSING`，§8.13）——两种结果都落在本表的期望之内。**不得**出现操作引导、按钮、链接、快捷键或下一步建议。
2. 本表其余行（标题 `—`、subtitle、时间与滑块、播放按钮 `unchecked`、导航点击无可见变化）**逐字不变**。
3. 时点差异是这条声明当初没有代价的原因：原行写于 2026-11-21 定稿期，**早于** `Add music` 入口（[#374](https://github.com/wt159/SoundBridge/issues/374)，11-30）与安装态不探测（[#390](https://github.com/wt159/SoundBridge/issues/390)，12-02）——当时界面上没有可指的入口，也无「装完即开就是空白窗口」的缺省首屏。
4. 下方 [#260](https://github.com/wt159/SoundBridge/issues/260) 注的**运行期删空**同样适用：删空后属数据态 ⇒ **不显示文案**，与原注「期望与本表逐字相同」一致。

### 2.7 切歌等待的呈现（2026-11-23，地图 [#285](https://github.com/wt159/SoundBridge/issues/285) / [#289](https://github.com/wt159/SoundBridge/issues/289)）

切歌重开可能超过控制线程的等待窗口（ADR [0020](../docs/adr/0020-switch-open-bounded-wait.md)）。等待期 `PlayerState` 保持原值（SDK 契约，见 [`player-state-contract.md`](player-state-contract.md) §4.1 等待期小节），没有状态回调可依；可见性由 UI 层独自承担——**计时在 UI 线程、不引入 SDK 事件、不依赖真实慢盘**（可判定性由注入延迟保证，`FileSource::setOpenDelayForTest` 只在 SDK 级测试用，UI 判据用替身驱动）。

| 维度 | 裁定 |
|---|---|
| 文案 | `SWITCHING`（§1.4 全大写英文风格，不引入中文文案） |
| 触发 | 切歌命令（下一首 / 上一首 / 选中）提交起计时，> **150 ms** 未收到换曲结果才上屏。150 ms 迟滞是刻意的：SSD 常态切换亚毫秒级，迟滞保证「正常切换不闪烁临时文案」 |
| 成功撤回 | `onTrackChanged` 到达（UI 侧经 app 层内部信号 `trackSwitchSettled`，**不是**新增 SDK 回调；含同曲重播——TC 就是结果到达的唯一事实）。随后的状态渲染帧恢复状态文案 |
| 失败撤回 | `onError` 到达：错误文案覆盖 `SWITCHING`（**错误优先于一切已到达的结果**；与 `UI-S3`「错误 subtitle 在切歌后消失」不冲突——TC 到达时既有清除逻辑不变） |
| 新命令 | 重新计时（重启 150 ms）；已上屏的 `SWITCHING` 保留——仍在切歌中 |
| 清空撤回 | 列表清空 / 无当前曲目：渲染帧发现空列表（清空不产生 TC）即撤回，回落状态文案 |
| 停止终态 | EOS 段末等无 TC 的停止：无活跃守卫（UI 命令不存在），不需处理；候选循环的失败已有 `onError` 撤回 |
| 优先级 | `SWITCHING` 覆盖错误文案（等待期上屏时）；`onError` 到达则撤回切换中、显示错误——「用户主动操作的最新反馈」优先 |
| 边界 | 候选循环中间态（前一候选失败 → 后一候选继续）不重显示 `SWITCHING`：一次命令一个最终结果，中间错误文案持续显示到最终结果到达 |

判据：`UI-S9` / `UI-S10`（§2.6）。不新增锚点（复用 `mNowPlayingSubtitle`）；计时器用真实 `QTimer`，判据窗口 60 ms / 260 ms 两侧留 90 ms 以上余量，不依赖像素度量。

### 2.6 判据

| 编号 | 输入/前置 | 期望 | 类 |
|---|---|---|---|
| `UI-S1` | 播放 → 暂停 → 停止 | checked `true→false→false`；subtitle `NOW PLAYING→NOW PLAYING→IDLE` | B |
| `UI-S2` | 停止态 | 标题与时长保持上一首的值，不清空 | B |
| `UI-S3` | 制造一次错误后切歌 | 错误 subtitle 在切歌后消失，恢复状态文案 | B |
| `UI-S4` | 时长 65 s 的素材 | 标签 `01:05`；滑块最大值 65 | B |
| `UI-S5` | 时长 0 的素材 | `00:00` / `00:00`，滑块不可拖动出值 | B |
| `UI-S6` | 播放中按住滑块拖到中点不松手 | 滑块停在中点；位置标签仍显示播放位置 | B |
| `UI-S7` | 松手 | seek 到滑块值；随后位置回调更新标签 | B |
| `UI-S8` | 空列表 | 标题 `—`、`IDLE`、`00:00`、播放按钮 unchecked | B |
| `UI-S9` | 切歌命令 → 150 ms → 超窗 → TC | 迟滞半边：150 ms 内 subtitle 不变；超窗后 `SWITCHING`；TC 到达（含同曲重播）撤回恢复状态文案；新命令重新计时 | B |
| `UI-S10` | 切换中 + 清空 / 错误 | 清空（渲染帧发现空列表）回落 `IDLE`；错误到达覆盖 `SWITCHING`（错误优先于已到达的状态） | B |

## 3. 列表与曲目选择

### 3.1 条目文本

- 条目文本 = `TrackInfo.name` 原样（UTF-8 → `QString`）。
- 不解析路径、不取扩展名、不读取元数据；命名归提取器/SDK，UI 不改写。
- 现状形如 `music\48000_fltp_1`，属预期，不是缺陷。

**注（2026-12-06，裁决 [#431](https://github.com/wt159/SoundBridge/issues/431)）**：上三条不变。列表按 `ElideRight` 截断时，每条条目必须设置 `toolTip` = **同一条目文本原文**（`TrackInfo.name`，不含路径、不做任何改写），让 310 px 宽度下被截断的长名有可读出口。`toolTip` 不新增字段、不解析路径，不违反上条「不解析路径、不读取元数据」——它只是同一字段在悬停时的完整呈现。

**注（2026-12-06，裁决 [#430](https://github.com/wt159/SoundBridge/issues/430)：`name` 形态变更）**：本节**最初三条**中的第二、三条按此注收窄，第一条（条目文本 = `TrackInfo.name` 原样）不变。自 `parseFileName` 修复起，`name` 的形态规定为 **基名 + 最后一个扩展名，不含目录段，分隔符统一 `/`**（例：`48000_fltp_1.aac`、`小镇姑娘-陶喆.96.amr`、`像我这样的人-毛不易.128.mp3`）。原因：`recursiveFileSearch` 返回 native 分隔符（Windows 为 `\`）而 `parseFileName` 只认 `/`，`fileName` 因此吞进曲库根末段，形成零信息前缀。**UI 侧零改动**：仍原样显示、不解析路径、不取扩展名——扩展名由 SDK 写进 `name`，不是 UI 拼的。同时登记两项代价，均为本注接受而非忽略：① 跨目录同名条目从此不可由列表文本区分（当前单根单层素材不触发，记为残余风险，未解决；若日后需要，走「toolTip 带相对路径」的独立裁决）；② `UI-L1` 口径同步收窄（见 §3.6 同注）。

**注（2026-12-10，地图 [#442](https://github.com/wt159/SoundBridge/issues/442) / 执行票 [#445](https://github.com/wt159/SoundBridge/issues/445)：列表行时长槽）**：上列三条与两条旧注不变，本条只**新增一条呈现通道**，不改条目文本：

1. **时长槽**：列表每行在**行尾**有一个右对齐的时长槽，恒定宽度、次色；绘制归委托（`MusicItemDelegate`），**不进条目文本**。条目文本仍 = `TrackInfo.name` 原样，`UI-L1` 口径不动。
2. **未知即占位**：`durationMs == 0` 渲染 `--:--`。`0` 是「标称时长未知」的单一信号（[`player-state-contract.md`](player-state-contract.md) §7；LIVE 直通 / VOD 未探测 / 探测失败三态在列表不可分），因此**不允许**渲染 `00:00`（会被读成零长度）、**也不允许留空槽**（空槽与绘制失败不可区分）。
3. **时长口径单一**：槽文本 = `formatListDuration(ms) = (ms == 0) ? "--:--" : formatTime(ms)`。`formatTime` 是进度条右侧时长标签的既有口径（mm:ss 累加，75 分钟显示 `75:00`），本注**不引入 `h:mm:ss` 第二种时长方言**。
4. **槽不承载行状态**：槽只用次色，hover / 选中 / 播放中三态的可区分性仍由 §3.2 的 `(背景, 竖条, 字重)` 三元组承担；槽的取色与行状态无关。

**注（2026-12-10，同一执行票：`toolTip` 两行化）**：本节 #431 注把 `toolTip` 规定为「同一条目文本原文」；本条把它扩为**两行**——第一行仍是 `TrackInfo.name` 原文（一字不改写、不带路径），第二行是**时长**（`03:27` / `--:--`）。**不切扩展名**：格式已经在第一行原文里，另行切出会同时撞上本节第二条「不取扩展名」并制造第二个大小写口径，故不采纳；裁决票 [#444](https://github.com/wt159/SoundBridge/issues/444) 的 Q3 措辞按此收窄（更正见该票 comment）。

**注（2026-12-10，地图 [#448](https://github.com/wt159/SoundBridge/issues/448)，裁决 [#449](https://github.com/wt159/SoundBridge/issues/449)：`--:--` 的三态归属）**：上列三条与三条旧注不变，本条只**更正注 2 的枚举**并定死占位语义，**不改变任何呈现或布局**：

1. **枚举更正**：注 2 括号内的「LIVE 直通 / VOD 未探测 / 探测失败」**作废**。真实三态是 **LIVE 无限流 / 渐进流无标称时长 / 零长度素材**。依据：VOD 清单在探测期已给出声明时长（`sdk/extractor/hls/HlsExtractor.cpp:151`，`m_declaredDurationUs / 1000`）；探测失败的条目**根本不会入列**（`addMusicInternal` 失败即剔除，`sdk/MusicPlayList.cpp:995-1010`），因此「VOD 未探测」与「探测失败」都不会出现在列表行上。
2. **语义定死**：`--:--` = 「标称时长未知」的**单一呈现**，上述三态**合并**，且这是**接受的取舍**而非疏漏。合并理由：公开面区分需新增判别信号，直接撞 [`player-state-contract.md`](player-state-contract.md) §7「不引入能力位 / `isSeekable()`」，并牵动 10 处 `durationMs == 0` 硬断言；UI 侧按来源推断（URL 形态 / 扩展名）既不可靠（`http://` 既可能是 LIVE 也可能是渐进流），又会造第二真相源，同时撞本节「不解析路径、不取扩展名」。
3. **呈现零变化**：`formatListDuration(0)` 仍为 `--:--`，恒定槽宽仍按 `--:--` 与 `99:59` 取大（§3.7），`UI-L8` 布局断言与 `UI-S12` 均不动；§9.7.2 在册判据数不变。
4. **再开条件**：LIVE 源成为常态路径（§11 界外解除），或列表需要承载「源类型」信息时，另开独立裁决——**不在本注内追加能力位**。

**注（2026-12-10，地图 [#453](https://github.com/wt159/SoundBridge/issues/453)，裁决 [#454](https://github.com/wt159/SoundBridge/issues/454) / [#455](https://github.com/wt159/SoundBridge/issues/455)：`toolTip` 第三行＝相对目录）**：上列三条与四条旧注不变，本条只**给 `toolTip` 追加第三行**，**不改条目文本、不改行内布局、不改时长槽**：

1. **三行布局**：第一行 `TrackInfo.name` 原文、第二行时长（`mm:ss` / `--:--`，沿用「`toolTip` 两行化」注）、第三行**相对目录**。**目录置于第三行而非第二行**是刻意选择：前两行逐字保持不变，`UI-L9` 的既有断言原样成立，本注只需追加第三行一条。
2. **目录形态**：相对**曲库根**（`library/music_root`，§8.10），分隔符统一 `/`、**含末尾 `/`**（`fileDir` 本身即含，剥根后原样保留——它同时是「这是目录而非文件名」的视觉标记，不需额外文案）。取**全相对路径**而非末段目录：末段在多级结构下仍会撞（`A/2020/x.mp3` 与 `B/2020/x.mp3`），达不到可辨目的。
3. **空目录退回两行**：`trackDirectory()` 返回空串时（URL 来源 / 无路径来源 / 下标越界，口径见 [`player-state-contract.md`](player-state-contract.md) §4.4），`toolTip` **退回两行现状**——不构造空行、不写「未知目录」占位。`http://` 条目的 `fileDir` 是 URL 前缀而非文件系统目录，**不得**据此显示目录。
4. **剥根失败回落绝对**：根外瞬态条目（§8.10 两层来源的第二层）无「相对曲库根」的定义，第三行改为**绝对目录**。这是**可见降级**而不是丢弃——根外条目恰恰最需要区分。
5. **面板同步**：面板显示与主列表**逐字一致**的 `toolTip`，两边共用同一组装函数（`app/listrow.*`，与时长槽同一路线）；行装饰仍各自不变（§8.6 注）。
6. **接受的取舍（登记而非忽略）**：目录**默认不可见**（需悬停）——本注**不解**「一眼扫出同名」。行内带目录的方案被否决：它会推翻本节第一条「条目文本 = `TrackInfo.name` 原样」，并让名称区在 §3.7 已让出约 40 px 之后再窄一次，而长名的最终出口仍是 `toolTip`。**再开条件**：素材出现多级同名且真机反馈构成可见困扰，或列表需要承载「来源」这一信息维度时，另开「行内消歧」独立裁决。
7. **零侧效应**：条目文本、`ElideRight`、§3.7 行内布局、时长槽与 `UI-L1`/`UI-L8`/`UI-S12` 均不动。

**注（2026-12-11，地图 [#487](https://github.com/wt159/SoundBridge/issues/487) / 裁决 [#489](https://github.com/wt159/SoundBridge/issues/489) / [#490](https://github.com/wt159/SoundBridge/issues/490)：行内格式的可读性）**：上列三条与六条旧注不变，本条把 [#430](https://github.com/wt159/SoundBridge/issues/430) 注「不切扩展名」所依赖的**结论**（「格式已经在第一行原文里」）升级为一条**受保护的不变量**，并给它划边界。起因：该结论作出于 2026-12-06，而行尾时长槽是 2026-12-10 才加的（§3.7 自认名称区再让一个槽宽），结论所依据的宽度在它之后变窄过，从未回溯。

1. **不变量（行为式）**：在主列表与面板**各自的生产行宽**下，任一条目的行内**可见串的尾部包含该条目的格式段**——即 `TrackInfo.name` 最后一个 `.` 之后的那一段，原样、大小写不变。判定对象是「委托**将画出**的串」（`listrow::elidedName(...)` 的返回值），不是截图采样色值或像素位置（§7 首行与更正七）。样本两批：`music/` 的 21 条现役素材，以及「基名 × 12 个已注册扩展名」的组合；后者必须**长到足以触发省略**——短名整条 fit 时不进入省略路径，断言会退化为恒真（研究快照 §3 实测：`music.wav` 最小保全宽 78 px < 闭式 81 px，正是这一形态）。
2. **禁止写像素阈值**：本不变量**不得**以任何字面像素下限表达。[#489](https://github.com/wt159/SoundBridge/issues/489) 曾给出闭式 `nameW ≥ 2·adv(ext) + adv("…")`，[#490](https://github.com/wt159/SoundBridge/issues/490) 逐 px 扫描实测证伪：12 个扩展名全数缺口 **24–52 px**（`.flac` 闭式 75 / 实测 125；`.aiff` 71 / 123）。原因是尾部按**字素簇**累加、判停用 `left+right > available`，越过格式段后还要容下紧邻的那一个字素簇。
3. **与名称总长无关**：截断只保留尾部预算 ≈ `(nameW − adv("…")) / 2`，由行宽与省略号宽度决定。⇒ 名称再长也不改变「格式段是否可见」，只改变头部保留多少。
4. **成立范围显式有界**：行宽 / 字号 / 字体族 / 行内边距 / `gutterWidth` 算法 / 已注册扩展名集合，**任一变动须重估**。判据在这些量变动时会变红，这是**特性**而不是缺陷——它是本条唯一的自动护栏。
5. **退化两态登记**：① 格式段被吃掉；② `nameW < adv("…")` 时整行返回**空串**（连省略号都没有，阈值随字体漂）。两者均**生产不可达**，理由是可量测的：主列表所在栏宽锁死 310（`mVWidget[0]` 的 min = max 310 + `mListWidget->setMinimumSize(310, …)`），面板在 `popup()` 里 `resize(m_preferredWidth, height)` **只锁宽度**（`m_preferredWidth = 300`，高度随可用空间变）——两处行宽**不随窗口缩放或数据变化**。判据若把「不可达」写成通过条件，必须同时锁住这两个点，否则它测的只是「今天的窗口尺寸」。
6. **降级出口 = `toolTip` 首行原文**（无条件，沿用本节 [#431](https://github.com/wt159/SoundBridge/issues/431) 注）：格式段的兜底不是「应尽量可见」，而是这个**已经存在**的出口。因此本条不为格式段新增任何行内通道（不新增格式槽、不在 `name` 之外切第二份字符串——后者会撞本节第二条并造出第二个大小写口径）。
7. **两处同构的判法**：结构面 = 单一纯函数 `listrow::elidedName` + 单一委托类，省略口径全仓**只有一处** `elidedText` 调用；行为面 = 同一性质在两处**各自**成立，**不**断言两处可见串逐字相同（行宽 236 / 218、字号 16 / 13 本就不同，逐字相同不可达）。「不存在第二份实现」**不以判据证明**（不可判定），由收口审计的 `grep -rn "elidedText" app/` 恰命中一处覆盖——这一条写在这里，防下一轮审计把它当缺口报。

**注（2026-12-11，执行票 [#495](https://github.com/wt159/SoundBridge/issues/495)：上条第 7 点 grep 表达式的收窄）**：上条第 7 点末句的**字面表达式会误报**，按本条执行。今日实测 `grep -rn "elidedText" app/` 命中 **3 处**——`listrow.cpp` 1 处（列表行，本图新增的唯一省略点）+ `lyricsview.cpp` 2 处（歌词视图的 `isLineElided` 与逐行绘制，属 §8.12 的另一份契约，本图明确不动，见上述执行票的硬约束）。故收口审计应使用**收窄后**的形式：`app/` 内**除 `lyricsview.cpp` 之外**，列表行的 `elidedText` 恰一处。§9.7.2 的 [#487](https://github.com/wt159/SoundBridge/issues/487) 注记第 3 条同理。原文「全仓只有一处」保留不改，判定以本条为准；下一次审计若按字面表达式报出 3 处，那是本条已登记的已知项，不是缺口。

**注（2026-12-12，执行票 [#518](https://github.com/wt159/SoundBridge/issues/518)：样本批计数随注册表变更）**：上条第 1 点的「21 条现役素材」「12 个已注册扩展名」为**时点值**，原文不改，判定按本条执行——当日注册 `.aif`（`.aiff` 的别名扩展名、同一 `AIFFExtractor`）后为 **22 条 / 13 个**（新增素材 `music-aif.aif`）。按第 4 条要求重估的结论：本不变量依赖的只是「逐条跑一遍省略路径」，`listrow::elidedName` 与行宽 / 字号 / 内边距 / `gutterWidth` 均未变 ⇒ **判法不变、判据总数不变、锚点不变**；`.aif` 的格式段比 `.aiff` 短 1 字节，落在既有长度档之内，不新增长度边界。

**注（2026-12-12，执行票 [#523](https://github.com/wt159/SoundBridge/issues/523)：同一不变量再随注册表变更）**：本注接上条，上条第 4 条的重估义务**第二次触发**——当日注册 `.mka` / `.au` / `.w64` / `.nsp`（四个扩展名复用 `MKVExtractor`，见 `doc/format-support.md`）后，样本批为 **23 条现役素材 / 17 个已注册扩展名**（新增素材 `music-mka.mka`；`.w64` 是重包既有素材，`.au` / `.nsp` 本就随仓库下发）。重估结论与 #518 完全同源且仍然成立：本不变量只依赖「逐条跑一遍省略路径」，`listrow::elidedName`、行宽、字号、内边距、`gutterWidth` 一个都没动 ⇒ **判法不变、判据总数不变（在册仍 103）、锚点不变（仍 35）**。四个新扩展名的格式段长度（`.mka` 3 / `.au` 2 / `.w64` 3 / `.nsp` 3 字节）都短于既有最长档 `.aiff`（4 字节）⇒ **不新增长度边界**。这两条计数（23 / 17）在 `sdk_app_ui_tests` 里是**设计成会红的**常量，注释已注明「注册表增减时须重估」。

**注（2026-12-12，缺陷票 [#520](https://github.com/wt159/SoundBridge/issues/520)：样本批再加一条，扩展名不变）**：本注接上两条——当日新增素材 `music-s24.wav`（2 s / 16 kHz / 单声道 / 24-bit，3 B/采样），样本批为 **24 条现役素材 / 17 个已注册扩展名**。这是**位深**维度而不是扩展名维度：`.wav` 的格式段长度一字未变，故第 4 条的重估义务**不新增结论**——`listrow::elidedName`、行宽、字号、内边距、`gutterWidth` 一个都没动 ⇒ **判法不变、判据总数不变（在册仍 103）、锚点不变（仍 35）**。`sdk_app_ui_tests` 的样本数常量同步为 `24`，注册表常量仍 `17`。

**注（2026-12-12，缺陷票 [#521](https://github.com/wt159/SoundBridge/issues/521)：样本批再加一条，扩展名不变）**：本注接上三条——当日新增素材 `music-aif-24bit.aif`（1 s / 44.1 kHz / 单声道 / 24-bit，44101 帧 ⇒ `SSND` 132311 为奇数、尾部带 padding），样本批为 **25 条现役素材 / 17 个已注册扩展名**。仍是**布局**维度而不是扩展名维度：`.aif` 的格式段长度（3 字节）一字未变，故第 4 条的重估义务**不新增结论**——`listrow::elidedName`、行宽、字号、内边距、`gutterWidth` 一个都没动 ⇒ **判法不变、判据总数不变（在册仍 103）、锚点不变（仍 35）**。`sdk_app_ui_tests` 的样本数常量同步为 `25`，注册表常量仍 `17`。

**注（2026-12-13，素材票 [#527](https://github.com/wt159/SoundBridge/issues/527)：样本批再加两条，且**扩展名加两个**）**：本注接上四条——新增 `music-amr.amr`（5.68 s / 8 kHz / 单声道，AMR-NB 裸流）与 `music-opus.opus`（0.807 s / 48 kHz / 立体声，Ogg Opus），样本批为 **27 条现役素材 / 19 个已注册扩展名**。这次与前四条不同：**循环项集合真的变了**（`.amr` / `.opus` 两个新扩展名），所以第 4 条的重估义务要真的走一遍。结论仍是「不新增」：两个格式段分别 4 / 5 字符，未超过既有 `.aif` / `.flac` 的同档长度，`listrow::elidedName` 的最小保全宽由最长格式段决定 ⇒ 宽度、字号、内边距、`gutterWidth` 全部未动 ⇒ **判法不变、判据总数不变（在册仍 103）、锚点不变（仍 35）**。`sdk_app_ui_tests` 的样本数常量同步为 `27`、注册表常量 `17` → `19`。

**注（2026-12-21，本地修复：样本批计数随演示曲目补记）**：本注接上五条——`f4c3c4e5a` 纳入两首带 LRC 的演示曲目（2 个 `.mp3` + 2 个 `.lrc` 共 4 个文件）后，`music/` 的样本批变为 **31 个文件 / 19 个已注册扩展名**（注册表未变）。按第 4 条重估：新增的格式段为 `.mp3` 与 `.lrc`（各 4 字符），都不超过既有最长档 `.flac`（5 字符）⇒ 最小保全宽、宽度、字号、内边距、`gutterWidth` 全部未动 ⇒ **判法不变、判据总数不变（在册仍 103）、锚点不变（仍 35）**。`sdk_app_ui_tests` 的样本数常量由 `27` 同步为 `31`，注册表常量仍 `19`；该常量此前停在 `27`（未随 `f4c3c4e5a` 同步）导致的红是计数过期，不是布局回归。

**注（2026-12-11，同一地图与裁决：[#427](https://github.com/wt159/SoundBridge/issues/427) 未取项的终态）**：该图收口时留下四项「图内未取项」，现各有一个终态，本图结清这张欠账，不再有悬空条目：

| 未取项 | 终态 | 落点 |
|---|---|---|
| 列表内**时长**不可见 | 已结清 | [#442](https://github.com/wt159/SoundBridge/issues/442) 加行尾时长槽，[#448](https://github.com/wt159/SoundBridge/issues/448) 定 `--:--` 的三态归属（§3.1 注、§3.7） |
| 跨目录同名不可辨 | 已结清 | [#453](https://github.com/wt159/SoundBridge/issues/453) `toolTip` 第三行 = 相对曲库根目录（§3.1 注） |
| 两套 delegate / 两套视觉语言 | 已结清 | [#476](https://github.com/wt159/SoundBridge/issues/476) 收敛为单一状态通道 + 单一装饰来源（§3.2 注、§7 更正八） |
| 列表内**格式**不可见 | **本图关闭** | 本条上注：从「一条结论」升为行内不变量，判据载体是改写 `UI-L8`（等量替换，不新增条目） |

`#427` Notes 里推给「另一张图」的**列表检索 / 排序 / 重排 / 多选**不在此表内——它们从未被取，仍属 §10 界外，不构成未取项。

### 3.2 选中态与播放中

- 两个标记**必须同时可区分**：选中（当前选择行）与播放中（`kRolePlaying = true` 的行）。
- 播放中标记至少包含两项可见证据：行背景变化 + 左侧竖条；选中标记由选中态提供。
- 同一行可以同时是选中与播放中，此时两种标记都要可见。
- 切换曲目或重建列表后，旧行的播放中标记必须清除，新行必须设置。

**注（2026-12-06，裁决 [#431](https://github.com/wt159/SoundBridge/issues/431)）：三态通道分离**。上四条不变，但其视觉实现自本日起按「一个状态只占自己的通道」执行——任一状态不得借用他状态的通道：

| 状态 | 背景 | 左侧竖条 | 字重 | 文本色 |
|---|---|---|---|---|
| hover | 中性提亮（无彩色） | 无 | 不变 | 不变 |
| 选中 | 强调色块 | 无 | 不变 | 不变 |
| 播放中 | 强调色块 | 3 px 强调竖条 | 加粗 | 不变 |

- 播放中的两项证据仍是「行背景变化 + 左侧竖条」；加粗是**第三项**，不得替代前两项中的任何一项。
- 选中与播放中同处一行时背景相同，两标记的同时可读性由**竖条 + 字重**承担，灰度化截图下仍成立。
- **文本色不承载任何行状态**：`::item:hover` 与 `::item:selected` 一律不得声明 `color`。此前两者共用同一强调色、截图无法归因，根因即此；且自绘委托在绘制文本前清除 `State_Selected`，`::item:selected` 的 `color` 从未生效，属死规则。
- 背景三档（选中 / 播放 / 播放且选中）随之压缩为**两档**：hover 一档、选中与播放中共用一档。删除 `kPlayBg` / `kPlayBgSelected`，只留 `kRowHoverBg` / `kRowSelectedBg` / `kRowPlayingBar`。

**注（2026-12-11，地图 [#476](https://github.com/wt159/SoundBridge/issues/476) / 裁决 [#478](https://github.com/wt159/SoundBridge/issues/478)）：三态通道的适用范围扩到两处列表，竖条不再由宿主追加**。上两张表的判定对 `#mListWidget` 与 `#mPanelList` **同时成立、逐字同构**；上条注记「文本色不承载任何行状态」因此对面板亦成立——面板播放行的前景写入（`item->setForeground(kAccent)`）撤销，前景回到样式默认值。

1. **竖条归属上移**：竖条由 `listrow::rowVisual` 返回，宿主不再追加（`MainWindow::listRowStyle` 由「转调后自行追加」改为复制 `shared.paintBar`）。宽度提为单一常量 `listrow::kBarWidth = 3`（逻辑像素）；位置为行左边界起、满行高、**不内缩**；色值 `kPlayingBar`；**仅 `playing == true` 时出现**——当前行与 hover 都不画。
2. **不按行高比例**：竖条不改行高、不参与 `nameRect` / `gutterRect` 的分区计算，是纯装饰。比例化会让面板（行距 25）与主列表（行距 31）按各自行距得到两个宽度，等于按宿主再造第二套。宽度换算与取整由 painter 的设备变换负责（`AA_EnableHighDpiScaling`），代码里不出现 `devicePixelRatio` 分支，**不设物理宽度判据**。
3. **叠加态逐字同构**：「当前行 + 播放」与「选中 + 播放」输出同一个 `RowVisual`（背景 + 竖条 + 加粗），**不得按宿主分叉**——一旦给 `rowVisual` 加宿主入参或给面板包一层回调，「同一状态两种呈现」就会重新长出来。
4. **hover 同值**：两处都用 `kHoverBg`，面板不设 override。观感需要调整时改**全局单值**，不写面板局部值。
5. **不引入焦点态**：方向键与 `Delete` 已由 `PlaylistPopup::keyPressEvent` 同层拦截（§8.6 注记），焦点环会与「当前行」重复表达同一件事；且主列表需要成对引入，属另一议题。
6. **同视觉不同语义可接受**：主列表「选中」= 播放曲目，面板「当前行」= `Delete` 的目标；差异只允许体现在**后果**，不允许用视觉加码区分。面板当前行**不得引入任何第三装饰**（虚线框、箭头、前缀符号）。再开条件：若面板内出现「当前行与播放行同背景、删除目标不可辨」，允许把面板当前行降到 hover 档——但必须一次性写进 §8.6 成为正式条文，不得就地改代码。

### 3.3 点击语义

- 点击任意行 = `selectTrack(row)`：`stop()` → `setCurrentTrack(row)` → `play()`。
- 点击当前正在播放的行 = 从头重播（裁定：与 `selectTrack` 语义一致，用户可用来重听）。
- 越界索引（`< 0` 或 `>= trackCount()`）由控制器忽略，界面无可见变化。

**注（2026-12-13，地图 [#535](https://github.com/wt159/SoundBridge/issues/535) / 裁决 [#540](https://github.com/wt159/SoundBridge/issues/540)）**：上列三条在**过滤态**下有两处必须按本节读，非过滤态（查询为空）逐字不变——

1. 「点击任意行 = `selectTrack(row)`」中的 `row` 先经 `rowToGlobal(row)` 换算成**全局下标**，再走同一条 `stop()` → `setCurrentTrack(global)` → `play()`。传行号会在过滤态下选错曲目（行号与全局下标已分离，§3.8）。
2. 过滤态的 `next()` / `previous()` 落点在**命中集**内推进（§3.8 的「显式走命中集」），不再是全体顺序的下一条；SDK 自动推进仍走全体顺序。
3. 「越界由控制器忽略」不变：`rowToGlobal` 返回 `-1` 时等同越界。

### 3.4 刷新与滚动

- `onPlaylistChanged`：全量重建（`clear()` + 逐项 `addItem`）；重建期间禁用重绘，结束后恢复并重排。
- `onTrackChanged`：清除全部播放中标记与选择，设置当前行、选中它，并滚动到**居中**。
- 列表重建与曲目变化同时发生时，以一次重绘完成，不出现中间空列表闪烁。

**注（2026-12-13，地图 [#535](https://github.com/wt159/SoundBridge/issues/535) / 裁决 [#538](https://github.com/wt159/SoundBridge/issues/538) / [#540](https://github.com/wt159/SoundBridge/issues/540) / [#539](https://github.com/wt159/SoundBridge/issues/539)）**：上列三条只定「重建怎么做」与「`onTrackChanged` 时居中」，没有定「**重建之后选中行落在哪**」——排序与重排都是「列表数据变了但当前曲目可能没变」的命令，这一面必须补齐。本注不是新机制，是同一条规则的三处落点：

1. **任何列表重建后按 `currentTrackIndex` 恢复选中并居中**。扫描帧、排序帧、重排帧、删除帧、过滤重投一律同此；计算只经唯一映射 `globalToRow(currentTrackIndex)`。返回 `-1`（当前曲目不在命中集）时 `currentRow == -1`，**不代选邻近行**、**不插伪行**（伪行方案已由 [#500](https://github.com/wt159/SoundBridge/issues/500) 判死）。
2. **重建后按 `mSearchEdit->text()` 重新投影**（§8.15）。过滤态不因重建丢查询，也不另存一份查询副本——投影时读 `text()`，两份真源就是 [#474](https://github.com/wt159/SoundBridge/issues/474) 那类漂移的入口。
3. **不恢复重建前的滚动偏移**。[#536](https://github.com/wt159/SoundBridge/issues/536) 实测重建后位置本就不复位（100 行处的行重建后落到 86 行、首条命中 `y=-1462`）；硬恢复会引入第二套几何状态。
4. 本条是「不新增无条件补发 `onTrackChanged`」的**兜底**：`moveTrack` / `setPlaylistOrder` 只在当前曲目下标**真的变了**时补发（ADR [0018](../docs/adr/0018-playlist-edit-contract.md) 的 R2），下标未变时旧值本就正确——界面靠本条复位，SDK 不因此长出「按命令分叉的第二条语义」。
5. 删除命令的落点（`min(p, n-1)`）是**另一个量**，仍按 §8.9 执行；本注只管「不来自列表编辑命令的重建」。面板侧的编辑落点见 §8.14。

### 3.5 曲目来源

- 启动时扫描 `QCoreApplication::applicationDirPath() + "/../../music"`。
- 目录不存在：列表为空，写一条 Warning 日志；不弹窗、不阻塞启动。
- 扫描顺序即列表顺序；本文不承诺排序规则（归 SDK）。

**注（2026-12-12，地图 [#498](https://github.com/wt159/SoundBridge/issues/498) / 裁决 [#501](https://github.com/wt159/SoundBridge/issues/501)、[#502](https://github.com/wt159/SoundBridge/issues/502)）**：上列第二条的「列表为空、写一条 Warning、不弹窗、不阻塞启动」四项**全部不变**；新增的只是可见结果——列表区另显示一条状态标识 `LIBRARY FOLDER MISSING`（§8.13 档 2）。Warning 的档位、条数与日志内容不因此增减，仍不弹窗、不阻塞。

**注（2026-11-30，地图 [#374](https://github.com/wt159/SoundBridge/issues/374)）**：上列第一条是 #216 时点行为，现行口径为**两层来源**（§8.10）：① **曲库根**——唯一、持久化（`library/music_root`）、启动即扫，默认根按两级探测（`<exe>/music` 存在则用，否则 `<exe>/../../music`）；② **瞬态加入**——`btn_addFiles` 打开的单曲与拖入的文件/目录，会话内有效、不持久化、不改根。其余两条（目录不存在不弹窗、扫描顺序即列表顺序）不变。

### 3.6 判据

| 编号 | 输入/前置 | 期望 | 类 |
|---|---|---|---|
| `UI-L1` | 启动，`music` 目录存在 | 列表条目文本与文件名一致（含相对路径形态） | B |
| `UI-L2` | 播放第 2 行 | 第 2 行同时具备选中与播放中标记；第 1 行标记消失 | B |
| `UI-L3` | 点击当前播放行 | 从头重播：位置回到 0 附近，状态保持 `Playing` | B |
| `UI-L4` | 点击列表滚动区外/越界 | 无可见变化 | B |
| `UI-L5` | 播放中切到列表外的曲目（`next`） | 新行居中可见，旧行标记清除 | B |
| `UI-L6` | 删除/改名 `music` 目录后启动 | 空列表 + Warning 日志，无弹窗 | B |
| `UI-L7` | 锚点集合 | `mListWidget` 存在且唯一 | A |

**注（2026-12-06，裁决 [#430](https://github.com/wt159/SoundBridge/issues/430)）**：`UI-L1` 的判定口径随之收窄——「与文件名一致（含相对路径形态）」的**相对路径形态**半边作废，改为「与文件名一致（**基名 + 最后一个扩展名**，不含目录）」。条目数、编号、类别均不变（L 区仍 7 条，判据总数仍 84）。取证方式不变：仍是实机对照 `music/` 下的文件名逐行核对，只是期望文本少掉目录前缀、多出扩展名。

### 3.7 行内布局（2026-12-10，地图 [#442](https://github.com/wt159/SoundBridge/issues/442) / 执行票 [#445](https://github.com/wt159/SoundBridge/issues/445)）

本节只锁「名称与时长槽在同一行里怎么分区」，不改 §3 既有的单行、行高与 `setUniformItemSizes(true)` 口径。

- **单行**：一行一条目，行高 = 字体高度 + 既有内边距，**不因新增槽而翻倍**；不新增第二行文本。`UI-L4` 的可见条数与 `UI-V2` 的 `960×540` 几何口径因此不变。
- **分区**：名称区 = 行宽 − 槽宽 − 行内边距；`ElideRight` **只在名称区**生效，截断不得侵入槽区；槽右边界对齐行右边界。
- **槽宽按字体量测，不写字面像素**：取 `"--:--"` 与最长口径（`formatTime` 的 `99:59` 形态）两者 `QFontMetrics::horizontalAdvance` 的较大值，加固定内边距。理由：`UI-P4` 的「无 CJK 字体环境」判据要求不得依赖字面像素，本文正文亦不写像素与色值（§7 首行）。
- **恒定宽度**：槽宽与「本行有没有时长」无关（未知行同样占位，见 §3.1 注 2）。这样名称区宽度、`Elide` 边界与滚动位置都不随数据变化，列表重建前后也不会抖。
- **代价（接受而非忽略）**：名称区比此前少一个槽宽（16 px 字号下约 40 px 量级），长名截断更早；#430 注记登记的「跨目录同名不可辨」残余风险因此**加剧**，仍未解决。

**注（2026-12-11，地图 [#487](https://github.com/wt159/SoundBridge/issues/487) / 裁决 [#489](https://github.com/wt159/SoundBridge/issues/489) / [#490](https://github.com/wt159/SoundBridge/issues/490)：截断方式与行宽口径）**：上列五条一字不动，本条只定**口径**，不新增通道、不改布局：

1. **截断方式改由委托单点决定，取 `Qt::ElideMiddle`**（保留首尾、丢弃中段）。上文「分区」一条的 `ElideRight` 字面按本注读：**该条要保的性质与 `TextElideMode` 的取值无关**——名称区与槽区仍是两个 `QRect`，「截断不得侵入槽区」仍由分区实现。`§3.1` 的 [#431](https://github.com/wt159/SoundBridge/issues/431) 注与 [#453](https://github.com/wt159/SoundBridge/issues/453) 注第 7 条里的 `ElideRight` 同此读。**§8.12 歌词视图的 `ElideRight` 不受本注影响**（[#459](https://github.com/wt159/SoundBridge/issues/459) 另属契约，其浮层判据以 `elidedText(原文) != 原文` 为准）。
2. **截断声明全仓只允许一处**：委托 `paint()` 里的 `metrics.elidedText(...)`（经 `listrow::elidedName`）。视图级 `setTextElideMode` 对文本**不生效**——委托先 `opt.text.clear()` 再进 `CE_ItemViewItem`——两处视图级声明已随执行票删除。它们属 [#474](https://github.com/wt159/SoundBridge/issues/474) 同型的「声明值 ≠ 生效值」，此后不得再写；判据取 `listrow::elidedName` 与 `paint()` 的同一份实现。
3. **「行宽」在本节与 §9.7.2 的 `UI-L8` 行里一律读作 `viewport()->width()`**，不由控件宽推导（§7 更正九）。⇒ 名称区 = `viewport()->width()` − 行内边距 − 槽宽。
4. **竖条不占名称区**：`kBarWidth` 画在左内边距之内，名称区不让位（研究快照 §2 实测：把竖条算进减法是低估 3 px）。上文「名称区 = 行宽 − 槽宽 − 行内边距」即按此读，不减竖条。
5. **代价不变**：改截断方式不占任何布局宽度（槽宽、行高、行宽全不动），代价全在信息——超长名的中段丢失、头部可见字数略少于 `ElideRight`，兜底仍是 `toolTip` 首行原文（§3.1）。上文「名称区变窄」的代价行与本注无关，仍然成立。

### 3.8 过滤态与排序态（2026-12-13，地图 [#535](https://github.com/wt159/SoundBridge/issues/535) / 裁决 [#537](https://github.com/wt159/SoundBridge/issues/537) / [#538](https://github.com/wt159/SoundBridge/issues/538) / [#539](https://github.com/wt159/SoundBridge/issues/539) / [#540](https://github.com/wt159/SoundBridge/issues/540)）

本节只定「列表处于过滤态或已排序时，顺序、行号、切歌分别怎么解释」。§3.3 与 §3.4 原文不动，边界以本节为准；UI 载体与入口见 §8.14–§8.16。

#### 3.8.1 顺序的唯一真源

- 顺序的唯一真源是 SDK `Player` 内部列表。排序与重排都是 **SDK 命令**，成功后各发**一次** `onPlaylistChanged`（新序全量），app 侧只做一次全量重建（§3.4 的路径）。
- 过滤是 app 的**纯视图投影**：命中集是全序的子集，**绝不改写 SDK 顺序**。app 不留列表副本——副本就是双序。
- 因此过滤态下 `row ≠ globalIndex`，两套下标由唯一一对函数承担：`rowToGlobal(int row)` / `globalToRow(int global)`，参数不合法时返回 `-1`。**禁止任何调用点自算**；必须逐处改用的五条路径见 §8.15。

#### 3.8.2 匹配规则

- **字段**：只匹配 `TrackInfo::name`（已是「基名 + 最后一个扩展名」，§3.1）。不匹配目录——目录不在行上可见，匹配不可见字段会产生「看不见为何命中」的结果。
- **方式**：子串、**大小写不敏感**；不做前缀、不做分词、不做拼音 / 音形归一。
- **不得复用 `id` 的归一化**：它的 Windows 大小写折叠是平台条件行为（`player.h` 的 `id` 注释），拿它做匹配会让同一查询在两端命中不同集合。**匹配规则不得依赖 `#ifdef`**。
- **空查询（或纯空白）= 不过滤**，等价于全量。

#### 3.8.3 切歌：显式走命中集，自动推进走全体（有意非对称）

- **用户显式切歌**（`btn_next` / `btn_previous` / 点击行）⇒ **在命中集内推进**。实现上**不得只转发 `next()`**：SDK 不知道过滤，app 要在命中集里算出下一个全局下标，再走 §3.3 同一条命令链 `stop()` → `setCurrentTrack(global)` → `play()`。命中集边界按当前 `PlaybackMode` 收束：`Sequential` 停命中集末尾、`Loop` 绕回命中集首、`Random` 在命中集内取、`Single*` 按单曲语义。
- **SDK 自动推进**（播完自动下一首）⇒ **保持全体顺序语义，不做过滤内跳转**。理由：自动推进时 SDK 只认下标，app 事后改写会触发「重建 → 再切歌 → 再重建」的连锁，且用户并未表达意图。
- **这条非对称是有意设计**，不是缺陷。把它「修」成对称（让自动推进也走命中集）即违反本节；反之让显式切歌走全体顺序则会让过滤态下的「下一首」跳到不可见的位置。

#### 3.8.4 当前曲目不在命中集

- **保持播放**；主列表**无播放标记**（`kRolePlaying` 整列不写，§8.15 的映射表）；`currentRow == -1`（无选中行）。
- **不插伪行**（[#500](https://github.com/wt159/SoundBridge/issues/500) 已判死、[#536](https://github.com/wt159/SoundBridge/issues/536) 复核）；**不代选邻近行**——代选会让「下一首从哪开始」不可预测。
- 过滤发生时**不主动移动 `currentRow`**：原选中行被过滤掉即为 `-1`。

#### 3.8.5 排序态

- **键只有 `name`**。目录键否决（行内不可见 ⇒ 排完的顺序无法核对），时长键否决（`0` 既可能是未知也可能是真 0 ⇒ 一排 `--:--` 按 0 聚顶是假陈述）。**不做复合键**（不可见的第二键塞进可见的第一键）。`artist` / `album` 是 §10 判死的字段。
- **比较器**：`toCaseFolded()` 后的**码点序**（折叠串上 `QString::compare(..., Qt::CaseSensitive)`）。**否决 `localeAwareCompare`**：判定值随系统 locale 变——CI 是 C/POSIX、开发机是 zh-CN，同一条判据会变成「在谁的机器上绿」；且 glibc 的 zh_CN collation 也不做拼音，换来的只是平台漂移。**同键不追加大小写 tiebreak**（大小写不同即同键，由稳定排序保持入列序；加 tiebreak 等于「大小写敏感」，与「大小写不敏感」自相矛盾）。
- **必须稳定**（同键保持入列序）：同 `name` 的两条（同路径可入列两次，`TrackInfo::id` 不唯一）若每次排序互换位置，判据无法断言、`Random` 基线的复现也失去意义。
- **降序在比较器层取反**，**不得**对升序结果 `reverse()`：后者会把同键组的内部相对序一起翻掉，降序不再是升序的镜像，且不再稳定。
- **排序计算留在 app**：`name` 的形态（基名 + 扩展名）是呈现层定义（§3.1），「名字怎么比」不下沉 SDK；SDK 只接收结果排列。`sortTracks(key, ascending)` 因此否决。
- **手动一次、不自动重放**；新入列条目**追加尾部**；**不可撤销**（会话内不留扫描序副本）；**不持久化、不加文案**（整个列表连同顺序都是会话态，不存在被违反的预期；「排序不会保存」属 §10 第 9 条的引导文案，不解除）。
- **已知代价（接受，不修）**：`Track 10` 先于 `Track 2`（非自然序，需分段数字解析且对 CJK 混排无统一答案）；排完再拖入 / 扫描，新条目挂在末尾（**排序衰减**）。

#### 3.8.6 排序与过滤的组合

- 排序作用于**全序**（SDK），过滤是它的**投影** ⇒ 命中集自动按新序重投。**不存在「命中集内单独排序」**这回事。
- 排序成功仍是一次 `onPlaylistChanged` 全量重建，走 §8.15 的同一入口：按 `mSearchEdit->text()` 重投、`currentRow` 按 `globalToRow(currentTrackIndex)` 重算（§3.4 注）。
- 当前曲目不在命中集时，排序后仍为 `currentRow == -1`，不代选（§3.8.4）。

#### 3.8.7 与既有条款的关系（逐条）

| 既有条款 | 过滤 / 排序态下的读法 |
|---|---|
| §3.2 选中态与播放中 | 不变。播放标记经 `globalToRow` 写；返回 `-1` 时整列不写 |
| §3.3 点击语义 | 行号先过 `rowToGlobal`（该节注） |
| §3.4 刷新与滚动 | 重建后按 `currentTrackIndex` 恢复并居中（该节注） |
| §3.5「扫描顺序即列表顺序」 | 会话初态仍成立；用户排序后会话内不再成立（不可撤销，重启恢复） |
| §3.7 行内布局 | 不变。过滤只改「有哪些行」，不改行宽、槽宽、行高 |

## 4. 传输控制与播放模式

### 4.1 播放/暂停

- 点击语义：`Stopped` / `Paused` → `play()`；`Playing` → `pause()`。
- 按钮 `checked` 只表达「正在播放」，见 §2.1；不表达「用户刚刚点过」。
- 连续快速点击允许中间态闪烁，最终态以最后一次回调为准；不要求去抖。

### 4.2 上一首/下一首

- `trackCount() == 0` 时直接忽略。
- 否则顺序固定：`stop()` → `previous()` / `next()` → `play()`。
- 允许可见序列中短暂出现 `Stopped` / `IDLE`（`stop()` 的必然结果）；本文不承诺「无闪切歌」。
- 判据只看最终态：曲目变化 + `Playing` + 位置从 0 附近开始。
- **显式导航恒顺序，与播放模式无关**：`Random` 下点「下一首」到达列表中当前行的下一条（末行回到首行），点「上一首」到达上一条（首行回到末行）；显式导航不建立、不消耗随机袋（§4.4 末条）。判据：列表 ≥ 2 条、模式 `Random`、点「下一首」后当前行 = 原行 + 1，原行为末行时 = `0`。

### 4.3 进度条拖动

见 §2.4。补充：任何导致 `sliderReleased` 的交互（拖动后松手、点击滑轨翻页后松手）都按当前值 seek。

### 4.4 播放模式

- 点击 `btn_mode` 按固定顺序循环：`Sequential → Loop → Random → SingleOnce → SingleLoop → Sequential`。
- 五个模式对界面的唯一表达是按钮提示文案：
  - tooltip / statusTip / accessibleDescription 均为 `Playback mode: <Mode>`；
  - `<Mode>` ∈ {`Sequential`, `Loop`, `Random`, `Single Once`, `Single Loop`}。
- 模式变化不改变列表、不改变标题、不改变 subtitle。
- 持久化见 §6.1；读回的非法值回退 `Sequential`。
- **随机只覆盖段末自动前进**：`Random` 的候选来源是洗牌袋（ADR [0022](../docs/adr/0022-random-shuffle-bag.md)），对界面的唯一表达仍是上列 tooltip 文案；不新增控件、不改文案、不加「随机中」之类的提示。

### 4.5 Auto skip on error

- 默认 `true`；复选框标签 `Auto skip on error`。
- 勾选变化立即下发 SDK（`setAutoSkipOnError`），并发布一次界面状态。
- SDK 回调回写勾选状态时必须抑制信号，避免二次下发。
- 持久化见 §6.1。

### 4.6 判据

| 编号 | 输入/前置 | 期望 | 类 |
|---|---|---|---|
| `UI-T1` | 停止态点播放 | 状态 `Playing`，按钮 checked | B |
| `UI-T2` | 播放中点暂停 | 状态 `Paused`，按钮 unchecked，subtitle 仍 `NOW PLAYING` | B |
| `UI-T3` | 空列表点上一首/下一首/播放 | 无曲目变化、无弹窗 | B |
| `UI-T4` | 播放中连点下一首 3 次 | 最终曲目为 +3；状态 `Playing`；不崩溃 | B |
| `UI-T5` | 点模式按钮 5 次 | 提示文案按 §4.4 顺序回到起点 | B |
| `UI-T6` | 关闭重开 | 模式与 autoSkip 勾选保持 | B |
| `UI-T7` | 勾选 autoSkip 后由 SDK 回写 | 不产生第二次 `setAutoSkipOnError` 调用 | A（代码核对） |

## 5. 错误呈现

### 5.1 两条通道

| `autoSkipOnError` | subtitle | 弹窗 | 日志 |
|---|---|---|---|
| `true` | 更新 | 不弹 | 一条 Warning，含 `trace=` |
| `false` | 更新 | `QMessageBox::warning` | app 不额外写日志 |

两通道互斥；subtitle 无论哪条通道都先更新。

### 5.2 subtitle 文案分档

基础文案（逐字）：

| 错误码 | 文案 |
|---|---|
| `ExtractorUnsupported` | `FORMAT NOT SUPPORTED` |
| `ExtractorInitFailed` | `FILE IS DAMAGED - CANNOT PLAY` |
| `FileOpenFailed` | `FILE CANNOT BE OPENED` |
| `DecodeInitFailed` | `FILE CANNOT BE DECODED` |
| `DataCorrupted` | `FILE IS CORRUPTED` |
| `DataTruncated` | `FILE MAY BE INCOMPLETE` |
| 其它 | `GetErrorInfo(code).message` 的全大写 |
| `PlayerNoCurrent` | `NO TRACK SELECTED` |
| `AudioDeviceOpenFailed` | `AUDIO DEVICE CANNOT BE OPENED` |
| `AudioDeviceStartFailed` | `AUDIO DEVICE CANNOT BE STARTED` |
| `ResampleInitFailed` | `PLAYBACK ERROR` |
| `ResampleFailed` | `PLAYBACK ERROR` |
| `PlaylistEmpty` | `PLAYBACK ERROR` |
| `Unknown` | `PLAYBACK ERROR` |

后缀规则（按顺序拼接）：

1. `recoverable == true` 且 `positionMs > 0` → 追加 ` AT mm:ss`（格式同 §2.4）。
2. `action == SkipTrack` → 追加 ` - SKIPPED`（autoSkip 开）或 ` - STOPPED`（autoSkip 关）。
3. 批量扫描汇总（`trackIndex < 0` 且 `detail` 非空）→ **只显示** `detail` 的全大写（例：`3 FILES CANNOT BE PLAYED`），不拼基础文案与后缀。

每个错误码一句独立文案，禁止共用。

**注（2026-11-30，地图 [#374](https://github.com/wt159/SoundBridge/issues/374)）**：后缀规则 3 的适用条件被收窄，并新增一条剔除汇总档。

1. **规则 3 的判别键 = `path`**：原句「`trackIndex < 0` 且 `detail` 非空」只对应**批量扫描汇总**（`path` 为空）。显式命令失败（如 `addTrack` 单文件加入失败）是 `trackIndex < 0` 且 **`path` 非空**，其 `detail` 是内部英文术语，**不得外显**：按上表六条之一显示基础文案，**不拼** ` - SKIPPED` / ` - STOPPED`（未发生播放跳过/停止），**不拼** ` AT mm:ss`（`PositionMs` 属当前播放曲目，与本次失败无关）。`path` 为空时规则 3 逐字不变。
2. **剔除汇总档（新增）**：拖放单文件预过滤剔除时显示 `N FILES IGNORED - UNSUPPORTED FORMAT`（`N` 为被剔除文件数的十进制、无前导零）。该档只在**有剔除**时出现；全部剔除时同样显示且**零命令下发**（§8.10）。与错误码基础文案互斥，不与 ` - SKIPPED` / ` AT mm:ss` 组合。

**注（2026-12-06，地图 [#417](https://github.com/wt159/SoundBridge/issues/417)）**：新增两条 **UI 侧拒绝档**（不是错误码档，也不来自 SDK 回调），只在 `btn_addUrl` 提交预检拒绝时使用（§8.11）：

| 触发 | 文案（逐字） |
|---|---|
| 输入不以 `http://` 开头（含 `https://`、裸域名、`file://`） | `ONLY HTTP:// URLS ARE SUPPORTED` |
| 路径剥 `?#` 后以 `.mpd` 结尾（大小写不敏感） | `DASH IS NOT SUPPORTED` |

1. 两条与上表六条基础文案、剔除汇总档**互斥**；不与 ` - SKIPPED` / ` AT mm:ss` 组合。
2. 显示机制与剔除档相同：写 `mNowPlayingSubtitle`，保留到下一次显式用户命令或新错误（与上一段注记第 2 点的剔除档同款生命周期）。
3. 两条只在**预检**出现；下发后的网络失败仍走上表 `FileOpenFailed` 基础文案（`path` 非空 ⇒ 无后缀），不复用这两条。

**注（2026-12-14，地图 [#549](https://github.com/wt159/SoundBridge/issues/549) / 裁决 [#551](https://github.com/wt159/SoundBridge/issues/551)）**：基础文案表收成 13 行 / 10 个不同串。

1. 上表由 6 行扩为 13 行（9 个可达码专属 + 4 个零上报枚举值共用 `PLAYBACK ERROR`），**原 6 行逐字未变**；「其它 → `GetErrorInfo(code).message` 全大写」行不再命中任何枚举值（13 个非 `Ok` 码全部有专属行），保留作历史留痕。
2. 「每个错误码一句独立文案，禁止共用」限定到 9 个可达码；4 个零上报枚举值共用 `PLAYBACK ERROR`。其中 `PlaylistEmpty` / `ResampleInitFailed` / `ResampleFailed` 三个「有码但不承诺上报」的清单真源 = `doc/player-state-contract.md` §6.2（此处只引用不复写）；`Unknown` 是 cast 值的兜底枚举值，就地定性，不属预留码。
3. 旧注（2026-11-30）第 1 点「按上表六条之一」按「原 6 条逐字未变的专属文案」读，不改原文、不重算。
4. **后缀规则 1 加合取项 `action != None`**：仅 `recoverable == true && action != None && positionMs > 0` 才追加 ` AT mm:ss`。`None` 是「无需处置、与播放位置无关」那一类（`PlayerNoCurrent` / `PlaylistEmpty` / `Unknown`），否则清空列表后按播放会在位置残留时显示 ` NO TRACK SELECTED AT 00:42`。`DataTruncated`（`SkipTrack`）不受影响，`UI-E3` 原样成立并增 `PlayerNoCurrent` 负例。
5. **内部术语的可见边界**：`ErrorInfo.message` 与 `detail` 只许出现在弹窗（§5.4）与日志，**禁止进 subtitle**。例外：规则 3 批量扫描汇总档的 `detail` 是 SDK 拼好的用户句，不在禁令内。
6. `Ok` 不是错误：`errorReasonText(Ok)` 返回空串、不进表（零生产调用）；cast 未知数值由尾随返回得 `PLAYBACK ERROR`（旧行为 `UNKNOWN ERROR`，行为变化已登记）。
7. `-Wswitch` 只是警告（`-Wall`、无 `-Werror`）：新增码缺 case 的硬守卫是 `scripts/audit_invariants.py` 的集合断言；口径与限度见 `doc/error-and-instrumentation-spec.md` §3。

### 5.3 保留

见 §2.2：保留到 `onTrackChanged`，状态变化不覆盖。

### 5.4 弹窗内容

标题 `Playback Error`；正文按顺序、逐行：

| 行 | 出现条件 |
|---|---|
| `Message: <FormatError(code, detail)>` | 总是 |
| `Module: <ToString(module)>` | 总是 |
| `Severity: <ToString(severity)>` | 总是 |
| `Action: <ToString(action)>` | 总是 |
| `Index: <trackIndex>` | `trackIndex >= 0` |
| `File: <path>` | `path` 非空 |
| `Trace: <traceId>` | `traceId` 非空 |

正文整体 `trimmed()` 后显示。

### 5.5 判据

| 编号 | 输入/前置 | 期望 | 类 |
|---|---|---|---|
| `UI-E1` | 坏文件 + autoSkip 开 | subtitle 为对应文案 + ` - SKIPPED`；无弹窗；日志有 `trace=` | B |
| `UI-E2` | 坏文件 + autoSkip 关 | 弹窗字段齐全；subtitle 为对应文案 + ` - STOPPED` | B |
| `UI-E3` | 播到 3 s 后触发可恢复错误 | 文案含 ` AT 00:03` | B |
| `UI-E4` | 四个不可恢复错误码 | 文案不含 ` AT ...` | A（代码核对） |
| `UI-E5` | 批量扫描汇总 | subtitle 只有 `N FILES CANNOT BE PLAYED` 形态 | B |
| `UI-E6` | 十三个非 `Ok` 码的固定文案 | 9 条可达文案两两不同、4 条零上报同为 `PLAYBACK ERROR` 且与 9 条两两不同（共 10 个不同串），且与 §5.2 逐字一致 | A |
| `UI-E7` | 错误后切歌 | subtitle 恢复状态文案 | B |

## 6. 持久化与启动

### 6.1 QSettings 键表

组织名/应用名：`SoundBridge` / `SoundBridge`（`app/main.cpp:106-107`）。

| 键 | 类型 | 默认 | 合法域 | 非法回退 | 读 | 写 |
|---|---|---|---|---|---|---|
| `window/geometry` | `QByteArray` | 空 | `restoreGeometry` 可接受 | 空 → 按屏幕居中 | 构造期 | 关闭时 |
| `window/maximized` | `bool` | `false` | true/false | `false` | 构造期 | 关闭时 |
| `playback/auto_skip_on_error` | `bool` | `true` | true/false | `true` | 构造期 | 关闭时 |
| `playback/mode` | `int` | `Sequential` | 五个枚举值 | `Sequential`（并回写修正值） | 构造期 | 关闭时 |
| `playback/volume` | `int` | `100` | `0..100` | 钳制到端点（并回写修正值） | 构造期 | 变更后去抖 400 ms，另在关闭时兜底 |
| `playback/muted` | `bool` | `false` | true/false | `false` | 构造期 | 变更即写，另在关闭时兜底 |
| `library/favorites` | `QStringList` | 空 | 任意字符串，空串丢弃 | 丢弃非法项 | 构造期 | 变更即写 |
| `library/music_root` | `QString` | 空 | 任意路径字符串 | 空 → 走 §8.10 的默认探测 | 构造期 | 变更即写，另在关闭时兜底 |

- 新增键必须登记在本表，且留在 `playback/*` 或 `window/*` 命名区。
- 写入时机唯一：`closeEvent`；不在运行期零散写入（模式回写修正值除外）。

**注（2026-11-21，地图 [#235](https://github.com/wt159/SoundBridge/issues/235)）**：上两条是被本注记部分取代的时点文字，保留原文。现行口径：

1. **命名区扩为三个**：`window/*`（窗口几何）、`playback/*`（播放参数，含音量与静音）、`library/*`（曲库级本地状态，当前只有收藏集合）。收藏不是播放参数——它不随播放变化，且将来可能脱离播放器单独浏览，所以不进 `playback/*`。`app/AGENTS.md` 的「持久化项集中在 `playback/*`」同步改成这三个区。
2. **写入时机分三档**：窗口几何 / 最大化 / 模式 / autoSkip 仍只在 `closeEvent` 写；音量与静音在变更后**去抖 400 ms** 写一次（滑杆拖动每像素一次 `valueChanged`，逐次写会把 `QSettings` 变成同步 IO）；收藏在**每次 toggle 后立即写**（低频、且用户预期「点了就存住」）。四类值都在 `closeEvent` 兜底写一次。
3. **去抖窗口内的崩溃会丢最后一次音量调整**，这是刻意接受的代价；不引入额外的落盘线程或原子写。
4. **不引入 schema 版本键**：收藏仍是 `QStringList`，形态变化时再加 `schema/version`。`QSettings::status()` 只检查并写 Warning 日志，不向用户弹窗（写入失败属环境问题，不是播放错误）。

**注（2026-11-30，地图 [#374](https://github.com/wt159/SoundBridge/issues/374)）**：新增键 `library/music_root` 属 `library/*` 命名区，写入档位与收藏同档（变更即写 + `closeEvent` 兜底）。**默认值不落盘**：只有用户显式「设为曲库文件夹」才写键，默认探测结果不写入——避免升级或打包布局变化后键把应用锁死在旧路径。键值**不做存在性校验**：目录缺失按 §3.5 处理（空列表 + Warning、不弹窗），**不清键**——目录恢复后下次启动自动生效。表下两条时点注释（「留在 `playback/*` 或 `window/*`」「写入时机唯一：`closeEvent`」）的现行口径同 #235 注记，本键按三命名区与三档写入处理。

**注（2026-12-02，地图 [#390](https://github.com/wt159/SoundBridge/issues/390)）**：本表的键名、默认值、合法域、非法回退与写入档位不因分发形态而变；**落点**按形态分治，定义唯一在 [`distribution-spec.md`](distribution-spec.md) §4.2——

1. **安装态**（缺省）：`HKCU\Software\SoundBridge\SoundBridge`，**零改动**，组织名/应用名仍为 `SoundBridge` / `SoundBridge`。
2. **便携态**（`<exe>/portable.marker` 存在）：`IniFormat` 写到 `<exe>\SoundBridge\SoundBridge.ini`。六处无参 `QSettings` 一行不改，只在启动期加 `setDefaultFormat` + `setPath` 两行。
3. **便携态不写注册表**是本注记的唯一行为变化。
4. 便携态有一条已知限制：`QStringList` 在 `IniFormat` 下按逗号切分，`library/favorites` 的绝对路径若含 `, ` 会被拆成两条。登记，不修。

### 6.2 窗口

- 类型：`Qt::Window`；标题 `SoundBridge`；无菜单栏、无托盘。
- 最小尺寸 `960×540`；默认 `1200×720`。
- **实测（2026-11-21）**：声明的最小尺寸与布局实际所需不一致；小于 `1200×720` 时传输行或时长标签会被裁切，见 §7 更正与票 [#228](https://github.com/wt159/SoundBridge/issues/228)。

**更正（2026-11-21，收口后审计）**：上一行「小于 `1200×720` 时…会被裁切」是从四个采样点外推的过强表述。审计补测客户端 `1100×720`（`MoveWindow` 后 `GetClientRect` 复核为 `1100×720`，DPI 96）**完整无裁切**：传输行、滑块、两个时间标签与三个次级控件均在窗内。已证裁切的三档仍为 `960×540` / `960×600` / `1000×700`；完整与裁切的分界在 `1000×700` 与 `1100×720` 之间，精确定位归票 [#228](https://github.com/wt159/SoundBridge/issues/228)。

**落地（2026-11-21，[#228](https://github.com/wt159/SoundBridge/issues/228)）**：重排布局后，最小尺寸 `960×540` 重新成为可兑现的承诺。四处约束调整：① 两栏容器只锁宽度（`310` / `320`），高度交给布局计算；② 列表最小高度 `265 → 150`（列表本身可滚动，是唯一可压缩项）；③ 左栏底部与右栏底部的 `30 px` 间隔由固定改为可压缩；④ 传输行容器高度 `80 → 90`，与其内容 `H2(20) + 间隔 10 + H3(60)` 一致，并把该容器的布局间距归零（间隔由既有 spacer 提供）。实测 `960×540` / `960×600` / `1000×700` / `1100×720` / `1200×720` 五档均无裁切、无重叠，`960×540` 下列表出现滚动条。
- 首次启动（`geometry` 为空）在可用屏幕区域居中；有保存值时 `restoreGeometry` 优先。
- 保存了最大化状态则恢复最大化。

### 6.3 启动顺序

与应用可观察行为相关的顺序固定为：

1. 初始化日志（`<exe>/log`）；
2. 初始化 CJK 字体（系统字体 → 捆绑字体 → 警告）；
3. 加载 `:/style.qss`；
4. 构造 `MainWindow`：布局 → 窗口策略 → 创建 `Player`/控制器 → 读设置 → 扫描 `music` → 连接信号 → 首次渲染；
5. `show()`。

设置必须在首次渲染前生效；扫描必须在首次渲染前发起（结果可异步到达）。

**注（2026-11-30，地图 [#374](https://github.com/wt159/SoundBridge/issues/374)）**：第 4 步的「扫描 `music`」现行为「**解析曲库根后扫描根**」——根解析优先级 = `AppUiPorts::musicDirectory` 注入 > `library/music_root` 键 > 默认探测（`<exe>/music` 存在则用，否则 `<exe>/../../music`），见 §8.10。启动扫描仍只下发一次 `addMusicDirectory`（单根），「首次渲染前发起、结果可异步到达」不变。

**注（2026-12-02，地图 [#390](https://github.com/wt159/SoundBridge/issues/390)）**：第 1 步的日志根与第 4 步的曲库根在形态维度上有补充，定义唯一在 [`distribution-spec.md`](distribution-spec.md) §4.3 / §4.4——

1. **日志根两形态都是 `<exe>/log`**，仅在不可写时兜底 `%LOCALAPPDATA%\SoundBridge\log`。日志跟二进制走、状态活过卸载，这个不对称是刻意的。
2. **曲库根在安装态不做默认探测**：`AppUiPorts::musicDirectory` 注入 > `library/music_root` 键，两级之后即空根——不扫描、不告警。便携态两级默认探测（`<exe>/music` → `<exe>/../../music`）不变。
3. **空根守卫是硬要求**：`scanLibraryRoot()` 在启动路径（`:919→922`）上现无守卫，而 `QDir("").absolutePath()` 会落到进程工作目录且 `.exists()` 为真。

### 6.4 字体

- 依次尝试：系统 CJK 字体关键字（`CJK`、`WenQuanYi`、`Microsoft YaHei`、`SimHei`、`PingFang`、`Noto Sans SC`、`Source Han Sans`）→ 捆绑 `:/fonts/NotoSansCJK-Regular.ttc` → 警告日志。
- 任何一步失败都不得崩溃；允许文字降级显示。

### 6.5 判据

| 编号 | 输入/前置 | 期望 | 类 |
|---|---|---|---|
| `UI-P1` | 首次启动（清空设置） | 窗口 1200×720，居中 | B |
| `UI-P2` | 改窗口大小、模式、autoSkip 后关闭重开 | 三项均恢复 | B |
| `UI-P3` | 手改 `playback/mode=99` 后启动 | 模式回退 `Sequential`，设置被回写为合法值 | B |
| `UI-P4` | 无 CJK 字体的环境（可模拟） | 加载捆绑字体，不崩溃 | B |
| `UI-P5` | 键名集合 | 与 §6.1 表逐字一致 | A |
| `UI-P6` | 最小尺寸 960×540 | 无控件重叠/裁切，列表可滚动 | B |

## 7. 视觉不可回归约束

本文不写像素与色值，只锁「不可回归」的观感与结构。

| 编号 | 约束 | 判定方法 |
|---|---|---|
| `UI-V1` | 双栏分区：左栏（标题/副标题/列表/开关/传输）；右栏（封面/进度/时间/次级控制） | 截图：两栏同时可见，顺序正确 |
| `UI-V2` | 最小尺寸下无重叠、无裁切；列表出现滚动条 | 缩到 960×540 截图 |
| `UI-V3` | 深色主题：窗口背景为深色，正文与次要文本可读 | 截图目测；不以特定色值为判据 |
| `UI-V4` | 选中、播放中、hover 三种视觉状态可区分 | 同屏存在选中行与播放行时对比截图 |
| `UI-V5` | 按钮图标完整（transport 大图标、次级小图标） | 截图：无空白按钮 |
| `UI-V6` | 样式表选择器只能指向 §1.3 的锚点；子控件必须用 `::handle` / `::sub-page`（双冒号）；不得存在语法拼写错误的选择器 | A（代码核对） |
| `UI-V7` | qrc 中每个 `<file>` 在磁盘存在 | A（文件核对） |
| `UI-V8` | `mListMask` 高度 0、隐藏、对鼠标透明；不要求可见 | A（代码核对） |
| `UI-V9` | 两个浮层打开时不遮挡触发按钮所在行、不越出屏幕可用区域；空间不足时翻转到按钮下方 | 截图 + 960×540 复跑 |
| `UI-V10` | 浮层关闭后键盘焦点回到触发按钮；浮层为 `Qt::Popup`，点外部与 Esc 都可关闭 | A（代码核对）+ B |

现状偏差（2026-11-21）：`style.qss` 的 `#listWidget` / `#listMask` / `#durationSlider` 与锚点不匹配；`QListWidgetlistWidget:item:active` 缺分隔符；`:handle` / `:sub-page` 用了单冒号。均属 `UI-V6` 不满足，由执行票修正（方向：以锚点为准改选择器/删死规则，不改锚点）。

**更正（2026-11-21，落地核对）**：`UI-V2` 原文要求「最小尺寸下无重叠、无裁切」。实测 960×540 / 960×600 / 1000×700 三档均出现裁切（传输行或右侧时长标签不可见），1200×720 才完整。`UI-V2` 的通过条件因此收窄为「默认 1200×720 无裁切」；960×540 的布局重排登记为已知缺口（票 [#228](https://github.com/wt159/SoundBridge/issues/228)）。上表单元格不改。

**更正二（2026-11-21，收口后审计）**：`UI-V8` 与 §1.3 的「`mListMask` 高度 0」不成立。`mListMask` 构造时设了 `setMinimumSize(310, 50)` 与 `setMinimumHeight(50)`；`resizeEvent` 与构造末尾的 `setGeometry(..., 0)` 受最小高度约束，实际高度被钳制为 50。其真实状态是「`hide()` + `WA_TransparentForMouseEvents` + 有效高度 50」；判据实质（不覆盖列表、不拦截鼠标、不参与可见布局）成立，字面「高度 0」作废。`UI-V8` 的核对口径以本条为准。

**更正三（2026-11-21，[#228](https://github.com/wt159/SoundBridge/issues/228) 落地）**：`UI-V2` 的通过条件恢复为原文口径——最小尺寸 `960×540` 下无重叠、无裁切，且列表出现滚动条。此前「收窄为默认 `1200×720` 无裁切」只覆盖缺口期，随本票落地作废；`UI-V2` 的判定列（「缩到 960×540 截图」）也因此重新可用。上表单元格不改。

**更正四（2026-11-21，地图 [#235](https://github.com/wt159/SoundBridge/issues/235) 落地）**：`UI-V8` 作废——`mListMask` 是死对象（构造时几何高度被 `setMinimumHeight(50)` 钳制、`hide()` 后从未 `show()`、无任何消费方），随三控件转正一并删除，`mListMask` 也不再是锚点（§1.3 该行同步作废）。删除理由与替代物见 ADR [0015](../docs/adr/0015-popup-base-and-list-mask-removal.md)：列表底部不再需要遮罩，浮层自行管理边界。上表 `UI-V8` 单元格保留时点原文。

**更正五（2026-12-06，裁决 [#431](https://github.com/wt159/SoundBridge/issues/431)）**：`UI-V4` 的判定口径、`UI-V2` 的滚动条半边与 `UI-V6` 的适用范围按本条执行；上表单元格保留时点原文。

1. `UI-V4`：不再判「选中 / 播放中 / hover 三种状态色两两不同」。该判法只约束背景一个通道，一旦两个状态共用背景就必然判不过，也无法表达 hover 与选中的语义差。改判**通道三元组 `(背景, 竖条, 字重)`**：三态的三元组两两不同，且任两态叠加（选中 + 播放中、hover + 选中、hover + 播放中）后的三元组与这两个状态各自单独出现时都不同。三元组由 `MainWindow::listRowStyle()` 纯函数给出、机器断言，因此仍为半自动分级；「好不好看」永久人工，`UI-V3` 口径不变。
2. `UI-V2` 的滚动条半边（「列表出现滚动条」）口径不变。滚动条由 6 px 加宽至 8 px、handle 不透明度上调并给槽加底色——这只会让「有滚动条」更容易判，不会把「有」判成「无」。
3. `UI-V6`：选择器约束的适用范围由「`style.qss`」扩为「**全部样式来源**」。`QWidget::setStyleSheet()` 的运行期调用一律视为 `UI-V6` 不满足；唯一允许的样式装载点是 `app/main.cpp` 中 `qApp->setStyleSheet()` 读取 qrc 内 `style.qss` 的那一处。核对方式 A：全仓库 `setStyleSheet(` 只允许出现在该装载点。并回 qss 时选择器由类型选择器升为 ID 选择器（`QListWidget::item` → `QListWidget#mListWidget::item`），因控件级样式表整体删除，不存在特异性竞争；`padding` / `border-bottom` 是否仍生效须以截图核对，不靠推导。

**更正六（2026-12-06，地图 [#427](https://github.com/wt159/SoundBridge/issues/427) / 执行票 [#438](https://github.com/wt159/SoundBridge/issues/438)）**：`UI-V1` 右栏的首项由「封面」改为「歌词」；上表单元格保留时点原文、「判定方法」与双栏顺序判据不变。

1. 右栏自上而下改为「歌词区（`mLyricsView`，占原 320×320 封面方框）/ 进度 / 时间 / 次级控制」。左栏一字不动，两栏宽度与 `UI-V2` 的最小尺寸口径（960×540）也不动——歌词区沿用封面位的既有几何，不新增高度需求。
2. 原「封面」不是独立控件：它是 `mLabel[1]` 上的一张固定 qrc 图（`:/images/cd.png`），没有锚点、没有判据。它不再显示，资源文件保留在 qrc 内（`UI-V7` 逐条核对 `qrc` 中每个 `<file>` 在磁盘存在，与是否被引用无关）。删除资源本身不在本图范围内。

**更正七（2026-12-11，收口审计，[#474](https://github.com/wt159/SoundBridge/issues/474)）**：本节首行「本文不写像素与色值」按本条收窄口径；该行原文保留，`UI-V1`–`UI-V10` 的判据内容一字不动。

1. **口径**：该句读作「**视觉观感判据不以字面色值 / 像素为通过条件**」——`UI-V3` 原文即「不以特定色值为判据」，`UI-V4` 判的是通道三元组 `(背景, 竖条, 字重)` 而非具体色号。机检背景：全文 `#[0-9a-fA-F]{6}` 命中 5 处、`[0-9]+ px` 命中 10 处，逐条核对后**没有一条是把截图采样值当通过条件**，故此句只能按「判据口径」读，不能按「全文不得出现字面量」读。
2. **允许引用的两类位置**：① 描述性段落（§3.2 的「3 px 强调竖条」、§3.7 的「16 px 字号」「约 40 px 量级」）；② 映射表判据（`UI-M7` 的 `#5edcf3`）。后者断言的是**代码常量的映射关系**（`listrow::kAccent` 与三态三元组），落点是纯函数返回值，不是对 `grab()` 结果的像素采样——与 `UI-V4` 同性质，故不构成「以字面色值为判据」。
3. **判据不因本条增减**：条数与分级以 §9.7.2 的计数注记为唯一真源，本条不复制数字；锚点集合（§1.3）不变。

**更正八（2026-12-11，地图 [#476](https://github.com/wt159/SoundBridge/issues/476) / 裁决 [#478](https://github.com/wt159/SoundBridge/issues/478) / [#480](https://github.com/wt159/SoundBridge/issues/480) / 执行票 [#481](https://github.com/wt159/SoundBridge/issues/481)）**：§8.8 与 §9.7.2 的 `UI-M2` / `UI-M6` / `UI-M7` 与 `UI-L4` / `UI-L5` 的**判定口径**按本条执行；上表单元格与判据行的原文一律保留。

1. **`UI-M2` 改判三元组**：「打开面板后，播放行的行装饰三元组与主列表同一行**逐项相同**（背景 `kRowSelectedBg`、竖条有、加粗有），非播放行三项皆无」。断言三层：① `item->data(listrow::kRolePlaying)` 与播放下标一致；② 面板委托 `visualFor(false,false,true)` 与 `listrow::rowVisual(false,false,true)` 逐项相等；③ 把面板委托 `paint()` 渲进 `QImage` 后采样行左边界 +1 px，与同行右侧背景不同。**追加两条否证**：角色位与下标一致、`item->foreground()` 为样式默认值——没有第二条，「恢复 `setForeground`」这一变异不会变红。分级仍**自动**。
2. **`UI-M6` 只判「共用」**：保留「逐行槽文本一致（含 `--:--` 档）」与「`toolTip` 逐字一致」两半；删除「面板行装饰与 `UI-M2` 的青色前景 + 加粗不变」整句——装饰归 `UI-M2`，同一件事不在两条判据里各写一份（双副本正是 #474 查出的缺陷形态）。分级仍**自动**。
3. **`UI-M7` 整条反转**：8 组合 `paintBar == playing`（仅播放项为真）；面板委托 `visualFor(h,s,p)` 与 `listrow::rowVisual(h,s,p)` **8 组逐项全等**（替代原「只多一条竖条」的弱表述）；hover 背景仍为 `kHoverBg`、当前行与播放行背景仍为 `kSelectedBg`；叠加态字重仍取自播放。保留「面板委托回调不是 `nullptr`」的活对象检查——该缺陷形态不因本图消失。分级仍**自动**。
4. **`UI-L4` 与 `UI-L5` 的归属纠正**：`UI-L4`（点滚动区外 / 越界）只判「无可见变化」，**不判可见条数**；可见条数（`scrollToItem` 后目标行落在 `visualItemRect` 可见区）归 `UI-L5`。§9.7.2 `L` 区合并判别式行里两者的措辞以本条为准。
5. **计数**：在册总数 **101 不变**，自动 89 / 半自动 9 / 人工 3 均不变。本更正为**等量替换**（改判 + 删半句 + 反转 + 追加半边），不新增条目；新增须在 §9.7.2 计数注记显式登记。
6. **三件不在判据里的事**（已知弱判据，接受并写明兜底）：① 竖条宽度只由 `kBarWidth` 的唯一字面量保证（文本核对，不设像素判据——物理宽度随 DPI 变，设了会给高 DPI 造假红）；② 「面板当前行不得加第三装饰」靠本节条文 + §9.3 步骤 29 目视；③ `rowVisual` 与 `listRowStyle` 双源同值时断言不出，靠周期性审计复查。

**更正九（2026-12-11，地图 [#487](https://github.com/wt159/SoundBridge/issues/487) / 裁决 [#492](https://github.com/wt159/SoundBridge/issues/492)）**：§8.6 的 [#476](https://github.com/wt159/SoundBridge/issues/476) 注记第 4 条把两处滚动条宽度登记为「8 vs 6 px」，与运行值不符；列表「行宽」的取值口径按本条执行。上表与各处既有原文一律保留。

1. **时点值**：主列表 **8 px**（qss 生效）、面板 **17 px**（`QStyle` 原生 extent，qss 的 `6px` 首次 polish **不生效**）。成因已实测：`QAbstractScrollArea` 构造期即创建滚动条子控件，此时尚未 `setObjectName`，祖先选择器 `QListWidget#mPanelList QScrollBar:vertical` 匹配失败且结果被 `QStyleSheetStyle` 缓存；主列表恰好是**无父构造**（首次 polish 推迟到 `show()`，那时名字已就位），所以 8 px 生效。⇒ **决定变量是「构造时有没有父」，不是对象名也不是哪一处列表**。`hide` / `show`、事件循环推进、对列表 `unpolish + polish` 均不改变 17，不存在「首次与后续打开宽度不同」的运行期不稳定。
2. **行宽真源 = `viewport()->width()`**：§8.6 的 `300` 是**控件宽**（300 宽 − 2×6 内边距 = 288），不是行宽。任何判据**不得**由控件宽减内边距、再减滚动条宽度来推导行宽。
3. **滚动条宽度是样式偏好、不是契约**：任何判据不得以 `QScrollBar { width }` 的取值、也不得以「面板比主列表窄」为前提——修一次滚动条就要改一次判据，正是 [#474](https://github.com/wt159/SoundBridge/issues/474) 的复发形态。
4. **`UI-V2` 的滚动条半边不变**：它判「有没有滚动条」，不判宽度，故本条不下调也不上调该判据。
5. **不在本条修**：改「面板改无父构造」是独立的图外执行票 [#493](https://github.com/wt159/SoundBridge/issues/493)，落地后上面第 1 条的 17 会变 6。本条**不把 17 写成将来值**，第 1 条只作时点记录。
6. **构造顺序契约（[#493](https://github.com/wt159/SoundBridge/issues/493) 落地，2026-12-12）**：列表控件一律**无父构造** → `setObjectName` → 交给布局，即「`objectName` 必须在**首次 polish 之前**就位」。面板按此改为 `new QListWidget()`（原 `new QListWidget(this)`），第 1 条的 17 变 **6**，于是 §8.6 的 [#476](https://github.com/wt159/SoundBridge/issues/476) 注记第 4 条「8 vs 6 px」**重新为真**；面板行宽 271 → 282（名称区 218 → 229，§3.1 注第 5 条的锁宽承诺不变）。qss 一字未改。
7. **第 3 条的边界与 `UI-L11`**：第 3 条禁止的是「以滚动条宽度为**前提**推导行宽」与把字面值写成通过条件；它**不**禁止把两处控件之间的**相对关系**作断言对象。`UI-L11` 的 `0 < panelSbW < mainSbW` 编码的是 §8.6 登记的有意密度差异，对字体、DPI 与密度微调都不敏感（改 6 → 5 仍绿，只有面板不再比主列表窄才红）。该判据的 `StyleSheetScope` **必须包住窗口构造**：运行期重新 `setStyleSheet` 会重新 polish 并抹平构造顺序缺陷，只包断言则判据恒绿；这条位置要求由判据内的状态断言（构造前 `qApp->styleSheet()` 非空）守护，不靠注释。

**更正十（2026-12-12，地图 [#498](https://github.com/wt159/SoundBridge/issues/498) / 裁决 [#499](https://github.com/wt159/SoundBridge/issues/499)、[#501](https://github.com/wt159/SoundBridge/issues/501)、[#502](https://github.com/wt159/SoundBridge/issues/502)）**：§2.5 的两处契约陈述（`列表 | 空，无占位提示`、`不新增空状态引导文案（界外：§10）`）与 §3.5 的「目录不存在：列表为空」按本条执行；三处原文一律保留，**§10 第 9 条不解除**。

1. **判定对象改写，不是边界移动**：列表区允许出现**一条状态标识档英文短句**，说明「空在哪一层配置」（§8.13）。它不构成「空状态引导」——不含动作指向、不含控件、不含下一步建议。分界线是**「引导」= 动作指向**，不是「能否出现文字」：`NO LYRICS` 与 `NO LIBRARY FOLDER` 同属一格（§1.4 注）。
2. **§10 零改动**：第 9 条「空状态引导文案、首次使用引导、关于对话框」三条仍全部界外，本图**未对任何一条做定向解除**，故 §10 不新增解除注记。判据方向相反：将来若在空态文案里写入动作（点名按钮、给快捷键、放链接、内嵌可点控件），那是**越界**，不是本条的延伸。
3. **为什么不需要指向**：入口 `btn_add` 是**文字按钮**（`Add music`，§8.10 明写「恒 `enabled`——空列表恰是最需要入口的场景」）⇒ 空列表时屏幕上已有用英文词语表达的下一步。可发现性由**可见的文字入口**兑现，不由文案指代兑现；它由 `UI-LIB1` 的追加半边守着，**不为同一件事新增第二条判据**（更正八第 2 条）。
4. **真值条件**：文案指称对象必须是**配置层**（`folder`），不得写 `NO MUSIC` / `NO TRACKS` 一类数据层断言——数据态（根存在但 0 行）一律沉默（§8.13），写数据层会在「目录里确有文件但不被支持」时成为**假陈述**。
5. **视觉与几何不新增需求**：叠层在视口内居中、零边距布局、不占垂直空间、不改行高与行宽 ⇒ `UI-V1`–`UI-V3` 口径不变，`UI-V2` 的 960×540 判法不变。
6. **计数与锚点**：在册判据 **102 → 103**（自动 90 不变、半自动 9 → 10、人工 3 不变），锚点 **34 → 35**（`mEmptyHint`）。明细以 §9.7.2 的计数注记与 §1.3 表为唯一真源，本条不复制判别式。

## 8. 占位控件与转正控件

> **读法（2026-11-21，地图 [#235](https://github.com/wt159/SoundBridge/issues/235)）**：本节原题「占位控件」。三个占位控件转正后，§8.1–§8.3 只对**将来**新增的占位控件有效（`UI-H1..H3` 已退役，保留时点原文），§8.4–§8.8 是转正后的可见语义与判据。当前占位清单为空。

### 8.1 定义与规则

占位控件 = 已出现在界面上、但功能未实现的控件。规则：

1. 必须可见；
2. 必须 `enabled == false`；
3. 必须 `toolTip == "Not implemented"`；
4. 不得 `checkable`（避免图标悬挂成「已开启」）；
5. 点击零副作用（禁用后不产生信号）。

### 8.2 登记表

| 锚点 | 控件 | 处置 |
|---|---|---|
| `btn_favorite` | 收藏 | 禁用 + 去掉 checkable + tooltip |
| `btn_menu` | 播放列表菜单 | 禁用 + tooltip |
| `btn_volume` | 音量 | 禁用 + tooltip |

现状（2026-11-21）：三者均 `enabled`；`btn_favorite` 为 `checkable` 且点击只切换图标，属 `UI-H1` 不满足；`btn_menu` / `btn_volume` 为空槽。由执行票修正。

功能实现（收藏存储、播放列表面板、音量接口）属界外（§10）；将来实现时先改本节与锚点表。

**转正（2026-11-21，地图 [#235](https://github.com/wt159/SoundBridge/issues/235)）**：上段「属界外」与 §8.2 的「现状」段均为时点文字，保留原文。三个控件已按本节准入流程转正：先扩 §1.3 锚点表（新增 5 个锚点），再改写 §10 的三条界外（见 §10 注记），最后由 §8.4–§8.8 给出可见语义与判据。§8.1 的五条规则对**将来**新增的占位控件继续有效；当前占位清单为空。

### 8.3 判据

| 编号 | 输入/前置 | 期望 | 类 |
|---|---|---|---|
| `UI-H1` | 三个占位控件 | `enabled == false`、`toolTip == "Not implemented"`、`!isCheckable()`（收藏） | A |
| `UI-H2` | 点击三个占位控件 | 无信号、无状态变化、无弹窗 | B |
| `UI-H3` | 锚点集合 | 未登记控件不得出现（与 §1.3 比对） | A |

**注（2026-11-21，地图 [#235](https://github.com/wt159/SoundBridge/issues/235)）**：`UI-H1` 的「三者均禁用」在三控件转正后不成立，`UI-H2` 的「点击无反应」同理。三条判据**退役**，替代判据见 §8.8；上表保留时点原文，不再执行。

### 8.4 收藏

- **键**：`TrackInfo::id`（`trackIds[currentTrackIndex]`），派生自 `fullPath` 的归一化形式（ADR [0014](../docs/adr/0014-track-identity-and-favorites-ownership.md)）。收藏集合是**本地偏好**，不进 `PlayerViewState`、不回调下发。
- **归属**：app 持有。SDK 只提供稳定键，不提供收藏状态。
- **toggle**：点击在「当前曲目 id ∈ 集合」上取反；图标与 `checked` 立即变化，不等任何回调。
- **可见**：`checkable == true`；`checked` → `btn_favorite_yes.png`，`!checked` → `btn_favorite_no.png`（qss `#btn_favorite:checked` 分支已就绪）；提示文案 `Favorite` / `Favorited`。
- **切曲**：`checked` 由新曲目的 id 决定；允许一帧内残留旧值，下一次渲染纠正（同 §2.1 口径）。
- **不可收藏**：当前曲目 id 为空（无当前曲目、或来源无路径）→ `enabled == false`、`checked == false`、提示 `Favorite`。
- **悬挂条目**：文件被删/改名后 id 失效，条目**保留不清理**；同路径文件重新出现即恢复收藏态。不做启动期 GC。
- **不做**：收藏夹列表、按收藏筛选、收藏排序、列表行上的收藏标记。
- **持久化**：`library/favorites`，toggle 后立即写（§6.1）。

### 8.5 音量

- **取值范围**：整数 `0..100`。`0` = 输出全零 PCM；`100` = 增益 1.0，字节原样输出。**不支持 >100**（不做软件放大，因而不需要削波策略）。越界按端点钳制，不报错。
- **静音**：独立布尔，与取值正交。静音**不改** `volume` 值；取消静音恢复到原值。拖动 `mVolumeSlider` 视为「要听」，自动解除静音。
- **生效时机**：SDK 在下一次消费拍起按新值输出；稳态设备队列深度约 256 KiB，因此**改动在已排队 PCM 播完后才可听（≈1.5 s 量级）**。本文**不承诺**毫秒级上限，判据只写「最终一致」（见 §8.8）。规格依据 ADR [0013](../docs/adr/0013-software-volume-gain.md)。
- **生命周期**：跨曲目、跨 `stop`/`play`、跨设备重开（LIVE 重连）保持。增益是会话级设置，不是曲目级状态。
- **交互**：点 `btn_volume` 打开 `mVolumePopup`（不切换静音）；滑杆 `0..100`、单步 1、横向；拖动即改（不等松手）；`btn_mute` 切换静音。
- **可见**：`btn_volume` 提示 `Volume: <n>%`，静音时 `Volume: muted`；`mVolumeSlider` 值等于 `volume`；`btn_mute` 的 `checked` 等于静音态，文本 `MUTE`。
- **采样格式**：按设备格式 `m_devSpec.format` 分派，S16 / S32 / FLT32 / U8 / S8 都按各自位宽缩放；其它格式（S24、`*BE` 变体等）**直通不改**并记一次 Warning——宁可音量失效，也不把字节解释错。ADR [0013](../docs/adr/0013-software-volume-gain.md)。
- **不做**：多输出设备选择、系统音量、设备级音量（SDL2 无此能力，见 ADR 0013）、>100 放大。

### 8.6 播放列表面板

- **打开**：点 `btn_menu`。播放列表为空时 `btn_menu` 为 `enabled == false`（提示仍为 `Playlist`），因此**不存在空面板**。
- **内容**：与主列表同源（`viewState.playlist`），条目文本 = `TrackInfo.name` 原样（同 §3.1）；播放中的行用青色前景（`#5edcf3`）+ 加粗标识。不显示序号、时长、收藏标记、失败标记。
- **点击语义**：点任意行 = `selectTrack(row)`（与 §3.3 一致，含"点当前行 = 从头重播"），随后面板关闭。
- **跟随**：面板可见期间 `onTrackChanged` 更新高亮并滚动到居中；主列表的选中态仍由既有渲染路径负责，面板**不反向写**主列表。
- **规模**：打开时全量填充（千曲量级可接受，约数十毫秒）；`setUniformItemSizes(true)`。
- **不做**：增删、重排、清空、搜索、拖放、多选。列表增删需要 SDK 新增公开接口并联动播放状态机、失败集合与随机模式，属界外（§10）。

**注（2026-11-22，地图 [#260](https://github.com/wt159/SoundBridge/issues/260)）**：上一条「不做」中的「增删」「清空」已被本图**部分解除**——删除单条与清空纳入，语义见 §8.9；**重排、搜索、拖放、多选仍属界外**。同时，「面板条目文本不显示序号、标记」与「点任意行 = `selectTrack(row)`」两条不变：编辑能力只通过键盘手势与底部操作条进入，**不给列表行增加任何控件或装饰**。

**注（2026-12-13，地图 [#535](https://github.com/wt159/SoundBridge/issues/535) / 裁决 [#541](https://github.com/wt159/SoundBridge/issues/541) / [#540](https://github.com/wt159/SoundBridge/issues/540) / [#542](https://github.com/wt159/SoundBridge/issues/542)）**：正文「不做：增删、重排、清空、搜索、拖放、多选」中的**「重排」「搜索」两格**已由本图纳入——重排见 §8.14（面板底部操作条的 `MOVE UP` / `MOVE DOWN`），搜索见 §8.15（主列表上方常驻输入框）。**「拖放」「多选」仍在界外**；「增删」「清空」由 §8.9 部分解除。上条（2026-11-22）的「重排、搜索、拖放、多选仍属界外」因此只剩后半。

同时登记一条**刻意单向不同构**（后续审计不得当缺陷报）：**面板不参与过滤**。本节「与主列表同源」的「同源」指 `viewState.playlist`（数据源），**不是**主列表的视图态——面板的 row 恒等于全局下标，因此面板**不设第二只搜索框**（与「重排只在面板」同向：一条能力只落一处，判据才不需要两套映射）。

**注（2026-11-22，地图 [#273](https://github.com/wt159/SoundBridge/issues/273)）**：本节「规模：千曲量级可接受，约数十毫秒」的**前置限制已解除**——入列的探测租约在 `getAudioSpec()` 之后即释放（[`streaming-playback-spec.md`](streaming-playback-spec.md) §4.5），列表条目不再每曲常驻一个打开的文件句柄，因此 [#270](https://github.com/wt159/SoundBridge/issues/270) 取证的「第 509 条起 `fopen` 失败」不再成立。面板填充本身仍是 UI 侧全量填充，既有数值与措辞一字不动；本注记只登记「千曲可入列」这一前提已由 SDK 侧满足。

**注（2026-12-10，地图 [#442](https://github.com/wt159/SoundBridge/issues/442) / 执行票 [#445](https://github.com/wt159/SoundBridge/issues/445)：面板同步时长槽）**：本节「不显示序号、时长、收藏标记、失败标记」一句中的**「时长」按本注收窄**——面板显示与主列表**同一时长槽、同一口径**（§3.1 注、§3.7），其余三项（序号 / 收藏标记 / 失败标记）仍不显示。

- **共用绘制单元，装饰各自不变**：面板与主列表共用同一「名称区 + 时长槽」的绘制单元，但行装饰不合并——主列表仍是 `(背景, 竖条, 字重)` 三元组（§3.2 注），面板仍是「播放中青色前景 + 加粗」（`UI-M2` 口径不动）。统一两套视觉语言仍属界外。
- **§8.9 的「不给列表行增加任何控件或装饰」在此时读作「不给列表行增加编辑入口」**——时长槽是信息字段，不是控件，不承载任何手势，也不改变「编辑能力只通过键盘手势与底部操作条进入」这条约束。
- 面板尺寸与 `setUniformItemSizes(true)` 不变；槽宽按面板行宽重新量测（§3.7 的同一算法），不锁定与主列表相同的像素值。

**注（2026-12-10，地图 [#453](https://github.com/wt159/SoundBridge/issues/453)，裁决 [#454](https://github.com/wt159/SoundBridge/issues/454)：面板同步 `toolTip`）**：上列各条不变，本条只登记一条**对称扩项**——`toolTip` 属「共用」的那一半（与时长槽同性质）：面板的 `toolTip` 与主列表**逐字一致**，两边共用同一组装函数；面板此前**没有任何** `toolTip`，本条等于给它新开这条通道（每项一次 `setToolTip`，与既有 `setData` 同批）。行装饰（播放中青色前景 + 加粗）仍各自不变。

**注（2026-12-10，地图 [#466](https://github.com/wt159/SoundBridge/issues/466) / 裁决 [#467](https://github.com/wt159/SoundBridge/issues/467)：面板当前行的可见呈现）**：上列 [#442](https://github.com/wt159/SoundBridge/issues/442) 注记中的「行装饰（无竖条、**无行背景**、播放中青色加粗）不变」，其「无行背景」读作**「播放行不用背景表达」**，不是「面板永不使用背景」（读法先例：本条上文「`§8.9` 的『不给列表行增加任何控件或装饰』读作『不给列表行增加编辑入口』」）。本注固定的是**当前行**这一态：

1. **当前行由背景表达**，取与主列表**同一个** `kRowSelectedBg`；播放行仍只靠前景（`#5edcf3`）与字重，面板**仍无竖条**。
2. **三态取值**（与主列表同构，面板少一条竖条）：

   | 状态 | 背景 | 竖条 | 字重 | 前景 |
   |---|---|---|---|---|
   | 仅当前行 | `kRowSelectedBg` | 无 | 常规 | 默认 |
   | 仅播放 | 无 | 无 | 加粗 | `#5edcf3`（`UI-M2` 不动） |
   | 当前行 + 播放 | `kRowSelectedBg` | 无 | 加粗 | `#5edcf3` |

3. **此前这一态两个绘制路径都没画**：共享委托按设计清掉 `opt.state` 的 `State_Selected`（§3.2 注记「文本色不承载行状态」的配套），qss 从未给 `#mPanelList` 写过 `::item:selected`，面板又给委托传了空视觉回调。三者叠加 ⇒ 方向键移动光标时界面无任何变化，而 `Delete` 作用的正是该行（见下一条注记）。
4. **三态映射只有一份实现**：下沉到 `listrow`，`MainWindow::listRowStyle` 与面板都转调它；禁止在面板里复制第二份（两处漂移时「同一状态两种呈现」会重新长出来）。
5. **hover 不再双层叠加**：由委托的 `kRowHoverBg` 统一承担，`#mPanelList::item:hover` 的 `background` 改为 `transparent`，**规则本身保留**——删掉它会让 viewport 失去 hover 追踪、委托拿不到 `State_MouseOver`（与 `#mListWidget::item:hover` 保留空规则同一理由）。
6. **不构成视觉语言收敛**：本注只补面板缺的一个状态，不改配色体系、不给面板加竖条、不碰主列表——[#444](https://github.com/wt159/SoundBridge/issues/444) 对「统一两套视觉语言」的界外裁定不变。

**注（2026-12-10，地图 [#466](https://github.com/wt159/SoundBridge/issues/466) / 裁决 [#468](https://github.com/wt159/SoundBridge/issues/468)：面板内的键盘只服务删除）**：`Delete` 与方向键都由 `PlaylistPopup::keyPressEvent` **同层拦截**，不依赖焦点是否真的落进列表——`showEvent` 里的 `m_list->setFocus` 只是尽力而为，offscreen 实测 `QApplication::focusWidget()` 是浮层自身，靠焦点的写法行为随宿主而变。方向键移动的是 `mPanelList` 的 `currentRow`，正是 `Delete` 会读的那个量（不另立「光标下标」）。语义定死为：**方向键只用于定位删除目标，`Enter` 无动作**——不加第二条选曲入口，`§8.6` 的「点任意行 = `selectTrack(row)`，随后面板关闭」仍是唯一入口。这也是上一条注记「当前行必须可见」的直接理由：`Delete` 作用的对象就是它。

**注（2026-12-11，地图 [#476](https://github.com/wt159/SoundBridge/issues/476) / 裁决 [#478](https://github.com/wt159/SoundBridge/issues/478)）：面板的行装饰改由竖条承担，正文与 [#442](https://github.com/wt159/SoundBridge/issues/442) 注记的「青色前景」口径作废**。正文「播放中的行用青色前景（`#5edcf3`）+ 加粗标识」与 [#442](https://github.com/wt159/SoundBridge/issues/442) 注记末句「面板仍是『播放中青色前景 + 加粗』（`UI-M2` 口径不动）」的**外观口径**按下表执行，两处原文保留：

| 状态 | 背景 | 竖条 | 字重 | 前景 |
|---|---|---|---|---|
| 仅当前行 | `kRowSelectedBg` | 无 | 常规 | 默认 |
| 仅播放 | `kRowSelectedBg` | 3 px `kPlayingBar` | 加粗 | 默认 |
| 当前行 + 播放 | `kRowSelectedBg` | 3 px `kPlayingBar` | 加粗 | 默认 |

1. **播放态的数据通道**：`listrow::kRolePlaying` 是唯一载体，面板在 `PlaylistPopup::updateCurrentIndex` 逐项写入（先全量 `false`，再把播放项置 `true`）；`item->setFont` / `item->setForeground` 两处 item 级装饰写入删除，视觉由行委托按角色位取值。item 级 `setForeground` / `setBackground` / `setFont` 一律不得用于表达行状态，qss 的 `::item` 背景只允许 `transparent`（装饰来源白名单见 §3.2 注记第 1 条与 §7 更正八）。
2. **推翻两处界外表述**：[#466](https://github.com/wt159/SoundBridge/issues/466) 注记第 1 条「播放行仍只靠前景与字重，面板**仍无竖条**」与同注第 6 条「不给面板加竖条」**作废**；第 6 条后半句「不改配色体系、不碰主列表」仍成立。上文「装饰各自不变」一句同时作废，各处原文保留。
3. **为什么现在能推翻（三条）**：① §3.2 注记「文本色不承载任何行状态」早已把前景通道判死，面板用前景表达播放是同一不变量在一处被违反，不是第二种风格；② 三态映射已下沉为 `listrow::rowVisual` 单点（[#466](https://github.com/wt159/SoundBridge/issues/466)），两处只剩「竖条」与「前景」两个通道差异；③ 行装饰写入不再散落在 item 上，来源收敛后才谈得上「同一状态同一呈现」。
4. **本次刻意不统一的部分**（登记为允许差异，后续审计**不得**再当缺陷报）：字号 16 vs 13 px、内边距 `4px 8px` vs `2px 6px`、行分隔线（面板无）、滚动条 8 vs 6 px。理由：这些是信息密度选择，不是通道分歧；且每一处的量测与渲染同源，不存在 [#474](https://github.com/wt159/SoundBridge/issues/474) 那种「同一元素双来源」的形态。
5. **hover 与焦点**：hover 由委托统一承担、两处同值 `kHoverBg`（沿用 [#467](https://github.com/wt159/SoundBridge/issues/467) 注记与 `::item:hover` 空规则保留的做法）；面板内**不引入焦点环**，理由见 §3.2 注记第 5 条。
6. **代码状态（时点）**：本注记定的是**口径**——`app/popuppanel.cpp` 的 `updateCurrentIndex` 此时仍有 `setFont` / `setForeground` 各一处，`listrow::rowVisual` 仍未返回竖条。实现走图外执行票（与 §9.7.2 一致），本规格不声明落地。

**落地更新（2026-12-11，执行票 [#483](https://github.com/wt159/SoundBridge/issues/483) / PR [#484](https://github.com/wt159/SoundBridge/pull/484)，`e62d148e7`）**：上条第 6 项的时点状态已被实现取代——`PlaylistPopup::updateCurrentIndex` 删除 `setFont` / `setForeground` 两处 item 级写入，播放态改由 `listrow::kRolePlaying` 逐项写入（先全量置假再置真）；`listrow::rowVisual` 已返回竖条，宽度取 `listrow::kBarWidth = 3`（全仓唯一字面量）；`MainWindow::listRowStyle` 改为逐项复制共享映射，不再自行追加竖条。第 6 项的**口径不变**（装饰来源白名单、`kRolePlaying` 为唯一载体），只是「此时仍有」这句不再描述现状；第 1–6 条原文一字未改。

**注（2026-12-11，地图 [#487](https://github.com/wt159/SoundBridge/issues/487) / 裁决 [#492](https://github.com/wt159/SoundBridge/issues/492)：面板行宽的真源）**：上条 [#476](https://github.com/wt159/SoundBridge/issues/476) 注记第 4 条登记的「滚动条 8 vs 6 px」是**假值**，按 §7 更正九执行。对本节的具体后果有三条：

1. **面板行宽不是常量**：本节「尺寸」与 `PopupPanel` 的 `m_preferredWidth = 300` 给的是**控件宽**；行宽取 `viewport()->width()`（§7 更正九第 2 条），滚动条出现与否由其自身决定，不参与任何闭式推导。
2. **「槽宽按面板行宽重新量测」仍成立**：量测输入的「面板行宽」即 `viewport()->width()`，与主列表同一算法、不同输入值；本节 [#442](https://github.com/wt159/SoundBridge/issues/442) 注末句「不锁定与主列表相同的像素值」不变。
3. **格式可读性在面板同样成立**：面板行宽更窄（时点值 218 px，主列表 236 px），§3.1 的行为式不变量在面板**独立成立**，不靠「主列表够宽」外推；两处同构的判法见 §3.1 注第 7 条。

**注（2026-12-12，执行票 [#493](https://github.com/wt159/SoundBridge/issues/493)：滚动条宽度复位）**：上条第 1 条的「面板行宽不是常量」仍然成立，但**取值变了**——面板列表改无父构造后（§7 更正九第 6 条），qss 的 `6px` 真正生效，滚动条从原生 17 → **6**，因此面板行宽 271 → **282**、名称区 218 → **229**（主列表不变：8 px / 236）。于是 [#476](https://github.com/wt159/SoundBridge/issues/476) 注记第 4 条登记的「滚动条 8 vs 6 px」**重新为真**，该条不必再挂更正。上条第 3 条的具体数值按本条更新，**口径不变**（行宽仍取 `viewport()->width()`，不参与任何闭式推导）。

### 8.7 浮层底座

两个浮层共用 `PopupPanel`（ADR [0015](../docs/adr/0015-popup-base-and-list-mask-removal.md)）：

- **机制**：自绘 `QWidget` + `Qt::Popup`；无窗口装饰、不进任务栏。点外部关闭由 popup grab 提供，Esc 显式处理。
- **定位**：水平居中于触发按钮；垂直在按钮上方 8 px。上方可用空间小于浮层高度时翻转到按钮下方；左右钳制到 `QScreen::availableGeometry()`。
- **尺寸**：音量浮层 `200×56`；面板 `300×260`（可用高度不足时可压到 `120`，列表出滚动条）。
- **关闭**：Esc / 点外部 / 再次点同一按钮 / 面板内点条目。
- **焦点**：打开时由子类经 `initialFocusWidget()` 指定的控件取焦点（缺省为浮层自身；Esc 与键盘操作需要）；关闭后 `setFocus()` 回到触发按钮。
- **不做**：动画、阴影、圆角之外的装饰、多显示器边界的特殊处理。

**注（2026-11-30，地图 [#374](https://github.com/wt159/SoundBridge/issues/374)）**：本节原「两个浮层」现为**三个**——新增 `mAddPopup`（添加音乐菜单，§8.10），与另两个共用同一底座与同一套关闭/定位规则，不构成第二套浮层机制。菜单浮层的尺寸按内容自适应（`sizeHint()` + 内边距），本文不锁定具体像素。

**注（2026-12-06，地图 [#417](https://github.com/wt159/SoundBridge/issues/417)）**：浮层再增一个——`mUrlPopup`（URL 输入，§8.11），现为**四个**。底座、定位、关闭与焦点规则全部沿用；尺寸按内容自适应（`QLineEdit` + 两个按钮），不锁定具体像素。**ADR [0015](../docs/adr/0015-popup-base-and-list-mask-removal.md) 不修订、不新豁免**：文本输入没有「系统能力不可自绘」这个豁免理由。

**注（2026-12-22，第三轮候选 2）**：定位算式抽为 `placeNearAnchor` / `fitPopupHeight` 纯函数（`app/popuppanel.{h,cpp}`，只吃矩形与尺寸），`PopupPanel::popup()` 只解析一次屏幕与锚点；初始焦点改由 `initialFocusWidget()` 钩子在 `show()` 之后统一设置（音量 → 滑杆、面板 → 列表、添加菜单 → 首项、URL 浮层 → 输入框）。语义与判据不变：水平居中、上方 8 px、上方不足翻转、钳制到可用区域、关闭后回焦触发按钮；`UI-V9` / `UI-V10` 与 `LIB12` 继续通过。

### 8.8 判据

| 编号 | 输入/前置 | 期望 | 类 |
|---|---|---|---|
| `UI-F1` | `btn_favorite` | `isCheckable() == true`；qss 存在 `:checked` 与默认两条图标分支 | A |
| `UI-F2` | 收藏当前曲目后关闭重开 | 图标为已收藏态；集合键 `library/favorites` 含该曲目 id | B |
| `UI-F3` | 切到未收藏曲目再切回 | `checked` 依次为 `false` → `true` | B |
| `UI-F4` | 无当前曲目 / id 为空 | `btn_favorite` 禁用且 `unchecked`，点击不写入集合 | A（代码核对） |
| `UI-VOL1` | `setVolume(-5)` / `setVolume(150)` / 构造后默认值 | `0` / `100` / `100` | A（单测） |
| `UI-VOL2` | 增益数学 | S16 半幅样本减半、增益 0 输出全零、块内线性渐变端点正确、S32 / FLT32 各按自身满幅缩放（FLT32 钳到 `[-1, 1]`）、不支持的格式（如 S24）字节原样不动且返回 `false` | A（单测） |
| `UI-VOL3` | 拖滑杆到 60，关闭重开 | 提示 `Volume: 60%`；重启后滑杆仍 60 且输出音量一致 | B |
| `UI-VOL4` | 点 `btn_mute` 再取消 | 依次无声 / 有声；`volume` 值全程不变 | B |
| `UI-M1` | 空列表 / 非空列表 | `btn_menu` 依次 `enabled == false` / `true` | A（代码核对） |
| `UI-M2` | 打开面板 | 条目数与主列表一致；当前播放行为青色加粗 | B |
| `UI-M3` | 点面板第 3 行 | 播放第 3 首、面板关闭、主列表选中同步 | B |
| `UI-M4` | 面板打开时按下一首 | 高亮跟随到新行并居中 | B |
| `UI-M5` | 两个浮层 | `windowFlags() & Qt::Popup`；有 Esc 分支；关闭后焦点回触发按钮 | A（代码核对） |

音量「最终一致」的取证口径：改值后等待 **2 s** 再判断有无声音变化（覆盖 §8.5 的 ≈1.5 s 上界），不写「≤N 毫秒」这类依赖采样撞窗口的断言。

### 8.9 播放列表编辑（删除 / 清空）

**能力边界**：UI 只暴露「删除单条」与「清空」。「单文件追加」（SDK 的 `addTrack`）**没有 UI 入口**——合法入口只有 `QFileDialog`，它是 `QDialog` 子类，被 ADR [0015](../docs/adr/0015-popup-base-and-list-mask-removal.md) 否决；§10 的「打开文件/目录」仍是界外。该接口的现实用途是测试造数据。

**入口**

| 能力 | 入口 | 作用视图 |
|---|---|---|
| 删除单条 | `Delete` 键 | 主列表与面板列表两处都接 |
| 清空 | `btn_clear` + `mPanelConfirm` | 仅面板 |

- **接线方式**：不用 `QShortcut` / `QAction`，用 `keyPressEvent`。`QListWidget` 默认不处理 `Delete`，事件自然上抛——主列表上抛到 `MainWindow`，面板内由 `PlaylistPopup::keyPressEvent` 在 Esc 分支**之前**拦下并 `accept()`。理由：`QShortcut` 依赖窗口激活，在 offscreen 下判据会退化成「测快捷键有没有注册」。
- **操作对象**：`currentRow()`。`< 0`（空列表 / 无选中）时零命令。
- 面板内删除**不关闭面板**（删完还能接着删）；不改变 §3.3 的点击语义。
- 键盘只新增这一条序列，**不给列表行增加任何控件或装饰**（§8.6 的「不显示序号、标记」不变）。

**选中落点（只作用于列表编辑命令之后的第一次全量重建）**

删除后 `currentRow` 取 `min(删掉的行号, n-1)`，而不是播放行；其余刷新（启动扫描、切歌等）仍取播放行。理由：不这样规定，第二次按 `Delete` 删的会是「当前播放行」而不是「刚删掉那一条的邻居」，连删不可用。播放标记与加粗仍按 §3.2 由播放下标决定，与 `currentRow` 解耦。

**清空的确认形态**

`btn_clear` 不直接清空，先进确认态：

```text
[ CLEAR ]                                    常态
Clear all <n> tracks?   [CLEAR]  [CANCEL]    确认态（未发任何命令）
```

- 确认态存在期间 `btn_clear` 隐藏、`mPanelConfirm` 可见；点 `btn_confirmClear` 发**一次** `clearPlaylist()`；点 `btn_cancelClear` 复位。
- **复位规则**：面板关闭（Esc / 点外部 / 再次点 `btn_menu` / 点条目）即复位；下次打开必然是常态，不存在跨次残留。
- **不得使用 `QMessageBox`**（Windows + offscreen 必崩，§9.7.3）与任何 `QDialog`（ADR 0015）。确认条是 `PlaylistPopup` 内部的一行 `QWidget`，不新增第二套浮层机制。
- 单条删除**无确认**：可从目录重扫恢复，且确认会破坏「按 `Delete` 连删」。

**空列表不变量**

| 不变量 | 落地 |
|---|---|
| `trackCount()==0` ⇒ `btn_menu` 禁用 | 既有（`UI-A9`） |
| `trackCount()==0` ⇒ **面板必须关闭** | 新增：`renderPlayerViewState` 在 `playlist.isEmpty()` 且面板可见时 `hide()` |
| `trackCount()==0` ⇒ 主列表空、标题 `—`、`IDLE`、`00:00`、播放按钮 `unchecked` | 由 `onPlaylistChanged([])` + `onStateChanged(Stopped)` 驱动，形态与 §2.5 逐字相同 |
| `trackCount()==0` ⇒ 收藏键的当前 id 为空 | 既有守卫在空列表下必然落空，无需新增 |
| `Delete` 在空列表 / 无选中 | 零命令 |

**「有列表就一定有当前曲目」不成立**：删除到空时 SDK 会置空当前曲目（ADR [0018](../docs/adr/0018-playlist-edit-contract.md)），UI 不得假设两者同生同灭。

**与 `GLOSSARY.md` 的冲突（只登记，不改词条）**：`GLOSSARY.md:147` 写「同一份曲目数据、同一点击语义，**不支持增删或重排**」。本节解除了其中「增删」的一半（删除单条 + 清空），`GLOSSARY.md` 受「一字不动」约束，词条保留时点原文，以本节为准。规格内的「补位」是就地定义的一次性术语（见 ADR 0018），**不登记进 `GLOSSARY.md`**。

**注（2026-12-13，地图 [#535](https://github.com/wt159/SoundBridge/issues/535) / 裁决 [#541](https://github.com/wt159/SoundBridge/issues/541)）**：上段登记的「增删」一半之外，词条中「**或重排**」的一半亦已由 §8.14 解除。`GLOSSARY.md:147` 同受「一字不动」约束，判定仍以规格为准；上段原文保留，本条只补登记另一半。

**注（2026-12-13，地图 [#535](https://github.com/wt159/SoundBridge/issues/535) / 裁决 [#541](https://github.com/wt159/SoundBridge/issues/541)）：底部操作条由单按钮扩为一整行**。本节「清空的确认形态」只画了 `btn_clear` 一个控件；重排入口与它共用同一行后，布局与确认态的处置是——

1. **一行 `QHBoxLayout`**：`btn_moveUp`、`btn_moveDown` 在左，`btn_clear` 靠右（破坏性操作与移动操作分离，误点代价不同）。
2. **确认态隐藏整行**，不止 `btn_clear`：否则 `Clear all <n> tracks?` 挂着时还能点移动，`<n>` 立即过期。`mPanelConfirm` 在同一位置顶替整行。
3. `CANCEL` / 面板关闭**恢复整行**（沿用本节的复位规则：面板关闭即复位，下次打开必为常态）。
4. 本条的按钮语义、禁用表与落点见 §8.14；本节上文的三态示意保留时点原样。

**判据**：`UI-D1`–`UI-D8`，分级与判别式见 §9.7.2。

### 8.10 曲库入口与文件接入（2026-11-30，地图 [#374](https://github.com/wt159/SoundBridge/issues/374)）

**能力边界 = 两层模型**，界面不引入第三种来源：

| 层 | 来源 | 生命周期 | 是否改根 |
|---|---|---|---|
| **曲库根** | `library/music_root` 键 / 默认探测；`btn_addDir` 设置 | 持久，启动即扫 | 是（唯一根） |
| **瞬态加入** | `btn_addFiles` 打开的文件；拖入的文件与目录 | 会话内，重启即丢 | 否 |

**入口**

按钮行在既有 7 个按钮之后新增第 8 个 `btn_add`（文本与提示均 `Add music`，**恒 `enabled`**——空列表恰是最需要入口的场景）。点击弹 `mAddPopup`（`PopupPanel` 底座，§8.7 的机制、定位、关闭与焦点规则全部适用），含三项：

| 菜单项 | 文本 | 动作 |
|---|---|---|
| `btn_addFiles` | `Open files` | 多选文件 → 逐个 `addTrack`（瞬态） |
| `btn_addDir` | `Set library folder` | 选目录 → 写键 + 清空重扫（设为曲库根） |
| `btn_rescan` | `Rescan library` | 清空重扫当前根；无根可解析时零命令 + Warning 日志 |

- 三项恒 `enabled`；**取消 / 空返回一律零命令、零可见变化**。
- 本浮层只是三个动作的容器，**不承载设置项**；将来「打开 URL」可作第四项自然扩展（网络源接入的 UI 入口不在本图）。
- 按钮行宽度约束：`960×540` 下不得因第 8 个按钮出现裁切（`UI-V2` 复验）；放不下时只允许压缩间距，不允许隐藏按钮。

**打开文件（`btn_addFiles`）**

- 对话框为模态 `QFileDialog`，**默认 native**（不传 `DontUseNativeDialog`）；文件过滤器由 `ExtractorFactory` 注册扩展名生成（`*.wav *.mp3 ...`）。对话框外观不属本契约（§1.2）。
- 选择结果按**返回顺序逐个**下发 `addTrack`（路径按 UTF-8 传入）；**不复制文件、不改根、不持久化**。
- **不自动播放**。**选中语义**：空列表加入首条 → 该条成为当前曲目（SDK 发 TC），按 §3.4 选中并居中，状态仍 `Stopped`；非空列表追加 → 只有列表变化，当前曲目与选中不变，新行落在尾部，**不承诺保持滚动位置**、**不选中新行**。
- **重复路径不去重**：SDK 允许同一路径入列两次（两条记录共享同一 `id`，`id` 不保证列表内唯一）。收藏态按 `id` 判定，两行在各自成为当前曲目时都显示已收藏；删除其一另一条保留。**已知代价，不修**；UI 不做重复检测或提示。
- **失败**：逐个上报，不做 UI 层事后汇总；subtitle 按 §5.2 注记的「显式命令失败」档显示基础文案。

**设为曲库根（`btn_addDir`）与重扫（`btn_rescan`）**

- 两者都是「清空 + 重扫当前根」，**必须链式执行**：`clearPlaylist()` → **等列表空帧**（`onPlaylistChanged([])`）→ `addMusicDirectory(root)`。
  - 依据：`clearPlaylistSync` 内置 `cancelScan()`（ADR [0021](../docs/adr/0021-scan-thread-model-and-handle-budget.md) 决策 6「清空胜」），任何直接串联都会取消新扫描。
- **列表已空时直接扫**：不下发 `clearPlaylist`（空列表的清空是幂等丢弃、不发列表帧，链式等待会永久挂起）。
- **中间态**：允许可见空帧（空列表 + `IDLE`，形态同 §2.5），**不新增「扫描中」状态**、不做进度指示；结果按扫描序增量出现，**不承诺防闪烁**。
- **不做增量重扫**：SDK 无路径去重，重复扫同一根会让列表翻倍。
- 键写入：目录确认后**立即写** `library/music_root`，`closeEvent` 兜底。

**拖放**

`MainWindow` 启用 `setAcceptDrops(true)`；`mListWidget` 与 `mPanelList` **不启用** Qt 内建拖放（避免与外部拖入混淆）。

| 拖入内容 | 处置 |
|---|---|
| 单个/多个文件 | 逐个 `addTrack`（瞬态） |
| 单个/多个目录 | 逐个 `addMusicDirectory`（递归扫描由 SDK 扫描线程完成；不改根、不写键） |
| 文件 + 目录混合 | **先文件后目录**：先逐个 `addTrack`，再逐个 `addMusicDirectory` |
| 非 `file://` URL、其它 MIME | 拒绝（`dragEnterEvent` 即 `ignore()`） |

**注（2026-12-06，地图 [#417](https://github.com/wt159/SoundBridge/issues/417)）**：上表「非 `file://` URL、其它 MIME」一行的口径被本注记覆盖——`http://`（路径剥 `?#` 后不以 `.mpd` 结尾，大小写不敏感，与 `UrlSource::isMpdExtensionUrl` 同源）自本日起放行，按「瞬态加入」逐个下发 `addTrack`，**顺序追加在全部文件与全部目录之后**；`https://`、`.mpd` 与其它 scheme 仍**整批拒绝**（`dragEnterEvent` 即 `ignore()`，同批本地文件也一并不下发）。判定只认 `mimeData->hasUrls()`，不解析 `text/plain` 里的裸 URL。原行保留作时点记录，冲突以本注记为准。判据 `UI-LIB16` / `UI-LIB17`（§9.7.2）。

- **分派依据 = UI 线程单层 `QFileInfo` 判断**（`isFile` / `isDir`）。UI 线程**只做单层 stat**，不递归遍历、不读文件内容——ADR [0021](../docs/adr/0021-scan-thread-model-and-handle-budget.md) 的「UI 线程零文件系统访问」指扫描遍历，单次 stat 不违背。
- **预过滤只作用于拖放的单个文件**：大小写不敏感匹配注册扩展名；不匹配者剔除并计数，subtitle 显示 `N FILES IGNORED - UNSUPPORTED FORMAT`（§5.2）。**全部剔除 ⇒ 零命令** + 同档文案；部分剔除 ⇒ 正常下发其余 + 同档文案。目录内容**不预筛**（不遍历即无从预筛），由 SDK 扫描白名单负责。
- **接受态反馈 = 系统光标**（`acceptProposedAction()`），不做自绘高亮/边框；拒绝态 `ignore()`，系统显示禁止光标；无进行中指示（扫描结果增量入列即唯一可见性）。
- **连续添加目录接受「后者胜」**（ADR [0021](../docs/adr/0021-scan-thread-model-and-handle-budget.md) 决策 6）：后一次取代前一次，已入列条目保留，未完成部分取消且不产汇总。串行排队**不可实现**——`PlayerCallbacks` 无扫描完成/成功汇总信号（只有失败形态的 `onError`），UI 无法得知扫描何时结束。若将来需要排队或进度，须先扩 SDK 回调面（登记为 fog，不属本图）。
- **不做**：播放列表内部拖放重排、从应用内向外拖出（§10 界外）。

**测试接缝**

`AppUiPorts` 增**选择器注入**字段（文件/目录选择结果的提供者，形态与既有两缝同构；为空 ⇒ 生产路径弹 `QFileDialog`）。判据只锁两层：**注入返回值 → 命令口调用**（含顺序与次数）与**取消/空返回 → 零命令**。对话框本体的外观、native 与否**不做**自动化判据，真机冒烟覆盖「能弹出、能选、能取消」。测试**不弹真对话框**（offscreen 下静态入口模态阻塞），也**不用**「程序化点击内建 Open 按钮」路径。

**已知代价（明确接受，不修）**

1. 换根/重扫清掉瞬态加入（不记忆、不重放）。
2. 换根/重扫停止播放（清空是终态命令；#260 语义：非空列表清空后无当前曲目、`Stopped`）。
3. 可见空帧一闪。
4. 键指向缺失目录时不弹窗、不清键。
5. 多选多失败逐个上报；autoSkip 关时按 §5.4 各自弹窗，次数 = 失败文件数。

**判据**：`UI-LIB1`–`UI-LIB11`，分级与判别式见 §9.7.2；A 类静态核对见 `UI-A14`–`UI-A18`。

**注（2026-12-02，地图 [#390](https://github.com/wt159/SoundBridge/issues/390)）**：本节「曲库根」一层的**默认探测只属便携态**——安装态无默认探测（空根 ⇒ 不扫描、不告警）。形态判定与落点定义唯一在 [`distribution-spec.md`](distribution-spec.md) §4。本节其余承诺（两层模型、入口三项、打开文件的瞬态语义、换根/重扫的链式执行、拖放、测试接缝、五条已知代价）在两种形态下完全相同，不因形态分支。

### 8.11 打开 URL（2026-12-06，地图 [#417](https://github.com/wt159/SoundBridge/issues/417)）

网络音频源的 app 侧入口。**SDK 侧能力早已存在**（`HttpSource` / `UrlSource` / `HlsExtractor`，分派见 `sdk/MusicPlayList.cpp`），本节只定义入口、校验与呈现；`https://` / TLS 与 DASH 不在本节范围内。

#### 入口

`mAddPopup` 增**第四项** `btn_addUrl`（文本 `Open URL`，恒 `enabled`）→ 打开 `mUrlPopup`（`PopupPanel` 底座，锚 `btn_add`），内含 `mUrlEdit`（`QLineEdit`）+ `btn_urlConfirm`（`OPEN`）+ `btn_urlCancel`（`CANCEL`）。

- §8.10 的三项语义一字不动；三项 + 一项共四条，菜单尺寸随内容自适应。
- **不新增注入缝**：`AppUiPorts` 保持四字段。`mUrlEdit` 是非模态控件，判据可 `findChild` + `setText` + 点按钮直接驱动；选择器缝的存在理由是 native `QFileDialog` 在 offscreen 下不可驱动，URL 输入无此问题。
- 每次打开浮层**清空输入**并让 `mUrlEdit` 持焦点。

#### 提交与校验

提交入口 = 点 `OPEN` 或 `mUrlEdit` 回车（`returnPressed`）。提交时先**剥首尾空白**，再按下表判定：

| 输入 | 处置 | subtitle 文案（§5.2 增补的两条 UI 侧拒绝档） |
|---|---|---|
| 空 / 全空白 | 零命令，等同 `CANCEL` | 无 |
| 不以 `http://` 开头（含 `https://`、裸域名、`file://`） | 零命令 | `ONLY HTTP:// URLS ARE SUPPORTED` |
| 路径剥 `?#` 后以 `.mpd` 结尾（大小写不敏感） | 零命令 | `DASH IS NOT SUPPORTED` |
| 其它 `http://` | `addTrack(url)` **恰一次** | 无 |

- **三种终态都关闭浮层**：成功、预检拒绝、取消（`CANCEL` / Esc）。浮层是一次性命令面，不是表单；subtitle 在锚点上方，浮层开着时文案可能被遮挡。
- Esc 在 `mUrlEdit` 持焦点时同样关闭并丢弃输入（实现可用事件过滤器，不得换底座）。
- 成功路径**不自动播放**、不改根、不持久化、不去重（沿用 §8.10「打开文件」一节的瞬态语义与「重复路径不去重」口径）。
- 下发后的失败走 SDK `onError` → §5.2 基础文案（`path` 非空 ⇒ 无后缀），**不**复用上面两条预检文案。

#### 能力边界与呈现

- 只接受 `http://`：`https://` 在本构建**不可用**（`CONFIG_OPENSSL 0` + `CONFIG_GNUTLS 0`），UI 只提示不降级；`.mpd` 属 P4（`CONFIG_DASH_DEMUXER 0`）。
- 下发后的网络失败（`404` / DNS / 服务端忽略 `Range`）在 UI 侧**不可分**：`HttpSource` 只有 `OK` / `NO_INIT` 两个状态，统一落 `FILE CANNOT BE OPENED`。
- 列表与正在播放区标题 = URL **尾段文件名**（`parseFileName` 剥 `?#` 后取最后一段），不显示 host 或完整 URL；`artist` / `album` 恒空（全局现状，非 URL 特有）。
- LIVE（`durationMs == 0`）沿用既有呈现：滑杆 `maximum == 0` 不可拖、时长 `00:00`、状态 `NOW PLAYING`。**不新增徽标、走马灯或 `LIVE` 文案**。

#### 已知代价（明确接受）

1. 预检拒绝后输入不保留（换取「一次提交一个终态」）。
2. `http://` 之后的失败只能显示 `FILE CANNOT BE OPENED`（失败面不可分）。
3. 不做扩展名白名单：`http://x/a.txt` 会下发后由 SDK 拒绝（`FORMAT NOT SUPPORTED`）。
4. 同一 URL 可入列多次（与 §8.10「重复路径不去重」同口径）。
5. 拖放侧无「部分接受」：混入一个 `https://` 会让同批本地文件一起被拒（§8.10 拖放表下的 2026-12-06 注记）。

**判据**：`UI-LIB12`–`UI-LIB15`（§9.7.2）；拖放两条 `UI-LIB16` / `UI-LIB17` 挂 §8.10 注记；人工冒烟步骤 26–27（§9.3）。

### 8.12 歌词显示（2026-12-06，地图 [#427](https://github.com/wt159/SoundBridge/issues/427) / 执行票 [#438](https://github.com/wt159/SoundBridge/issues/438)）

本地 `.lrc` 的只读展示。**歌词此前是未登记能力，不是被否决的能力**：全仓库自有代码对歌词零命中（逐格式取证的时点快照见 [`docs/research/lyrics-and-position-channel-facts.md`](../docs/research/lyrics-and-position-channel-facts.md) §1），本节登记「同目录 `.lrc`」这一条路径。

#### 数据来源：只认 `.lrc`，零 SDK 改动

- 定位依据是 `TrackInfo::id`（ADR [0014](../docs/adr/0014-track-identity-and-favorites-ownership.md)）：归一化**绝对路径**（词法归一、分隔符统一 `/`、Windows 上大小写折叠）。app 侧由 `trackIds[i]` 反推目录，不新增 SDK 字段、不改 `PlayerCallbacks`、`SOUNDBRIDGE_ABI_VERSION` 保持 2。
- **必须目录枚举而非拼路径**：`id` 已丢原始大小写（实测 `d:/workspace/soundbridge/music/…` vs 磁盘 `D:\workspace\SoundBridge\music\…`），故取 `id` 的目录段 → 枚举该目录 → **忽略大小写**匹配基名。基名 = `id` 的文件名去掉最后一个扩展名。
- **接受两种变体**：`<基名>.lrc` 与 `<基名>.<lang>.lrc`（如 `song.zh.lrc`）。同目录同时存在时**精确匹配优先**；其余 `.lrc`（基名不同）一律不采。
- **网络曲目无歌词**：`id` 以 `http://` / `https://` 开头，或没有目录段（非磁盘绝对路径）⇒ 不定位、不读盘。
- 编码按 UTF-8 读取，剥 BOM。读失败（不存在 / 打不开 / 空文件 / 零可读行）统一落「无歌词」，**不弹窗、不报错、不做二次尝试**，只记一条日志。
- **读盘发生在渲染帧内，且只在身份键变化的那一帧**：一次目录枚举 + 一次小文件读取，量级为亚毫秒；位置帧不触盘（只重算当前行下标）。**不做缓存、不做异步**——异步会让「切歌即清空并重载」不再同帧，正是本设计要避免的中间帧。

#### 解析口径（`parseLrc`，纯函数）

| 形态 | 处置 |
|---|---|
| `[mm:ss]`、`[mm:ss.x]`、`[mm:ss.xx]`、`[mm:ss.xxx]`、`[mm:ss:xx]` | 时间标签。小数段按「秒的小数部分」解释并右补零到 3 位（`.5` = `.50` = `.500` = 500 ms） |
| 一行多个时间标签 | 展开为多行，文本相同、时间各一 |
| `[offset:+/-ms]` | 全文件生效，换算为 `max(0, 标签时间 - offset)`。可为正可为负，标签可出现在任意行 |
| 乱序 | 按时间**稳定**升序排列 |
| `[ti:]` / `[ar:]` / `[al:]` / `[by:]` / `[re:]` / `[ve:]` / `[length:]` 及任何非时间方括号组 | 该**整行**忽略（歌词行以 `[` 开头却含不可解析的组 ⇒ 视为元数据或畸形行，不猜） |
| 无任何时间标签的行 | 仅当全文件**都没有**时间标签时，作为纯文本歌词逐行保留（`timed == false`，无高亮）；有标签的文件里出现的裸文本行一律丢弃 |
| CRLF / 单独 LF / 单独 CR | 同一套换行切分 |

#### 呈现与状态

`mLyricsView`（`LyricsView`，`QWidget` 子类自绘）占原封面位，**不改双栏结构与宽度**（§7 更正六）。

| 档 | 触发 | 呈现 |
|---|---|---|
| `Empty` | 无当前曲目（列表空或 `currentTrackIndex < 0`） | 空白。不显示占位文案，对齐 §2.5 的沉默口径 |
| `NoLyrics` | 有当前曲目，但定位/读取/解析任一步落空 | 居中 `NO LYRICS`（§1.4） |
| `Lines` | 有可读歌词 | 单行呈现、超宽 `ElideRight`；当前行加粗并取强调色，其余行取次要色 |

- **当前行 = 最后一个 `timeMs <= positionMs` 的行**；首行之前返回 `-1`（前奏无高亮）。当前行垂直居中，上下按可见行数均分，**不做滚动条**、不接管键盘、不可选中、不响应鼠标——只读单向。
- **切歌即清空并重载**，两步在同一次渲染内完成（与列表标记同帧），不出现「先空白再出词」的中间帧。
- 位置唯一来源是 `PlayerViewState::positionMs`（ADR [0012](../docs/adr/0012-app-ui-contract.md) 单向口径）。本版**不新增位置通道**；高频刷新是否换窄信号由地图另一 frontier（[#439](https://github.com/wt159/SoundBridge/issues/439)）裁决。
- 文本不落 qss：颜色与字重是**行状态**（当前行 / 其余行）、由控件常量给出，与 §7 更正五第 3 条「样式收敛到 qss」不冲突——该条约束的是选择器来源，本控件不注册选择器。

> **注记（2026-12-06，裁决 [#439](https://github.com/wt159/SoundBridge/issues/439)）**：上一行「高频刷新是否换窄信号」已裁定为**不换**——依据、实测表与重开条件见 §2.4 注记。本节的取用口径（`positionMs` 只读、不新增通道、位置帧不读盘）不变。

> **注记（2026-12-10，地图 [#459](https://github.com/wt159/SoundBridge/issues/459) / 裁决 [#460](https://github.com/wt159/SoundBridge/issues/460)）**：上表 `Lines` 档「超宽 `ElideRight`」的**全文可及通道**——**被截断的行**在悬停时以浮层显示该行原文；**未截断的行**（`elidedText(原文) == 原文`）不产生浮层。浮层只补全文本：不改行状态（不加粗、不改色）、不参与「当前行」判定、不改变布局与可见行数。单行呈现与 `ElideRight` 截断本身不变。选 **逐行**而非整块（整块弹全词会遮挡歌词且无法定位到所指行）、选**仅截断时**提示（一屏约 11 行，无条件弹会持续遮挡；列表 `toolTip` 之所以无条件，是因为它承载「时长 / 目录」这类屏上永不可见的信息，而歌词未截断时原文已完整在屏）——两条取舍的完整理由见该裁决。

> **注记（2026-12-10，同上）**：上一段「不可选中、**不响应鼠标**——只读单向」读作「不接受点击 / 选中 / 滚动 / 键盘」；**悬停提示不构成交互**——它不改变任何状态，只把已被截断的文本补全。该控件因此不再声明 `WA_TransparentForMouseEvents`，鼠标事件由本控件接收。这不改变既有可达性：按 Qt 的拖放目标解析（`QWidgetWindow::findDnDTarget` 从鼠标下控件起沿 `parentWidget()` 上溯，直到 `acceptDrops()` 为真），歌词区未声明 `acceptDrops` ⇒ 落在该区域的拖入仍由主窗口处理（§8.10）；`MainWindow` 无任何鼠标事件重写，窗口内也没有命令依赖该区域的点击。

#### 不做

内嵌 tag（`USLT` / `LYRICS` / `©lyr` / `APEv2 Lyrics`，五类容器各需新增读取代码）、网络歌词（§11 界外 HTTPS）、逐字 karaoke 对齐、歌词编辑与偏移快捷键、多语言 `tr()`、封面加载（原封面位已让出，`:/images/cd.png` 保留但不再显示）。

> **注记（2026-12-20，地图 [#652](https://github.com/wt159/SoundBridge/issues/652) / 执行票 [#659](https://github.com/wt159/SoundBridge/issues/659) / [#660](https://github.com/wt159/SoundBridge/issues/660)）**：上段「内嵌 tag」一项已按执行票 #659 / #660 定向解除至 P1+P2 文本歌词标签的逐格式读取（P1 五格式 mp3 / flac / m4a / ape / asf·wma 与 P2 ogg / mkv·mka / opus / aiff·aif / wav；共享 `MKVExtractor` 的 `.w64` / `.au` / `.nsp` / `.amr` 仍恒空串）。**仍在界外**：网络歌词（§11 界外 HTTPS；网络源内嵌歌词恒空串）、逐字 karaoke 对齐、歌词编辑与偏移快捷键、多语言 `tr()`、封面加载，以及 `SYLT` / `SLT`、ID3v2.2 `ULT`、ASF 手写回退路径解析。上段原句保留不改。

#### 判据

`UI-LYR1`–`UI-LYR7`（§9.7.2）。人工冒烟：真实曲库放一首带 `.lrc` 的曲目，目视当前行随时间推进、长句右端省略、切歌整块换词。

> **注记（2026-12-20，执行票 [#659](https://github.com/wt159/SoundBridge/issues/659)）**：上一句的人工冒烟**追加两态步骤**（渲染、三态映射、`ElideRight` 与悬停浮层一字不变，人工判据仍 3 条）——① **两源都在**：给一首素材配同目录 `.lrc`，且该素材的内嵌文本歌词与 `.lrc` 内容不同；播放时只显示 `.lrc`（内嵌被忽略，不合并不追加）；删掉 `.lrc` 后重扫 / 切走再切回，同一首改为显示内嵌歌词，位置推进与当前行高亮照常。② **两源皆无**：切到既无 `.lrc` 也无内嵌歌词（或内嵌仅空白 / 被拒）的曲目，右栏立刻 `NO LYRICS`；再切回有内嵌歌词的曲目，内嵌整块出现；列表为空时歌词区空白。两种情形都不出现来源角标、提示或任何新增控件。

> **注记（2026-12-10，地图 [#459](https://github.com/wt159/SoundBridge/issues/459) / 裁决 [#461](https://github.com/wt159/SoundBridge/issues/461)）**：本节判据区扩为 `UI-LYR1`–`UI-LYR9`（`UI-LYR8` 自动、`UI-LYR9` 半自动，见 §9.7.2）；上一句的人工冒烟**追加一步**：悬停被截断的长句应读出全文，未截断的行悬停不弹浮层。「布局 / 命中几何」一律由同一份纯函数结果给出（绘制与命中不得各写一套算式）——两套算式漂移时浮层会指向错行，属目视最难发现的缺陷。

> **注记（2026-12-20，地图 [#652](https://github.com/wt159/SoundBridge/issues/652) / 裁决 [#655](https://github.com/wt159/SoundBridge/issues/655) / [#656](https://github.com/wt159/SoundBridge/issues/656) / [#657](https://github.com/wt159/SoundBridge/issues/657) / [#658](https://github.com/wt159/SoundBridge/issues/658) / 执行票 [#659](https://github.com/wt159/SoundBridge/issues/659)）**：本节歌词数据由**两源**供给——同目录 `.lrc` 文件（#438 起的既有来源，口径不变）与**内嵌文本歌词**（SDK 探测期从容器文本歌词标签解析并统一归一后的原文）。上列「不做」中「内嵌 tag」一项按 §10 定向解除（只解除到文本歌词标签逐格式实现，其余仍界外）；已落地的行（三态、当前行算法、`ElideRight`、悬停浮层、布局锚点、状态标识）一字不动。口径如下：
>
> 1. **两源只取一源、不合并**：`.lrc` 优先；仅当 `.lrc` 缺失 / 打开失败 / 零可读行（`parseLrc` 结果为空）时回退内嵌文本歌词；仍空 ⇒ `NoLyrics`。优先级只在 `MainWindow::updateLyrics` 一处发生，解析仍共用 `parseLrc()`。内嵌只取**一条**（多帧 / 多键不拼装、不合并）；同容器多条候选按「空描述档优先于非空档、各档按容器内帧 / 条目顺序、被拒或空白继续、首条非空白胜出」选一，**不按 locale / 语言挑选**。
> 2. **SDK 读出面**：`Player::trackLyrics(int index) const`（非虚只读成员，契约见 [`player-state-contract.md`](player-state-contract.md) §4.6），值与 `onPlaylistChanged` 发布点同批快照；`PlayerViewState::embeddedLyrics`（`app/playerport.h`）只承载当前曲这一个字段，`PlayerController` 在 `onTrackChanged` / `onPlaylistChanged` 刷新，本状态不携带来源标记。ABI 保持 2、`AppUiPorts` 四字段与 `PlayerCommandPort`（22）不动。
> 3. **P1 五格式的容器 / 键 / 回退**：① mp3——ID3v2.3 / 2.4 `USLT`（编码 0–3，Latin-1 直映 / UTF-16 带 BOM / UTF-16BE / UTF-8；不读 v2.2 `ULT`、`SYLT`）；② flac——`VORBIS_COMMENT` 块 `LYRICS`，无则回退 `UNSYNCEDLYRICS`（键 ASCII 大小写不敏感，流式有界读）；③ m4a——`moov/udta/meta/ilst` 的 `©lyr`（avformat 字典键 `lyrics`）；④ ape——APEv2 文本项 `Lyrics`（键大小写不敏感）；⑤ asf / wma——仅 avformat 主路径：先 `WM/Lyrics`，缺失 / 空白 / 被拒则取字典中键为 `lyrics` 或 `lyrics-` 前缀的条目（大小写不敏感，按字典序首条非空白）；ASF 手写回退 `init()` 不解析歌词（返回空串、不记拒绝日志）。**P2 及界外**：ogg / opus / wav / aiff / mkv 系（含共享 `MKVExtractor` 的 `.w64` / `.au` / `.nsp` / `.amr`）与网络源内嵌歌词 P1 不读、恒返回空串；P2 后续扩写只扩 `UI-LYR11` 的覆盖格式，**不新增判据条目**。
> 4. **归一与上限（SDK 共享件 `sdk/extractor/LyricsTag.{hpp,cpp}`，五格式共用）**：剥前导 UTF-8 BOM、剥尾部 NUL、剩余仍含 NUL ⇒ 编码拒绝；非法 UTF-8 按最大子部替换 `U+FFFD`；**不 trim**（仅 ASCII 空白串视为「空白」不算无标签）；三上限——原始候选 > 256 KiB、归一化 UTF-8 > 64 KiB、按 CRLF / LF / CR 计行数 > 2048，均判超限（等于上限保留）。无标签、成功、仅空白**静默**（无日志）；最终为空且曾拒 ⇒ 探测期每文件至多一条 `WARN`（`path=` / `reason=malformed|encoding|oversize` / `bytes=`，不打印正文）；最终非空则丢弃拒绝记录。被拒**不影响探测与入列**，`trackLyrics` 返回空串。
> 5. **`NoLyrics` 触发面扩为「两源皆无」**：有当前曲目，但 `.lrc` 定位 / 读取 / 解析落空且内嵌歌词为空串（无标签、空白、被拒、P2 / 网络源）；其余三态映射、当前行判定、`ElideRight`、悬停浮层、布局与锚点（39）一律不变。`MainWindow::updateLyrics` 以 `(trackId, embeddedLyrics)` 为重载键：任一变化即重载，`.lrc` 未变而内嵌变化（如重扫后同一路径换了内容）同样刷新；`trackId` 为空仍 `Empty` 并同帧清空位置。
> 6. **判据与不变项**：§9.7.2 `LYR` 区新增 `UI-LYR10`（自动，`sdk_unit_tests`）、`UI-LYR11`（半自动，`sdk_unit_tests`）、`UI-LYR12`（半自动，`sdk_app_ui_tests`），在册 **115 → 118**（自动 **102 → 103**、半自动 **10 → 12**、人工 3 不变）；**不新增锚点**（39）、**不新增 ctest 目标**（15）、不改 `TIMEOUT`、不新建 ADR。

> **注记（2026-12-20，执行票 [#660](https://github.com/wt159/SoundBridge/issues/660)，内嵌文本歌词 P2）**：上条注记第 3 点的「P2 及界外」按执行票 #660 定向落地；P1 五格式的键表、回退与其余口径一字不动。P2 新增读出：① **ogg（Vorbis）**——音频流第 2 个 packet（按 Ogg lacing 跨页续接重组，`headerType & 0x01` 标 continued）的 VorbisComment，`\x03vorbis` 后 7 字节起先 `LYRICS` 再回退 `UNSYNCEDLYRICS`，与 FLAC 共用同一份 `KEY=value` 解析（键 ASCII 大小写不敏感、流式有界读，不复制第二份解析）；② **mkv / mka**——Matroska `Tags` 的 `SimpleTag`：同时查 `AVFormatContext.metadata` 与音频流 `AVStream.metadata`，先 `LYRICS` 后回退 `UNSYNCEDLYRICS`（整键大小写不敏感的精确匹配），忽略 `LYRICS-<lang>` / `lyrics-<lang>` 语言后缀键及其它自定义键；③ **opus**——OpusTags 落在音频流 `AVStream.metadata` 的 `LYRICS`，回退 `UNSYNCEDLYRICS`；④ **aiff / aif**——`ID3 ` chunk 有界读入内存交既有 `ID3` 解析 `USLT`（与 mp3 同一份选帧与归一；不新增 `SYLT` / `SLT` / 压缩帧支持；沿用既有 chunk 循环与奇偶 padding 行为）；⑤ **wav**——`id3 ` / `ID3 ` chunk（允许出现在 `data` 之后；`WAVExtractor::init` 在 `data` 之后继续只读扫描 chunk 定位 tag，按 RIFF 奇偶 padding 前移，不改 PCM 数据边界、解码路径与既有 WAV 行为；无 ID3 chunk 时与原行为逐字等价）交同一份 `ID3` / `USLT` 解析。同名重复键取第一条非空白、空白视作未命中继续回退；仅 Opus 例外说明——它经 vendored avformat 字典读出，同名键已由 FFmpeg 先以 `;` 合并进 `AVStream.metadata`。**仍恒返回空串**：共享 `MKVExtractor` 的 `.w64` / `.au` / `.nsp` / `.amr`（非 Matroska / 非 Ogg-Opus 容器不读标签）、网络源内嵌歌词、时间轴同步歌词。畸形 / 被拒 / 越界只丢歌词（最终为空且曾拒时每文件至多一条同口径 `WARN`），不影响探测与入列。`UI-LYR11` 的覆盖格式在 P1 五格式之外新增 ogg / mkv / mka / opus / aiff / aif / wav 与 `.w64` / `.au` / `.nsp` / `.amr` 空串对照，**不新增判据条目、不改计数**（在册仍 **118**，分级见 §9.7.2）。

### 8.13 空列表的状态标识（2026-12-12，地图 [#498](https://github.com/wt159/SoundBridge/issues/498)）

**能力边界**：列表零行时，主界面**可以**用一条英文短句说明「空在哪一层配置」；**不显示**操作引导、按钮、链接、快捷键与下一步建议（§10 第 9 条不解除，边界与理由见 §7 更正十）。

#### 数据来源与三态判定

判定输入只有两项，**都取配置层**：`mMusicDirectory`（只在启动三级解析与换根时写入）与扫描时快照 `mRootState`（`scanLibraryRoot()` 内部已算过 `QDir(root).exists()`，落成成员即可）。**渲染帧禁止 I/O**（§2.4 注记的帧预算口径）。

| 档 | 判定 | 呈现 |
|---|---|---|
| 档 1 未配置曲库根 | `mMusicDirectory.isEmpty()` | `NO LIBRARY FOLDER` |
| 档 2 配置的目录不可用 | 根非空，且快照为「目录不存在」 | `LIBRARY FOLDER MISSING` |
| 数据态 | 其余（扫描中间态 / 目录内无可播放音频 / 运行期删空） | **不显示**（`setVisible(false)` + 空串） |

- **两档互斥**，任一时刻至多一条文案；判定轴选**时序上无歧义的量**（配置态），不选会被异步刷新的量（数据态）。
- `scanSongs()` 在构造期同步发起 ⇒ 快照必然早于首帧，不存在「档 2 判不出」的窗口。
- 快照只在每次 `scanLibraryRoot()` 刷新：目录被外部删除后须重扫才落到档 2。这与 §8.10 的「换根 / 重扫」语义一致，**不新增刷新点**。

**注（2026-12-12，执行票 [#504](https://github.com/wt159/SoundBridge/issues/504)，实现期补记）**：上表三档的**前提是「列表零行」**——即本节首句的能力边界。列表非空时一律隐藏，**不看档位**。理由是档 1 完全可能与满列表共存：`Open files`（§8.10）与拖入都不写 `mMusicDirectory`，用户可以是「没配曲库根但有 20 首」；此时叠文案会盖在行上。因此实现里档位判定写作 `count() == 0 && (…配置层…)`，重算点挂在列表帧（条数只在该帧变化），位置帧零写入。此前提为原文既有边界的显式化，不改上表任何一格的判定与呈现。

#### 呈现

- **载体**：`mListWidget->viewport()` 上的居中叠层 `QLabel`，锚点 `mEmptyHint`（§1.3）。父取 `viewport()` 而非列表自身——取列表会盖住滚动条。
- **几何**：视口上的**零边距布局 + `Qt::AlignCenter`**，不写 `setGeometry`（手工几何不随 `resizeEvent` 重算）。不占垂直空间、不改行高与行宽。
- **字号**：与 `IDLE` / `NO LYRICS` 同档（状态标识档），**只在代码里声明一处**（`setFont(mNowPlayingSubtitle->font())`）；`style.qss` 只写颜色、**禁写 `font-size`**（§7 更正九 / [#474](https://github.com/wt159/SoundBridge/issues/474)）。
- **鼠标**：`WA_TransparentForMouseEvents` ⇒ 不接管点击、不拦截拖放（拖放本由主窗口接：`findDnDTarget` 沿 `parentWidget()` 上溯到 `acceptDrops()`）。
- **可见性**：`QLabel` 构造后默认隐藏，须显式 `show()`；隐藏一律用 `setVisible(false)`（不是只清空文本）。`setText` / `setVisible` **只在档位变化时**写，不在位置帧重复写。
- **宽度**：视口宽 **308 px**（960×540 与 1200×720 同宽），两句在本套件环境实测 156 / 198 px ⇒ **不触发省略**。将来若超出，复用 `listrow::elidedName` 单点，不新增第二处省略口径。

#### 与扫描中间态的关系

档 2 由**快照**决定，与扫描进度无关；扫描期间列表可能先空后满，但档位不变 ⇒ **不新增「扫描中」状态**，§8.10 的「不做进度指示、允许可见空帧」零改动。数据态沉默同时覆盖「清空后重扫」的空帧（§2.5 注 / §8.10）。

#### 不做

1. 不显示操作引导、按钮、链接、快捷键（§10 第 9 条不解除；入口 `Add music` 已是常驻可见的文字按钮，§8.10）。
2. 不做首次使用引导，不做「第 N 次进入」的衰减或抑制——状态标识没有次数语义。
3. 不为「根存在但目录里没有可播放音频」加提示：该档**没有**「扫描完成」这一可观测事实（`onFilesIgnored` 只在有文件被剔除时触发，零文件永不触发）。已登记为雾区，重开条件见 [#499](https://github.com/wt159/SoundBridge/issues/499)。
4. 不新增 `AppUiPorts` 注入缝、不新增 SDK 读取面、不新增 ctest 目标、不新建 ADR。

**注（2026-12-12，收口后审计，[#507](https://github.com/wt159/SoundBridge/issues/507)）**：上面「不做」第 3 条有两处补强，**该条原文一字不动**。① 其中的 `onFilesIgnored` 是**简写、不是符号**——`app/` 与 `sdk/` 都没有这个名字；实际机制是扫描汇总的拒绝计数经 `onMusicPlayListError` 上报，由 `MainWindow::showPinnedNotice()` 写入 `mFilesIgnoredActive` / `mFilesIgnoredText`（§5.2 常驻覆盖）。② 「没有『扫描完成』这一可观测事实」的**源码依据**：`PlayerCallbacks` 六个口子里没有扫描完成通知（`sdk/include/soundbridge/player.h:37-48`）；扫描**提交即返回**、遍历在扫描线程（`sdk/MusicPlayList.cpp:365-382`）；终态汇总在 `rejects.empty()` 处直接返回（`847-849`），`_updateList` 又被 `size() > 0` 挡住（`1330-1332`）⇒ **零文件目录走完全程不发任何回调**。因此这一档不是「没有去观测」，而是**在 app 层不可判**；关闭它只有两条路，都不在本节射程内：SDK 新增完成通知（契约变更），或改用墙钟抑制窗（后者已由 [#427](https://github.com/wt159/SoundBridge/issues/427) 判死）。重开条件仍以 [#499](https://github.com/wt159/SoundBridge/issues/499) 的记载为准。

**注（2026-12-12，地图 [#509](https://github.com/wt159/SoundBridge/issues/509) / 裁决 [#511](https://github.com/wt159/SoundBridge/issues/511)，研究 [#510](https://github.com/wt159/SoundBridge/issues/510)）**：上条 ② 的依据**升级**，本节三档与「不做」四条一字未动。

1. **理由由「不可判」升级为「契约层明文禁止」**。上条 ② 的「在 app 层不可判」是**推论**；[`player-state-contract.md`](player-state-contract.md) §4.1 的「空列表的可观测性」段（`player-state-contract.md:166`）写得更硬：`updateList()` 的空列表守卫**不放开**，并把既有用例 `updateList with empty playlist does not call callback`（`sdk/test/unit/test_playlist.cpp:515`）列为既有契约；`sdk/MusicPlayList.h:408` 的注释同义（「扫描路径仍走 `_updateList()` 的空列表守卫」）。⇒ **「零结果」在 app 层不可判是成文的选择，不是实现的欠缺**；要把它变成可观察事实，必须先改该段与那条命名用例，本图未获此授权（[#511](https://github.com/wt159/SoundBridge/issues/511) 据此裁为关门）。
2. **上条 ② 的沉默范围比字面窄**（原文保留，边界以本点为准）。门禁 `if (m_musicListProperties.size() > 0)`（`sdk/MusicPlayList.cpp:1330`）判的是「**列表非空**」，不是「本次扫描产出非空」。故「零文件目录走完全程不发任何回调」只在**扫描结束时列表为空**成立；列表非空时，零结果扫描**已发 1 帧** `onPlaylistChanged`（载荷 = 当前列表，探针实测 1 帧），但该帧与其它触发 `PL` 的原因同形、不携带「扫描结束」信息 ⇒ **仍不构成判据**，缺口只是从「零回调」收窄为「有帧但不可判别」。发布点仍只有两处：无门禁的 `publishPlaylist()`（`sdk/MusicPlayList.cpp:743-746`）与有门禁的 `_updateList()`（`1328-1333`）；取消与失效请求在 `maybeFinishScan`（`1147-1169`）内提前返回，故也不存在「所有扫描必经的一行」。
3. **另外三条候选路径同样出局**（逐项取证见研究快照 §3–§5）：(a) 新增回调 = `PlayerCallbacks` 加纯虚 ⇒ vtable 槽位变化，**3 个实现者 / 5 个 TU / 8 个编译点 / 4 处文档 / ABI 2 → 3 / 1 份 ADR**，收益仅一句文案，不满足「单点 + 零外溢」；(b) 只加非虚查询 = **无事件可依**（查询有了也无人问，`Player` 的 11 个非虚 `const` 成员无一表达扫描状态）；(d) 应用侧目录探测 = **真值缺陷**（SDK 递归遍历 `sdk/extractor/FileSearch.cpp:23`，UI 线程只做单层 `stat` ⇒ 「只含子目录」会被判成空，文案成假陈述）。
4. **重开条件（量化，三条，任一命中即重开）**：① 真机反馈「选了文件夹、界面还是空、不知道为什么」≥ **2** 次独立报告（截至本日 **0**）；② 任何其它需求要给 `PlayerCallbacks` 加成员——边际成本趋零，可搭车；③ SDK 因其它原因引入扫描生命周期事件。三条之外不重开。上条末句「重开条件仍以 [#499](https://github.com/wt159/SoundBridge/issues/499) 的记载为准」由本点收窄。
5. **零增**：不新增档位、逐字文案、判据、锚点与注入缝；数据态沉默保持，§1.4 / §8.10 / §10 零改动；判据在册仍 **103**（自动 90 / 半自动 10 / 人工 3），锚点 **35**。

**注（2026-12-12，收口后审计，[#515](https://github.com/wt159/SoundBridge/issues/515)）**：上条 [#509](https://github.com/wt159/SoundBridge/issues/509) 注记与「不做」四条**原文一字不动**，本注只补三处指针与措辞边界。

1. **「不做」第 3 条末句的重开指针**（「重开条件见 [#499](https://github.com/wt159/SoundBridge/issues/499)」）指向一张已关闭的裁决票，其正文不列重开条目；**现行条件以上条注记第 4 点的三条为准**，[#499](https://github.com/wt159/SoundBridge/issues/499) 的记载视为其前身。上条只收窄了 #507 注的末句，未覆盖此处，本条补齐。
2. **`app/mainwindow.cpp` 的定档注释**同步更正为「零结果扫描**只在列表为空时**才零回调」（注释级，上条第 2 点）：列表非空时会发 1 帧且与其它触发同形，不可判别。
3. **归档快照的 (c) 行**已在 [`docs/research/scan-terminal-facts.md`](../docs/research/scan-terminal-facts.md) 的 §11 追加**事后更正块**（`§1–§10` 原文不改）：快照把「放开 `_updateList` 门禁」记为「判死 = 否 / 成本最低」，与 [#511](https://github.com/wt159/SoundBridge/issues/511) 的裁决相反，照它评估会低估外溢。

契约文档 §4.1 同一个括注行号（`MusicPlayList.cpp:564-569` → 实为 `_updateList():1328-1333`）已在 [`player-state-contract.md`](player-state-contract.md) 就地追加更正注记，承诺原文不动。

#### 判据

`UI-L12`（三态呈现，半自动，§9.7.2）；可发现性的守卫挂在 `UI-LIB1` 的追加半边（空列表帧下 `btn_add` 可见 / 可用 / 文本逐字）。人工冒烟见 §9.3 步骤 31。

**注（2026-12-12，执行票 [#504](https://github.com/wt159/SoundBridge/issues/504)）**：`UI-L12` 的判别式除 §9.7.2 已列的三档现场与三条关系式外，另含一条**反面断言**——同一窗口注入一行播放列表后，空态文案必须隐藏（即上面「档位以列表零行为前提」这条的守卫）。它不新增判据条目，计数不变（在册仍 **103**），判别式全文以 §9.7.2 该行为准、本条只补它的边界。

**注（2026-12-13，地图 [#535](https://github.com/wt159/SoundBridge/issues/535) / 裁决 [#540](https://github.com/wt159/SoundBridge/issues/540) / [#542](https://github.com/wt159/SoundBridge/issues/542)）**：本节三档的判定、呈现与「不做」四条**一字不动**。本图只在同一载体 `mEmptyHint` 上加**第四档** `NO MATCHES`（全量非空且过滤命中集为空），判定与三行真值表登记在 §8.15：

- 它属**用户显式动作产生的视图态**，不是配置态，因此**不并入本节的三档判定轴**（本节的「判定输入只有两项，都取配置层」不变）。
- 优先级仍由数据态天然决定，**不新增优先级规则**：曲库为空 ⇒ 配置档；曲库非空但命中 0 行 ⇒ `NO MATCHES`；错误呈现（§5）压过两者。
- 载体、几何、字号、鼠标穿透、宽度五条**逐条沿用本节**（`mListWidget->viewport()` 上的居中叠层 `QLabel`）；零新增锚点。

### 8.14 播放列表重排（MOVE UP / MOVE DOWN）（2026-12-13，地图 [#535](https://github.com/wt159/SoundBridge/issues/535) / 裁决 [#541](https://github.com/wt159/SoundBridge/issues/541)）

**能力边界**：只暴露「上移一行」「下移一行」两条命令，改的是 `Player` 持有的列表顺序。**不提供**列表内拖放重排、键盘手势、菜单项、多选与批量移动（各自理由见本节末）。

**入口**

| 能力 | 入口 | 作用视图 |
|---|---|---|
| 上移一行 | 面板底部操作条 `btn_moveUp`（文本 `MOVE UP`） | 仅面板 |
| 下移一行 | 面板底部操作条 `btn_moveDown`（文本 `MOVE DOWN`） | 仅面板 |

- **主列表不设入口（刻意）**。面板 `mPanelList` 的 row **恒等于全局下标**（面板不参与过滤，§8.15）。主列表在过滤态 row ≠ global，重排若从主列表进入，`(from, to)` 必须先过 `rowToGlobal`，于是「相邻」立刻二义——是命中集里的邻居，还是全量序里的邻居？两个答案都能自圆其说，且都要求重排对象与视觉邻居脱钩。面板把这个二义整条消掉。
- **操作对象 = 面板 `currentRow`**，与 `Delete` 是**同一个量**（§8.9 / [#468](https://github.com/wt159/SoundBridge/issues/468)）。不另立「光标下标」，也不以播放行为对象（两者可以不同）。
- **不用 `QShortcut` / `QAction`**：`PlaylistPopup::keyPressEvent` 的方向键语义已定死为「定位 `Delete` 目标」（[#468](https://github.com/wt159/SoundBridge/issues/468)），加修饰键等于在同一组键上长出第二个只在本控件成立的含义。
- **按钮行**：一行 `QHBoxLayout`，`btn_moveUp` / `btn_moveDown` 在左、`btn_clear` 靠右（§8.9 注）。
- **不给条目行加任何控件或装饰**；移动完成后**不做**「刚移动」的装饰（无动画、无拖影、无第三标记，§8.6 / [#478](https://github.com/wt159/SoundBridge/issues/478) 的装饰白名单不变）。

**命令**：`Player::moveTrack(int from, int to)`，`to` = 移动完成后的**最终下标**（0 基，以「移除该条之后」的序列解释）：`[A,B,C]` 上 `moveTrack(0, 2)` ⇒ `[B,C,A]`、`moveTrack(2, 0)` ⇒ `[C,A,B]`。契约全集（入队语义、静默丢弃清单、回调序、播放不中断）见 [`player-state-contract.md`](player-state-contract.md) §4.5。

**边界行为**

| 场景 | 行为 |
|---|---|
| 首行 | `MOVE UP` **禁用**（不环绕） |
| 末行 | `MOVE DOWN` **禁用**（不环绕） |
| `trackCount() < 2` | 两条均**禁用** |
| `currentRow < 0` | 两条均**禁用** |
| 空列表 | **不可达**：`trackCount()==0` ⇒ 面板必须关闭（§8.9 空列表不变量） |
| 过滤态 | **无此场景**：面板不参与过滤（§8.15），面板 row 永远是全局下标 |

- **不做环绕**的理由不是手感：环绕把「一格移动」变成「跨整个列表的跳变」，千曲列表上一次单击改 999 个位置，而 `moveTrack` 无撤销。
- 禁用按钮 `click()` ⇒ **零命令**（不得靠「命令被 SDK 丢弃」兜底）。

**选中落点**

- 面板**不关闭**、可连点（与 §8.9 单条删除同型）；重建沿用 §3.4 的 `setUpdatesEnabled(false)` 包裹，无中间空帧。
- 重建后 `currentRow = to` 并 `EnsureVisible`——这是连点的前提：不复位的话，第二次点的是「原来那一行的邻居」。
- **落点通道**：`PlaylistPopup::setTracks(..., preferredRow)` 的既有 `preferredRow` 参数（`-1` = 跟播放行，`popuppanel.h` / `popuppanel.cpp` 的语义已是「放到 `min(p, n-1)` 并 `EnsureVisible`」），面板侧落点代码**无需改动**。
- **新增面板专用 pending，禁复用 `mPendingSelectCount`**：后者是删除的守卫（本帧条数 == 恰好少一条）。**重排条数不变**，这个守卫恒真，会把任何一次同条数的列表帧（重扫、换根后的部分扫描帧）都当成落点帧。新 pending **只喂面板那一支**，主列表 `setCurrentRow(pendingRow)` 仍只服务删除。
- **消费一次、不设条数守卫**：`moveTrack` 无失败分支（无文件系统访问 ⇒ 不发 `onError`），UI 侧边界已由禁用按钮挡住，因此「命令被丢弃 ⇒ 不该落点」这个删除专有的场景在重排上不存在。**接受代价**：若重排期间恰有扫描帧插入，光标会落到 `to`（一个位置，不是数据），随后被移动帧的重建覆盖。
- **不采用内容守卫**（「`to` 行名称 == 命令时 `from` 行名称」）：名称可重复（同路径可入列两次，`TrackInfo::id` 不唯一），守卫会假过，而两套守卫形态正是「同一件事两份实现」的种子。
- **主列表不参与落点**：重排不从主列表发起，主列表光标不得跟着跳。当前曲目下标若因重排而变，由 SDK 的 `onTrackChanged`（真变必补发，ADR [0018](../docs/adr/0018-playlist-edit-contract.md) R2）驱动 §3.4 既有路径居中。

**按钮可用态**

- 单一函数 `updateMoveButtons()` 重算，**三个调用点**：`currentRowChanged`、`setTracks` 末尾、`setConfirmVisible`。
- 只挂 `currentRowChanged` 不够：条数 5 → 1 而 row 仍是 0 时信号不发，`MOVE DOWN` 会留着上一次的启用态。
- 判定式只有一条：`up = row > 0`、`down = row >= 0 && row < count - 1`。**不为「播放行」加任何条件**。

**确认态**

- 确认态（`Clear all <n> tracks?`）下**隐藏整行**（不止 `btn_clear`）：否则 `<n>` 过期后还能点移动。`mPanelConfirm` 在同一位置顶替整行，`CANCEL` / 面板关闭恢复整行（§8.9 注）。

**为什么否决另外三个入口**

1. **列表内拖放重排**：`QListWidget` 走 `InternalMove` 时是**视图自己改 item 顺序**（`rowsMoved` 先于任何命令发生），那一瞬行号与 playlist 下标已经分叉——等于把双序从后门放回来，而且是一条不经过命令口、不经过 `onPlaylistChanged` 的序。且现有拖入准入谓词 `hasOnlyDroppableUrls` 对内部 MIME 必然 `ignore()`；offscreen 下 `QTest::mouseMove` 不产生 `QDrag`，判据只能退化成「测 `dragDropMode` 有没有设」，属 §9.7.4 禁止的伪判据。
2. **`Ctrl+↑/↓`**：撞 [#468](https://github.com/wt159/SoundBridge/issues/468) 已闭合的方向键语义，且 §10「键盘快捷键」整条界外。
3. **面板 / 菜单项**：`btn_menu` 的作用是打开面板，它没有菜单，`mPlaylistPopup` 里也没有菜单容器。加「上移 / 下移」等于先造一个菜单，比按钮多一层浮层、多一套锚点。

**多选：不进本图**。`currentRow` 是单值（Qt 侧）且 `selectionMode` 为 `SingleSelection`；§3.3「点行即播」让「选中」与「播放行」同源，第二集合立刻要回答「点第二行时播放谁」；#540 刚把 `rowToGlobal` / `globalToRow` 收敛成一对一映射，多选会让它变一对多；批量重排的契约形态已在 [#538](https://github.com/wt159/SoundBridge/issues/538) 被否（相对序 / 重叠 / 去重三条歧义）。**另开图**。

**判据**：`UI-D9`–`UI-D11`，判别式见 §9.7.2。

### 8.15 列表过滤 / 搜索（2026-12-13，地图 [#535](https://github.com/wt159/SoundBridge/issues/535) / 裁决 [#542](https://github.com/wt159/SoundBridge/issues/542) / [#540](https://github.com/wt159/SoundBridge/issues/540)）

**能力边界**：只过滤**主列表**；面板不参与过滤（刻意单向不同构，§8.6 注）。过滤不改 SDK 顺序、不改条目内容、不匹配目录与元数据、不改变行内布局（§3.7）。

**载体与几何**

- `mSearchEdit`（`QLineEdit`）在**左栏 `mNowPlayingTitle` 与 `mListWidget` 之间**，**恒可见、恒可用**（空列表下输入零命中、零写入；隐藏会让「为什么搜索框不见了」变成第二个需要解释的状态）。
- 与排序按钮**同一行**：`btn_sort` 在右端，`mSearchEdit` 吃剩余宽度（§8.16）。⇒ 垂直增量只有「一行输入框」。
- **几何门槛只有一条可判的**：960×540 下 `UI-V2` 仍**无重叠、无裁切**，且 `mListWidget` 高度 **≥ 150**（`kListMinHeight`，其来历就是「按最小窗口反算」）。**不锁像素高度**（§7 更正七）。不足时**只允许压 `vSpacer0` / `vSpacer1`（10 / 30，最低到 0）**；**不得**压低 `kListMinHeight`、**不得**改成「滚动时才显示搜索框」、**不得**把搜索框移进滚动区。压到 0 仍不足 ⇒ **回本图重裁**，不在执行票里改 §7。
- 构造顺序沿用 §7 更正九第 6 条：**先 `setObjectName`、再进布局**（否则 `QLineEdit#mSearchEdit` 的 ID 选择器在首次 polish 前匹配失败并被缓存）。qss 若给字号，则**不得**再 `setFont`（[#474](https://github.com/wt159/SoundBridge/issues/474)）。
- **不带清除按钮**：`setClearButtonEnabled(true)` 会引入一个未登记的内部子控件（`qt_clear_button`），`UI-A1` 的锚点集合比对与 qss 各多一条路径，offscreen 下对它的点击判据也不稳。清除 = 删空文本（标准编辑手势）或 `Esc`。

**接线与查询生命周期**

| 事件 | 行为 |
|---|---|
| 每键入一个字符（`textChanged`） | 立即重投影，**不防抖** |
| `Esc`（`mSearchEdit` 持焦点） | **清空查询**并恢复全量（`QLineEdit` 不处理 Esc，事件自然上抛到 `MainWindow::keyPressEvent`，与 §8.9 的 `Delete` 同一管道；**不注册 `QShortcut`**） |
| 删空文本 | 等同清空查询（同一个入口，不另立「清除」命令） |
| 回车 | **无动作**（过滤已即时生效，不引入「应用」这第二个触发路径） |
| 列表重建（扫描帧 / 排序帧 / 重排帧 / 删除帧） | 查询**保持**，重建后按 `text()` 重新投影（§3.4 注） |
| 关闭窗口重开 | 查询**不持久化**（不写 `QSettings`） |

- **必须接 `textChanged`，不得接 `textEdited`**：`setText` 只发 `textChanged`，而 `Esc` 清空与判据驱动都走 `setText`；接 `textEdited` 会让「程序化写入」与「用户输入」分叉成两条投影路径。
- **不防抖**：千条全量重建实测 **2.44 ms / 固定 1 帧**（[#536](https://github.com/wt159/SoundBridge/issues/536)），远低于键间隔。防抖只会多出一个中间态，并在判据上表现为「按键后要看时钟」。
- **单一重建入口 `applyFilter()`**：读 `text()` + `viewState.playlist`，产出命中集后走 §3.4 的既有全量重建（`clear()` + 逐项 `addItem`）。键入、清空、重建后重投、`onPlaylistChanged` 到达时的重投**全走它**——因此过滤期间到达的列表帧自动落在同一路径上，不需要额外合并逻辑。
- **不缓存查询**：投影时读 `text()`，不另存 `mActiveQuery`（两份真源就是 [#474](https://github.com/wt159/SoundBridge/issues/474) 那类漂移的入口）。
- **不新增注入缝**：`QLineEdit` 非模态，判据可 `findChild` + `setText` / `keyClicks` 直接驱动（与 §8.11「不新增注入缝」同理）。

**行号映射：五处必须改用**

| 路径 | 过滤态处置 |
|---|---|
| 点击行（§3.3） | `rowToGlobal(row)` → `setCurrentTrack(global)` |
| 删除单条（§8.9） | 映射后删除；删除后重算命中集并重建 |
| `kRolePlaying` 写入（§3.2 / [#478](https://github.com/wt159/SoundBridge/issues/478)） | `globalToRow(currentTrackIndex)`；**返回 -1 时整列不写** |
| `currentRow` 的恢复 | 只经 `globalToRow` 计算，不得拿 row 当 index |
| 面板 `mPanelList` | **不参与过滤**；面板 row 仍等于全局下标 |

**空结果呈现（三行真值表）**

| 全量列表 | 命中集 | `mEmptyHint` |
|---|---|---|
| 空（无根 / 根缺失） | 空 | 配置档（`NO LIBRARY FOLDER` / `LIBRARY FOLDER MISSING`）——**不是** `NO MATCHES` |
| 非空 | 空 | **`NO MATCHES`** |
| 非空 | 非空 | 隐藏 |

- 判定输入 = 「查询非空 ∧ 命中数 == 0」；载体仍是 §8.13 的 `mEmptyHint`（**零新增锚点**）。
- 全量为空时写 `NO MATCHES` 是**假陈述**（没有可匹配的对象），与 [#499](https://github.com/wt159/SoundBridge/issues/499)「空态只陈述配置事实」同一条纪律。错误呈现（§5）压过两者。
- 文案之外**不新增**任何元素：不显示命中计数、不加「清除搜索」按钮、不加提示图标。

**清空查询后的恢复**：重建全量 ⇒ 按 §3.4 注「任何重建后按 `currentTrackIndex` 恢复选中并居中」执行；**不恢复过滤前的滚动偏移**。

**为什么不是浮层（否决记录）**：`Qt::Popup` 带鼠标 grab——**点浮层外部只关闭浮层，事件被吞掉、不会送达下面的控件**。过滤是即时生效的，于是「输入查询 → 点结果行」这个主交互变成两次点击，第一次永远打空。两条补丁都更糟：保留查询 ⇒ 列表静默显示子集而搜索框不在屏幕上；清空查询 ⇒ 列表在光标下换了一批行，第二次点到的已不是看到的那一条。要救只能把结果列表也搬进浮层，那是第二个列表视图。「列表区域内浮层搜索条」等于在 viewport 里手写几何（[#501](https://github.com/wt159/SoundBridge/issues/501) 已裁）；「复用 URL 浮层」是改生命周期相反的控件（§8.11 的浮层是一次性命令面，三种终态都关闭、不保留输入）。

**判据**：`UI-L13`–`UI-L17`，判别式见 §9.7.2。

### 8.16 列表排序（SORT / SORT ASC / SORT DESC）（2026-12-13，地图 [#535](https://github.com/wt159/SoundBridge/issues/535) / 裁决 [#539](https://github.com/wt159/SoundBridge/issues/539)）

**能力边界**：只按 `name` 升 / 降序**整序一次**。不提供复合键、多级排序、按目录 / 时长 / 艺术家排序，也不自动重放。

**入口与呈现**

- `btn_sort` 在**搜索行右端**（与 `mSearchEdit` 同一行），一个按钮**同时承担入口与唯一指示**；零垂直增量 ⇒ `UI-V2` / 列表 ≥ 150 不受影响，**主窗口按钮行不动**（§8.10 的按钮行宽度已到 96 px 量级，第 9 个传输按钮会触发裁切）。
- **三态文案**（§1.4）：

  | 状态 | 文本 | 点击后 |
  |---|---|---|
  | 本会话未排过序 | `SORT` | 升序 |
  | 已按名称升序 | `SORT ASC` | 降序 |
  | 已按名称降序 | `SORT DESC` | 升序 |

- **没有第四态**（回不到 `SORT`）：扫描序已不可恢复（§3.8.5），把按钮改回 `SORT` 会是假陈述。
- **不用箭头字形**（`↑` / `↓`）、**不设 tooltip**（文字按钮已自述；`Add music` 有 tooltip 是因为它是图标按钮）、**不给列表行加任何排序指示**（角标、序号、分组标题）：当前顺序由按钮文本表达，这是唯一指示载体。
- **禁用态**：`trackCount() < 2` ⇒ 禁用（单条列表排序是恒等排列，`setPlaylistOrder` 会静默丢弃；让用户点了没反应不如直接禁用）；空列表同。可用态在既有渲染帧里重算，**不新开重算点**。

**命令**：`Player::setPlaylistOrder(const std::vector<int> &order)`，入参必须是「现有下标的排列」（长度 == `trackCount()`、每下标恰出现一次），否则静默丢弃、零回调。契约见 [`player-state-contract.md`](player-state-contract.md) §4.5。

- **这不是「app 说啥是啥」**：入参被结构性收窄为排列——SDK 仍持有「有哪些曲目、曲目是什么」，只能改顺序，`TrackInfo` 一字不进。
- **排序计算留在 app**：`name` 的形态由 §3.1 定义在呈现层；`sortTracks(key, ascending)` 不下沉 SDK（比较规则不进契约）。
- **为什么需要这条命令（可算）**：只用 `moveTrack` 排 1000 条 = **999 条命令 / 999 帧**，每帧一次全量重建（2.44 ms）≈ **2.4 s 主线程**；当前曲目在移动路径上时每帧还补发 `onTrackChanged`，而该分支要先把 1000 行 `kRolePlaying` 全清一遍（[#536](https://github.com/wt159/SoundBridge/issues/536) 的实现事实）⇒ 再叠 1e6 次 item 写入。`clearPlaylist()` + `addTrack()` 重建会违反「播放不中断」。而「app 抑制重建、等最后帧落一次」需要一个与命令条数对齐的计数器，错一就永久停在陈旧界面。

**一次重建**：成功 ⇒ 恰一次 `onPlaylistChanged`（当前曲目下标因此变化 ⇒ 再补一次 `onTrackChanged`，`PL` 在前），app 侧一次全量重建；不出现逐条挪动的过程。

**已知代价（登记，不修）**

- **码点序 ⇒ 非自然序**：`Track 10` 排在 `Track 2` 之前。自然序需分段数字解析，且对 CJK 混排无统一答案，另开。
- **不自动重放 ⇒ 排序衰减**：扫描是逐条增量入列，自动重放会把每条入列变成一次全序命令 + 一次重建（O(n²)）。代价是排完再拖入 / 扫描，新条目挂在末尾。
- **不可撤销**：排序一旦下发，扫描序在会话内已不存在（留副本即双序）；重启是唯一撤销。
- **不持久化、不加说明文案**：整个列表连同顺序都是会话态，界面从未承诺持久化，不存在被违反的预期；「排序不会保存」属 §10 第 9 条的引导文案，**不解除**。

**与过滤的组合**：见 §3.8.6；本条不另立规则（排序作用于全序、过滤是投影，命中集自动按新序重投）。

**判据**：`UI-L18`–`UI-L20`（`UI-L20` 的 SDK 半边落在 `sdk_player_tests`），判别式见 §9.7.2。

**注（2026-12-14，缺陷票 [#548](https://github.com/wt159/SoundBridge/issues/548)）**：上面「没有第四态」的论证前提是「扫描序在会话内已不可恢复」——该前提只在**同一个列表实例的生命周期内**成立。换根 / 重扫（§8.10）与「删到空再入列」会造出一个**新列表实例**，它的顺序**就是**扫描序；此时写回 `SORT` 不是假陈述，**保持** `SORT ASC` / `SORT DESC` 才是。口径因此补一条，不改三态表：

- **列表空帧到达时 `mSortState` 复位为 `None`**，指示写回 `SORT`。复位点**不需要新钩子**——§8.10 的链是「清空 → 等空帧 → 再扫」，空帧是必经点；逐条删到空同样经过空帧。复位的语义是「列表空了 ⇒ 顺序主张作废」，与「会话内不留扫描序副本」不冲突（复位不重建任何顺序，只撤回一句关于顺序的陈述）。
- **三态循环本身不变**：复位后下一次点击回到**升序**（不是接着上一轮的降序）。
- **「没有第四态」的结论仍成立**：回不到 `SORT` 的是**同一次排序之后**的路径；复位不是第四态，它只在「列表被整体替换 / 已空」时发生，此时 `SORT` 才是真陈述。
- **可用态不变**：空帧同时把按钮禁用（`size() < 2`），两者在同一个既有渲染帧里重算，不新开重算点。

本条新增判据 `UI-L21`（§9.7.2）；上方「**判据**：`UI-L18`–`UI-L20`」为该时点口径。

## 9. 判据与验收

### 9.1 编号与两类判据

- 编号：`UI-<区>-<序号>`；区 = `S`（状态）/ `L`（列表）/ `T`（传输）/ `E`（错误）/ `P`（持久化）/ `V`（视觉）/ `H`（占位）。
- **新增区（2026-11-21，地图 [#235](https://github.com/wt159/SoundBridge/issues/235)）**：`F`（收藏）、`M`（播放列表面板）、`VOL`（音量）。`VOL` 是三字母区，编号写作 `UI-VOL1` 不带连字符，以免与视觉区的 `UI-V1` 混淆。`H` 区自本日起无在册判据（占位清单为空），编号保留不复用。
- **新增区（2026-11-22，地图 [#260](https://github.com/wt159/SoundBridge/issues/260)）**：`D`（删除 / 编辑），编号 `UI-D1` 起。不并入 `M` 区——该区判据多数作用于**主列表**，并入「播放列表面板」区会误导读者。
- **新增区（2026-11-30，地图 [#374](https://github.com/wt159/SoundBridge/issues/374)）**：`LIB`（曲库入口 / 文件接入），编号 `UI-LIB1` 起。三字母区，写法与 `VOL` 同约定（不带连字符），避免与列表区 `UI-L1` 混淆。`LIB` 区判据多数作用于**入口控件与命令口记录**，不并入 `L` 区（列表渲染）或 `M` 区（播放列表面板）。
- **新增区（2026-12-06，地图 [#427](https://github.com/wt159/SoundBridge/issues/427) / 执行票 [#438](https://github.com/wt159/SoundBridge/issues/438)）**：`LYR`（歌词显示），编号 `UI-LYR1` 起。三字母区，写法同 `VOL` / `LIB`。不并入 `V` 区——本区判据作用于**歌词内容与挂载**，只有 `UI-LYR7` 沾布局。
- **A 类**：可脚本核对（锚点、选择器、资源、常量、键名）；当前不新增自动化测试，核对方式是 `grep` + 人工读代码，证据贴票。
- **B 类**：手工冒烟；按步骤操作，截图/日志取证。

### 9.2 A 类核对清单

| 编号 | 核对对象 | 方法 |
|---|---|---|
| `UI-A1` | 锚点集合 | `grep -n 'setObjectName' app/mainwindow.cpp`，与 §1.3 表逐项比对 |
| `UI-A2` | qss 选择器 | `grep -n '#' app/style.qss`，每个 id 必须在 §1.3 表中；子控件双冒号 |
| `UI-A3` | qrc 资源 | `app/res.qrc` 每个 `<file>` 对应文件存在 |
| `UI-A4` | 模式循环顺序 | 读 `btn_playMode_clicked()` 的 switch，与 §4.4 一致 |
| `UI-A5` | 键名 | 读 `restoreWindowState()` / `persistWindowState()`，与 §6.1 一致 |
| `UI-A6` | 错误文案 | 读 `errorReason()`，十三个非 `Ok` 码的固定文案共 10 个不同串且与 §5.2 一致 |
| `UI-A7` | 收藏键 | 读 `mainwindow.cpp` 的收藏分支：键名 `library/favorites`；写入侧空 id 早退不写、读取侧丢弃空串；悬挂条目保留不做启动期 GC |
| `UI-A8` | 音量键与钳制 | 读 `restoreWindowState()` / `persistWindowState()`：`playback/volume` 钳制 `0..100` 且钳制后回写修正值，类型错误按默认 `100`；`playback/muted` 为布尔 |
| `UI-A9` | 面板可点性 | 读渲染路径：`btn_menu->setEnabled(!playlist.isEmpty())` |
| `UI-A10` | 浮层机制 | 读 `app/popuppanel.cpp`：`Qt::Popup`、Esc 分支、关闭后 `anchor->setFocus()` |
| `UI-A11` | 身份键派生 | `UnitTests -ts=MusicId`（7 例全绿）：空路径 / URL 原样 / 点段折叠（含越根）/ 重复分隔符 / 相对路径绝对化 / 混合分隔符与大小写折叠 / 盘符与 UNC 前缀 |
| `UI-A12` | 增益数学与音量钳制 | `UnitTests -ts=PcmGain`（6 例全绿，S16 半幅 / 零增益 / U8 绕中点 / S32 与 FLT32 逐格式 / 渐变端点 / 未识别格式直通）与 `-ts=MusicPlayerVolume`（2 例全绿，默认 100 与越界钳制 / 静音不改取值） |
| `UI-A13` | 浮层与对话框的禁区 | `grep -rn 'QMenu\|QDialog\|QFileDialog\|getOpenFileName\|QMessageBox' app/ --include=*.cpp --include=*.h`：`QMessageBox` 只允许出现在 `handlePlayerError` 的错误弹窗分支（§9.7.5 永久人工），其余五者**零命中**。同时把「`addTrack` 无 UI 入口」与「ADR 0015 未被绕过」变成可复核的静态判据 |
| `UI-A14` | 曲库根解析 | 读 `MainWindow` 的根解析：`AppUiPorts::musicDirectory` > `library/music_root` > 默认探测（`<exe>/music` 存在则用，否则 `<exe>/../../music`），三级顺序与 §8.10 一致；默认探测结果**不写键** |
| `UI-A15` | 命令口方法数 | 读 `app/playerport.h` / `app/playercontroller.h` / `app/tests/FakeCommandPort.hpp`：`PlayerCommandPort` 共 **20** 个方法，`addTrack(const std::string &)` 三处同名同签名；`playerport.h` 不再保留「`addTrack` 无 UI 入口」注释 |
| `UI-A16` | 显式失败与批量汇总的分档 | 读 `PlayerController::composeErrorSubtitle`：`trackIndex < 0` 时以 `path` 空/非空分档——非空走基础文案且不拼 ` - SKIPPED/STOPPED`、不拼 ` AT`，与 §5.2 注记一致 |
| `UI-A17` | 清空-扫描链 | 读 `MainWindow` 的换根/重扫分支：`clearPlaylist()` 后只在**列表空帧**到达时才发 `addMusicDirectory`；下发前列表已空则不发 `clearPlaylist` |
| `UI-A18` | 新增文案逐字 | 读 `mainwindow.cpp` 的四处文本：`Add music` / `Open files` / `Set library folder` / `Rescan library`，与 §1.4 逐字一致 |

**注（2026-11-30，地图 [#374](https://github.com/wt159/SoundBridge/issues/374)）**：`UI-A13` 行的「其余五者**零命中**」与「`addTrack` 无 UI 入口」两句**已被本图收窄**，行原文保留为 #260 时点口径。现行口径：

1. `QFileDialog` 的静态入口只允许 `getOpenFileNames` / `getExistingDirectory` 出现在 `btn_addFiles` / `btn_addDir` 的**生产分支**（选择器为空时）；其它 `QFileDialog` 用法零命中。
2. `QMenu` / `QDialog` 仍零命中——模态文件选择不属浮层范畴（ADR [0015](../docs/adr/0015-popup-base-and-list-mask-removal.md) 追加注记）。
3. `QMessageBox` 仍只允许出现在 `handlePlayerError` 的错误弹窗分支（§9.7.5 永久人工）。
4. 「ADR 0015 未被绕过」改述为「**浮层底座仍一律 `PopupPanel`**」。

**注（2026-12-02，地图 [#390](https://github.com/wt159/SoundBridge/issues/390)）**：`UI-A14` 行的「三级顺序」**仅在便携态成立**。安装态只有前两级（`AppUiPorts::musicDirectory` > `library/music_root`），第三级默认探测不存在，空根即终态；行的其余部分（默认探测结果**不写键**）两形态都成立。形态判定见 [`distribution-spec.md`](distribution-spec.md) §4。

**注（2026-12-13，地图 [#535](https://github.com/wt159/SoundBridge/issues/535) / 裁决 [#538](https://github.com/wt159/SoundBridge/issues/538) / [#539](https://github.com/wt159/SoundBridge/issues/539)）**：`UI-A15` 行的「`PlayerCommandPort` 共 **20** 个方法」是**时点值**，原文保留；本图登记目标值 **22**（新增 `moveTrack(int, int)` 与 `setPlaylistOrder(const std::vector<int> &)`，§4.5）。

- 落地前 `audit_invariants.py` 的端口读数为 20、`UI-A15` 标「未满足」——与 §1.3 末条「登记在先、实现随后」同型，属预期，**不得**据 20 反推「规格写错」。
- 该行其余要求不变：`addTrack(const std::string &)` 三处同名同签名；`AppUiPorts` 仍四字段；`SOUNDBRIDGE_ABI_VERSION` 仍 **2**（两条新命令都是 `Player` 的**非虚**成员，不改布局与 vtable）。
- `UI-A1` 行（锚点集合）的计数同步 **35 → 39**（§1.3 末四条），落地前同样必红。

### 9.3 B 类冒烟清单

前置：`music/` 下有可播放素材；准备一个坏文件（复制任意非音频文件并改成 `.mp3`）用于错误场景。

| 步骤 | 操作 | 期望 | 判据 |
|---|---|---|---|
| 1 | 清空 QSettings 后启动 | 1200×720 居中；列表加载；`IDLE` | `UI-P1`、`UI-L1` |
| 2 | 点播放 → 暂停 → 播放 | 三态与按钮勾选按 §2.1 | `UI-T1`、`UI-T2` |
| 3 | 点列表第 2 行 | 切歌并播放；两种标记正确 | `UI-L2` |
| 4 | 再点同一行 | 从头重播 | `UI-L3` |
| 5 | 拖动进度条到中点并松手 | 拖动中标签不动；松手后 seek | `UI-S6`、`UI-S7` |
| 6 | 连点下一首 3 次 | 曲目 +3，最终 `Playing` | `UI-T4` |
| 7 | 点模式按钮 5 次 | 提示文案按序循环 | `UI-T5` |
| 8 | 取消勾选 autoSkip（关闭），播坏文件 | 弹窗字段齐全，subtitle ` - STOPPED` | `UI-E2` |
| 9 | 勾选 autoSkip（开启），播坏文件 | 无弹窗，` - SKIPPED`，日志含 `trace=` | `UI-E1` |
| 10 | 关闭重开 | 窗口/模式/autoSkip 保持 | `UI-P2`、`UI-T6` |
| 11 | 缩到 960×540，再回到 1200×720 | 960×540 记录裁切现状（已知缺口 #228，不计入通过）；1200×720 无裁切 | `UI-V2`、`UI-P6` |
| 12 | 点三个占位控件 | 无反应、无弹窗 | `UI-H2` |
| 13 | 收藏当前曲目，切到别的曲目再切回 | 收藏态按曲目切换，图标随之变化 | `UI-F2`、`UI-F3` |
| 14 | 点音量按钮，拖滑杆到 0，再回到 60 | 先无声、后有声（每次改值后等 2 s 再判） | `UI-VOL3` |
| 15 | 静音后再取消静音 | 无声 → 有声；提示文案在 `Volume: muted` 与 `Volume: 60%` 之间切换 | `UI-VOL4` |
| 16 | 点播放列表按钮，点面板第 3 行 | 播放第 3 首，面板关闭，主列表选中同步 | `UI-M2`、`UI-M3` |
| 17 | 面板打开时按下一首 | 高亮跟随到新行并居中 | `UI-M4` |
| 18 | 5 首素材，主列表点第 3 行后按 `Delete` | 第 3 首被移除，列表变 4 条；播放不中断（删的是当前曲目时前进一首，`position` 继续前进）；`currentRow` 落在第 3 行（原第 4 首） | `UI-D1`、`UI-D8` |
| 19 | 打开面板按 `Delete` ×2 | 每次移除一行，面板保持打开；列表不空时 `btn_menu` 保持可用 | `UI-D3` |
| 20 | 点 `CLEAR` → `CANCEL` → 再点 `CLEAR` → 确认 | 第一次无变化；第二次清空后列表为空、出现 `IDLE`、`btn_menu` 变为禁用、**面板自动关闭** | `UI-D4`、`UI-D5`、`UI-D6`、`UI-D7` |
| 21 | 本机 SSD 上连续点下一首数次 | 全程不出现 `SWITCHING`（本地盘切换亚毫秒级，迟滞不闪烁）；文案直接 `NOW PLAYING`（#285 / #289） | `UI-S9`（SSD 快路径人工半边） |
| 22 | 点 `Add music` → `Open files`，选 1 个可播文件 + 1 个坏文件 | 对话框正常弹出/选择/关闭；列表 +1（坏文件不入列）；subtitle 为错误码基础文案，无 ` - SKIPPED`、无 ` AT`；autoSkip 关时弹 1 次错误窗 | `UI-LIB2`、`UI-LIB11` |
| 23 | 点 `Add music` → `Set library folder` 选另一目录 | 播放停止；列表经空帧后出现该目录内容；重启后自动扫该目录 | `UI-LIB5`、`UI-LIB10` |
| 24 | 在曲库目录外新增一个音频文件，再点 `Rescan library` | 列表清空后重新出现该目录内容，新文件在列 | `UI-LIB5` |
| 25 | 从资源管理器拖入 1 个文件 + 1 个目录；再拖入一个 `.txt` | 文件与目录内容先后出现（**先文件后目录**）；`.txt` 被剔除并显示 `1 FILES IGNORED - UNSUPPORTED FORMAT` | `UI-LIB7`、`UI-LIB8`、`UI-LIB9` |
| 26 | 点 `Add music` → `Open URL`，粘贴 `https://example.com/a.mp3` 后 `OPEN` | 浮层关闭；subtitle 为 `ONLY HTTP:// URLS ARE SUPPORTED`；列表不变 | `UI-LIB14` |
| 27 | 粘贴一个可播的 `http://` 直链后 `OPEN` | 列表 +1（行文本为 URL 尾段名）；可播放；LIVE 源时进度条不可拖、时长为 `00:00` | `UI-LIB13`（自动半边）+ 人工 |
| 28 | 给一首素材配同目录 `<基名>.lrc`（含 `[offset:]` 与一行多标签各一处），播放并观察右栏原封面位 | 歌词按时间推进、当前行加粗高亮并垂直居中、长句右端省略；切到无 `.lrc` 的曲目立刻变 `NO LYRICS`，再切回歌词重新出现；列表为空时歌词区空白 | `UI-LYR5`（自动半边）+ 人工 |
| 29 | 打开播放列表面板，按方向键把当前行移到非播放行，再对比两处列表 | 面板播放行与主列表播放行**同形**（左侧竖条 + 加粗 + 背景）；面板当前行与主列表选中行**同背景、无竖条、常规字重**；两处竖条宽度目视一致 | `UI-M2`（人工半边）、`UI-M7` |
| 30 | 载入 `music/` 全部素材，不悬停地看三首同曲变体（`小镇姑娘-陶喆.flac` / `.128.mp3` / `.96.amr`）与最长条目 `俱乐部音乐循环-Freesound.aiff` 的**行尾**；再把窗口缩到 960×540 重复一次，并打开播放列表面板看同一批行 | 每条行尾的格式段（最后一个 `.` 之后那段）**无需悬停即可辨**；三变体三行互不相同；最小窗口与面板里同样成立 | `UI-L8`（自动半边）+ 人工 |
| 31 | 清空 QSettings 后启动（安装态、无根）→ 记录列表区与底部按钮行；再把 `library/music_root` 指向一个**不存在**的目录 → 重启；最后指向一个有素材的目录 → 重启 | 三态依次为：列表区居中显示 `NO LIBRARY FOLDER` / 显示 `LIBRARY FOLDER MISSING` / **不显示任何文案**；三次都确认下方 `Add music` 可见可点、点开三项菜单可操作；文案不遮挡滚动条与行 | `UI-L12`（半自动半边）+ 人工 |
| 32 | 5 首素材，打开面板，连点 `MOVE DOWN` ×3；再把光标移到首行 / 末行 | 行在同一位置连续下移、面板不关闭、播放不中断；到末行后 `MOVE DOWN` 变禁用、首行 `MOVE UP` 禁用；确认态（点 `CLEAR`）下整行三个按钮**都不见**，`CANCEL` 后恢复 | `UI-D9`–`UI-D11` |
| 33 | 千曲列表上在搜索框逐字输入 4 个字符，再按 `Esc`；另输入一串必然无匹配的字符 | 每次击键即时收窄、无卡顿、无中间空帧；`Esc` 后回到全量且当前曲目重新居中；无匹配时列表区居中显示 `NO MATCHES`（**不是** `NO LIBRARY FOLDER`），清空后该文案消失 | `UI-L13`–`UI-L17` |
| 34 | 千曲列表点 `SORT`，再点一次，重启应用 | 一次重建内完成（**不出现逐条挪动**）、当前曲目保持播放、按钮变 `SORT ASC`；再点变 `SORT DESC` 且同键条目（`a.flac` / `A.flac`）相对序与升序一致；重启回到扫描序、按钮回到 `SORT` | `UI-L18`–`UI-L20` |

**注（2026-12-11，地图 [#487](https://github.com/wt159/SoundBridge/issues/487) / 裁决 [#489](https://github.com/wt159/SoundBridge/issues/489) / [#490](https://github.com/wt159/SoundBridge/issues/490)）**：步骤 30 为本图新增，判的是**行内格式段是否可见**，与步骤 29（两处同构的饰形）、步骤 28（歌词悬停）都不合并。分工写死：**`UI-L8` 算「将画出的串」，本步确认「屏幕上确实如此」**——不重复逐条断言，也不承担 `toolTip` 兜底验收（兜底由 §3.1 注第 6 条的既有通道负责，本步只判「不悬停时能否读到」）。**本步不新增人工判据条目**（人工仍 3 条）：它是 `UI-L8` 自动断言的人眼复核，性质是「自动判据的冒烟伴随项」，与 `UI-V3`（判据本身即目视）不同档，故不进 §9.7.5 的永久人工清单。「缩窗口」一项针对的是 §3.1 注第 5 条的锁宽承诺（主列表栏 min = max 310、面板 `popup()` 锁宽 300），行宽本不该随窗口变化，**若缩窗口后格式段消失，说明锁宽点被破坏**，按缺陷报而不是按布局调整报。

**注（2026-12-12，地图 [#498](https://github.com/wt159/SoundBridge/issues/498) / 裁决 [#501](https://github.com/wt159/SoundBridge/issues/501)、[#502](https://github.com/wt159/SoundBridge/issues/502)）**：步骤 31 为本图新增，判的是**空态文案与入口的同屏共存**，与步骤 1（有素材的常态首屏）、步骤 30（行内格式）都不合并。**本步不新增人工判据条目**（人工仍 3 条）：它是 `UI-L12` 自动断言的**人眼复核**，性质同步骤 30，不进 §9.7.5 永久人工清单。三档现场的操作要点：档 1 与档 2 都不需要真实素材，档 3 用 `music/` 指根即可；若档 3 仍显示文案，说明判定轴被改成了数据态（违反 §8.13 的「数据态一律沉默」），按缺陷报。

**注（2026-12-11，执行票 [#495](https://github.com/wt159/SoundBridge/issues/495)：步骤 30 的样本更正）**：上列步骤 30 的「三首同曲变体（`小镇姑娘-陶喆.flac` / `.128.mp3` / `.96.amr`）」**作废**，按本条执行——`.amr` 不在 `ExtractorFactory` 的注册表内（实测：`music/` 的 21 个文件里 `.amr` / `.au` / `.nsp` / `.w64` / `.wsig` 五个扩展名未注册，**不入列表**），照原文执行会在界面上找不到 `.96.amr` 那一行，进而被误判成「素材缺失」。正确样本是**两首可入列的同曲变体** `小镇姑娘-陶喆.flac` / `小镇姑娘-陶喆.128.mp3`（外加 `十七岁-陶喆.96.wma`——同为「`-<歌手>.<数字>.<扩展名>`」形态但**是另一首**，不要当成第三变体），再加最长条目 `俱乐部音乐循环-Freesound.aiff`。判法不变：「三变体三行互不相同」改读为「两变体两行互不相同，且与 `.96.wma` 那行也互不相同」。原文保留不改，判定以本条为准。
**注（2026-12-13，收口后审计 [#529](https://github.com/wt159/SoundBridge/issues/529)：上条注的前提已失效，三变体形态恢复）**：上条（[#495](https://github.com/wt159/SoundBridge/issues/495)）把步骤 30 的三变体样本判为「作废」，依据是「`.amr` / `.au` / `.nsp` / `.w64` / `.wsig` 五个扩展名未注册，**不入列表**」。该依据在 [#523](https://github.com/wt159/SoundBridge/issues/523)（`.au` / `.nsp` / `.w64`）与 [#527](https://github.com/wt159/SoundBridge/issues/527)（`.amr`）之后**只剩 `.wsig` 一项成立**——`FileSearch` 按 `defaultExtractorMap` 过滤（`sdk/extractor/FileSearch.cpp` 归一化后查表，`sdk/extractor/ExtractorHelper.hpp` 是唯一真源），那四个扩展名现在都在表内。实测（`SB_MEDIA_FILTER=.amr` 跑 `TestSdkSuite media`）：`recursiveFileSearch` 命中 **2** 个文件（`music-amr.amr` + `小镇姑娘-陶喆.96.amr`），后者的日志是 `codec=0x15008` / `avcodec_find_decoder success: wmav2` / `audioPackets=802` —— 即**按内容**解复用成 WMA 并完成解码，`doc/format-support.md` 的 `.amr` 行那句「现在由 avformat 按内容解复用成 WMA 播放」由此得到实证。

判定按本条执行，三点：① 原文的**三**变体（`小镇姑娘-陶喆.flac` / `.128.mp3` / `.96.amr`）重新可执行，与上条的「两变体 + `十七岁-陶喆.96.wma`」读法**不冲突**——两者判的是同一件事（同曲不同格式的行，格式段互不相同），执行任一组都算通过；② **`.96.amr` 那行的行尾格式段是 `.amr`，不是 `.wma`**：格式段来自文件名（§3.1 的 [#430](https://github.com/wt159/SoundBridge/issues/430) 注），与内容格式无关，内容恰为 ASF/WMA 是已知且记录在案的事实，看到这一行**不要按「格式识别错误」报缺陷**；③ 可入列数量：`music/` 现有 **27** 个文件，其中 **26** 个在 `defaultExtractorMap` 内，唯一例外仍是 `.wsig`（由 `test_extractor_isolated.cpp` 的确定性拒绝用例锁住）。原文与上条一律保留不改。

**注（2026-12-11，地图 [#476](https://github.com/wt159/SoundBridge/issues/476) / 执行票 [#481](https://github.com/wt159/SoundBridge/issues/481)）**：步骤 29 为本图新增，判的是**两处同构**——[#466](https://github.com/wt159/SoundBridge/issues/466) 那一步判的是「当前行可见」，两件事不合并，否则失败归因不清。取证命令 `python scripts/ui.py shot --all`；浮层是独立顶层窗，须**先打开面板再截图**；面板会盖住主列表下半部分，故只能比较未被遮挡的播放行，必要时先把播放行滚出遮挡区。

**注（2026-11-23，地图 [#285](https://github.com/wt159/SoundBridge/issues/285)）**：步骤 21 为本图新增，是「切换中」呈现的人工观察项（自动判据已覆盖迟滞与撤回逻辑，本步骤只观察常态路径不闪烁）。慢盘路径（`SWITCHING` 实际出现）不在本机可验，属「待验证」，验证环境 = 真机网盘 / 机械盘（见 #290 的判据落点）。

**注（2026-11-22，地图 [#260](https://github.com/wt159/SoundBridge/issues/260)）**：步骤 18–20 为本图新增。步骤 18 的「播放不中断」指 `onStateChanged` 不出现相邻重复、`position` 持续前进；删到空时的期望与步骤 1 的空列表形态一致，见 §2.5 的注。

**注记（2026-11-21，地图 [#235](https://github.com/wt159/SoundBridge/issues/235)）**：步骤 12 随 `UI-H1` / `UI-H2` 退役作废，三控件改由步骤 13–17 覆盖；本表行保留时点原文。

**注记（2026-11-21，[#228](https://github.com/wt159/SoundBridge/issues/228) 落地）**：步骤 11 的期望「`960×540` 记录裁切现状（已知缺口 #228，不计入通过）」在缺口关闭后改为「`960×540` 与 `1200×720` 两档均无裁切」。行内文字保留时点原样，实际执行按本注记。

**注记（2026-12-10，地图 [#459](https://github.com/wt159/SoundBridge/issues/459) / 执行票 [#462](https://github.com/wt159/SoundBridge/issues/462)）**：步骤 28 的人工半边**追加一步**——把鼠标移到被 `ElideRight` 截断的歌词行上，浮层应显示该行**原文**；移到未被截断的行或行间空白处不弹浮层。行内文字保留时点原样。

**注记（2026-12-10，地图 [#466](https://github.com/wt159/SoundBridge/issues/466) / 执行票 [#469](https://github.com/wt159/SoundBridge/issues/469)）**：面板的目视冒烟**追加一步**——打开播放列表面板，按方向键上下移动，**光标所在行的底色应随之变化**（青色档背景，与主列表选中档同色相）；此时按 `Delete`，删掉的应是光标那一行。行内文字保留时点原样。该步覆盖的正是「删除作用于不可见目标」这一缺陷的两个半边（可见性 + 目标一致性），自动半边由 `UI-M7` / `UI-M8` 承担。

**注（2026-11-30，地图 [#374](https://github.com/wt159/SoundBridge/issues/374)）**：步骤 22–25 为本图新增。步骤 23 的「重启后自动扫该目录」是人工半边，自动半边（根解析三级）由 `UI-LIB10` 承担。

**注（2026-12-06，地图 [#417](https://github.com/wt159/SoundBridge/issues/417)）**：步骤 26–27 为本图新增。步骤 27 的「可播放 / LIVE 呈现」是人工半边（真实公网，**不进 CI 门禁**），自动半边（URL 原样下发、恰一次命令）由 `UI-LIB13` 承担。

**注（2026-12-13，地图 [#535](https://github.com/wt159/SoundBridge/issues/535) / 裁决 [#541](https://github.com/wt159/SoundBridge/issues/541) / [#542](https://github.com/wt159/SoundBridge/issues/542) / [#539](https://github.com/wt159/SoundBridge/issues/539)）**：步骤 32–34 为本图新增，判的是三件事**互相不合并**——32 是重排的三处可见后果（连续下移、边界禁用、确认态整行隐藏），33 是过滤的即时性与空结果档，34 是排序的一次重建与「不可撤销」。三者与步骤 18–20（删除 / 清空）、步骤 29（两处同构）、步骤 30（行内格式）都不重叠。

**本批不新增人工判据条目（人工仍 3 条）**：三步都是 `UI-D9`–`UI-D11` / `UI-L13`–`UI-L17` / `UI-L18`–`UI-L20` 自动断言的人眼复核，性质同步骤 29–31，不进 §9.7.5 的永久人工清单。步骤 34 的「重启回扫描序」是**唯一无法自动化的断言**（跨进程），但它是「不持久化」这一条的反面取证，不是新判据——`UI-L20` 只判禁用态与命令次数，持久化仍属 §10 界外（§6.1 的键表不含排序键）。

**注记（2026-12-20，地图 [#655](https://github.com/wt159/SoundBridge/issues/655) / 执行票 [#659](https://github.com/wt159/SoundBridge/issues/659)）**：步骤 28 的人工半边**追加两态复核步骤**（行内文字保留时点原样；**不新增人工判据条目**，人工仍 3 条）——两态期望：ⓐ 某曲**同有 `.lrc` 与内嵌文本歌词**时只显示 `.lrc`，去掉 `.lrc` 后同一首显示内嵌歌词（位置推进、当前行高亮照常）；ⓑ 两源皆无（或内嵌仅空白）的曲目立刻 `NO LYRICS`，有内嵌歌词的曲目立刻 `Lines`。两种情形都**不出现来源指示或任何新增控件**。自动半边由 `UI-LYR11`（SDK 侧五格式读出与空串边界）与 `UI-LYR12`（app 侧两源优先级、回退、切 A / B 与清空同帧）承担，判据落在 §9.7.2 `LYR` 区。

### 9.4 取证

- 截图：`python scripts/ui.py shot --window SoundBridge --out <name>.png`；字符图定位用 `map`；点击用 `click --client X,Y`（先 `--dry-run`）。
- 日志：`<exe>/log/soundbridge_*.log`，错误场景必须贴出含 `trace=` 的行。
- 截图不入库；附在票或 PR 评论里，命名 `ui-<判据编号>-<日期>.png`。

**取证注记（2026-11-21，[#228](https://github.com/wt159/SoundBridge/issues/228)）**：本节的截图与尺寸复核有两类已实证的陷阱，按下面顺序执行。

1. **陈旧位图**：`shot` 走 `PrintWindow`，窗口不在交互桌面或刚 `resize` 时会返回 `resize` 之前的画面（本轮曾据此把已修好的版本判为「仍裁切」）。截图前先 `RedrawWindow(hwnd, NULL, NULL, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW | RDW_FRAME)` 并等约 0.8 s。
2. **串窗**：窗口定位用 `--pid <pid>`，不要用 `--window SoundBridge`；残留进程会让标题匹配命中旧窗口。
3. **判定依据**：判「是否裁切」优先信进程内几何（`centralWidget()->size()`、各容器 `minimumSizeHint()`、控件 `mapTo`），截图只作辅证。
4. **尺寸口径**：`setMinimumSize(w, h)` 在 Qt/Windows 上按**客户区**解释，外框比声明值大一圈（`960×540` → 外框 `976×579`，DPI 96）；用 `MoveWindow` 设外框时会先被撑到该最小值。
5. **附件通道**：`gh` 无二进制附件上传能力。截图按 `ui-<判据编号>-<日期>.png` 命名后随交付给 owner，票内附可复现命令与几何数字；确需上图时走网页端手工上传。

### 9.5 自动化边界

- 首版**无自动化 UI 测试**，不新增 ctest 目标、不改 CI。
- 研究结论（[#224](https://github.com/wt159/SoundBridge/issues/224)，快照见 [`docs/research/app-ui-test-feasibility.md`](../docs/research/app-ui-test-feasibility.md)）：QtTest + offscreen 本机可用（4 例 / 72 ms），但 `MainWindow` 没有状态注入缝，拆库/加渲染入口是一次 app 层 API 改动，且新增目标违反「14 个 ctest 目标」纪律。
- 毕业条件（三条同时满足才考虑引入）：① 给 `MainWindow` 一个不暴露 `Player` 的只读渲染入口；② CI 实测 Windows `qtbase` 含 `Qt5Test.dll`、Linux 装齐 `libqt5test5`；③ 明确新目标对目标数 / `TIMEOUT` 纪律的例外与预算。

> **落地更新（2026-11-22，地图 [#248](https://github.com/wt159/SoundBridge/issues/248)）**：上列三条毕业条件**全部命中**，本节由「边界」转为「底座」。① 渲染入口与命令口见 §9.7.1 与 ADR [0016](../docs/adr/0016-app-ui-test-injection-seams.md)；② 双端能力取证见 [`docs/research/app-ui-test-ci-capability.md`](../docs/research/app-ui-test-ci-capability.md)（Windows 已实测、Linux 元数据可证，runner 实跑仍未验证）；③ 第 15 个 ctest 目标的 `TIMEOUT` 与纪律例外见 ADR [0017](../docs/adr/0017-app-ui-test-host-and-target-budget.md)。**上列三条原文保留为定稿时点的准入判据，不删改**；现行状态以 §9.7 为准。


### 9.6 落地状态（2026-11-21）

| 判据 | 现状 | 处置 |
|---|---|---|
| `UI-A1` / `UI-A2` / `UI-H1` / `UI-H3` | **不满足** | 图外执行票（锚点补齐、qss 对齐、占位控件） |
| `UI-A3` / `UI-A4` / `UI-A5` / `UI-A6` / `UI-V7` / `UI-V8` | 满足 | 随 A 类核对复核 |
| `UI-V2` / `UI-P6`（最小尺寸） | **不满足**：960×540 下裁切 | 已知缺口，票 [#228](https://github.com/wt159/SoundBridge/issues/228)（界外） |
| B 类 | 可人工执行 | 按 §9.3 冒烟 |

**落地更新（2026-11-21，PR [#229](https://github.com/wt159/SoundBridge/pull/229) 合并后）**：上表的 `UI-A1` / `UI-A2` / `UI-H1` / `UI-H3` 已由 `8d936c8c5` 补齐并通过机器核对；`UI-V2` / `UI-P6` 仍不满足，缺口见 [#228](https://github.com/wt159/SoundBridge/issues/228)。上表保留时点原样，不改。

**时点文字的范围（2026-11-21，收口后审计）**：上一条只按判据编号记状态，不逐处回改正文。§1.3 锚点表的「待补」列、§7「现状偏差」段、§8.2「现状」段都是执行前的时点文字；三处的现行判定以本节「落地更新」与 §7 更正二为准，不要把它们读成仍未落地。

**落地更新（2026-11-21，[#228](https://github.com/wt159/SoundBridge/issues/228)）**：上表的 `UI-V2` / `UI-P6`（最小尺寸）由「不满足」转为**满足**——`960×540` 与 `1200×720` 两档实测无裁切、无重叠，`960×540` 下列表出现滚动条（`UI-V2` 的滚动条要求）。上表保留时点原样，不改。

**落地更新（2026-11-21，地图 [#235](https://github.com/wt159/SoundBridge/issues/235)）**：`UI-H1` / `UI-H2` / `UI-H3` 退役（§8.3 注记），`UI-V8` 作废（§7 更正四）。新增的 `UI-F*` / `UI-VOL*` / `UI-M*` 共 13 条判据中，A 类 6 条（`UI-F1` / `UI-F4` / `UI-VOL1` / `UI-VOL2` / `UI-M1` / `UI-M5`）由 §9.2 的机器核对与 `MusicId` / `PcmGain` 两个单测套件承担，B 类 7 条进 §9.3 冒烟步骤 13–17。三控件的代码实现走图外执行票，与本规格同批交付。

## 9.7 自动化测试底座（2026-11-22，地图 #248）

本节是「哪条判据由什么判」的唯一索引。裁决见 ADR [0016](../docs/adr/0016-app-ui-test-injection-seams.md)（注入缝）与 ADR [0017](../docs/adr/0017-app-ui-test-host-and-target-budget.md)（宿主与目标纪律）。§9.5 的三条毕业条件已全部命中，本节落地后 §9.5 的「首版无自动化 UI 测试」不再成立。

### 9.7.1 目标与两条接缝

| 项 | 值 |
|---|---|
| ctest 目标名 | `sdk_app_ui_tests`（可执行 `AppUiTests`） |
| 注册位置 | `app/CMakeLists.txt`，`app_core` 之后；根 `CMakeLists.txt` 第 6 行 `include(CTest)` 已开启 `add_test`，`-R sdk_` 仍命中 |
| 链接 | `app_core` + `Qt5::Widgets` + `Qt5::Test` + `sdk` |
| `TIMEOUT` | `120`（沿用坏输入四段档，**不新增第四档**） |
| `ENVIRONMENT` | `QT_QPA_PLATFORM=offscreen`、`SDL_AUDIODRIVER=dummy` |
| 目标数 | 14 → 15，一次显式例外（ADR 0017） |

两条接缝：

1. **命令口** `PlayerCommandPort`（`app/playerport.h`）：纯虚接口，17 个方法与 `PlayerController` 同名同签名（`playPause` / `nextTrack` / `previousTrack` / `selectTrack` / `seekSeconds` / `setPlaybackMode` / `setAutoSkipOnError` / `setVolume` / `setMuted` / `addMusicDirectory` / 六个只读状态与 `viewState()`），由 `PlayerController` 实现。测试注入记录型 fake，断言「点哪个控件 → 下发哪条命令、几次」。
   > **注记（2026-11-22，地图 [#260](https://github.com/wt159/SoundBridge/issues/260) / 执行票 [#269](https://github.com/wt159/SoundBridge/issues/269)）**：本条「17 个方法」是 #248 时点值。现行端口为 **19**（新增 `removeTrack` / `clearPlaylist`）；`addTrack` 没有 UI 入口（`QFileDialog` 被 ADR [0015](../docs/adr/0015-popup-base-and-list-mask-removal.md) 否决），不进端口。权威表述见 §10 注记与 ADR [0016](../docs/adr/0016-app-ui-test-injection-seams.md) 追加注记。
   > **注记（2026-11-30，地图 [#374](https://github.com/wt159/SoundBridge/issues/374)）**：端口 19 → **20**——`addTrack` 进端口。上条注记「`addTrack` 没有 UI 入口…不进端口」的排除理由随本图失效（「打开文件」与拖入文件两个入口，§8.10），该两句按本注记作废；其余表述不变。
2. **渲染入口** `MainWindow::renderPlayerViewState(const PlayerViewState &)`：由 `private slots` 提升为 `public slots`，**不改名**（`SLOT(renderPlayerViewState(PlayerViewState))` 连接不变）。测试直接调用它注入一帧状态。

构造注入 `MainWindow(const AppUiPorts &ports = AppUiPorts(), QWidget *parent = nullptr)`，`AppUiPorts` 两个字段：

| 字段 | 语义 | 为空时 |
|---|---|---|
| `PlayerCommandPort *player` | 命令口替身 | `nullptr` ⇒ 自建 `PlayerController`（生产路径） |
| `QString musicDirectory` | 曲库根 | 空 ⇒ `applicationDirPath() + "/../../music"`（现状） |

**不变量**：`soundbridge::Player` 公开面零改动，`SOUNDBRIDGE_ABI_VERSION` 保持 2；`PlayerController` 的构造时机不改——注入时根本不构造它，测试进程不拉起 SDL。

> **注记（2026-11-30，地图 [#374](https://github.com/wt159/SoundBridge/issues/374)）**：`AppUiPorts` 再增一个**选择器注入**字段（文件/目录选择结果的提供者；为空 ⇒ 生产路径弹 `QFileDialog`），实为**四字段**。注入形状与既有两缝同构，不新增构造参数；`soundbridge::Player` 公开面与 `SOUNDBRIDGE_ABI_VERSION` 仍不动。

> **注记（2026-12-06，地图 [#417](https://github.com/wt159/SoundBridge/issues/417)）**：URL 输入（§8.11）**不新增注入缝**——`AppUiPorts` 保持**四字段**、注入缝保持**三条**。理由：`mUrlEdit` 是非模态控件，判据可 `findChild` + `setText` + 点按钮直接驱动；选择器缝的存在理由是 native `QFileDialog` 在 offscreen 下不可驱动，URL 输入没有这个问题。ADR [0016](../docs/adr/0016-app-ui-test-injection-seams.md) 不追加注记。

> **注记（2026-12-13，地图 [#535](https://github.com/wt159/SoundBridge/issues/535) / 裁决 [#538](https://github.com/wt159/SoundBridge/issues/538) / [#539](https://github.com/wt159/SoundBridge/issues/539)）**：端口 **20 → 22**——新增 `moveTrack(int, int)` 与 `setPlaylistOrder(const std::vector<int> &)`（§4.5 / §8.14 / §8.16）。`AppUiPorts` 保持**四字段**、注入缝仍三条；`SOUNDBRIDGE_ABI_VERSION` 保持 **2**。落地前端口读数是 20，本注记登记**目标值**（先例：§8.10 的「19 → 20」注记早于实现）。

### 9.7.2 判据分级（在册 57 条）

分级三档：**自动**（进程内机器判定）、**半自动**（需 dummy 音频、真实临时文件或日志捕获，但判定值仍是机器可读）、**人工**（人眼 / 人耳，或平台限制）。

| 区 | 判据 | 分级 | 判别式 |
|---|---|---|---|
| S | `UI-S1`–`UI-S5`、`UI-S8` | 自动 | 注入 `PlayerViewState`（状态 / 时长 / 空列表）→ 断言 `btn_play->isChecked()`、`mNowPlayingSubtitle->text()`、标题与时长标签、滑块 `maximum()` |
| S | `UI-S6`–`UI-S7` | 自动 | 对滑块做按下 / 移动 / 释放：按住期间断言位置标签不变；释放后 fake 口收到 `seekSeconds()` |
| S | `UI-S9`–`UI-S10` | 自动 | 点击切歌按钮 → 真实 `QTimer` 两侧断言 `mNowPlayingSubtitle->text()`（60 ms 原文案 / 260 ms `SWITCHING`）；替身发 `trackSwitchSettled` / 清空帧 / `emitError` → 断言撤回目标文案（§2.7） |
| S | `UI-S11` | 自动 | 身份不变的连续位置帧（1000 曲、`positionMs` 递增）→ 位置标签与滑块值跟随；标题 / subtitle / 列表条数 / 首项实例与自定义角色标记 / 选中与播放标记均不变（§2.4 注记） |
| S | `UI-S12` | 自动 | 1000 曲 + 时长快照，连续推进 `positionMs` 1000 帧 → 每帧载荷的 `playlistDurationsMs` 与 `playlist` **逐元素**不变、列表未重建（首项实例 + 测试写入的自定义角色标记双证，沿用 `UI-S11` 的方法）；即「位置帧不读取时长」的证据 |
| L | `UI-L1`–`UI-L5`、`UI-L7` | 自动 | 注入 `playlist` / `trackIds` → 断言行文本、选中与播放标记的 `QBrush`、`scrollToItem` 后目标行落在 `visualItemRect` 可见区、`findChild<QListWidget*>()` 计数为 1 |
| L | `UI-L6` | 半自动 | 真实临时目录（存在 / 不存在两态）+ 日志捕获：空列表 + Warning，且无窗口弹出 |
| L | `UI-L8` | 自动 | 纯函数：`formatListDuration(0) == "--:--"`、`(1000) == "00:01"`、`(215000) == "03:35"`、`(3600000) == "60:00"`（与 `formatTime` 同口径）；行布局纯函数在 310 px 下给出名称区与槽区**不重叠**、槽右边界 ≤ 行右边界、且槽宽与传入时长无关 |
| L | `UI-L9` | 自动 | 注入 `playlist` + `playlistDurationsMs`（含 `0`、短于 `playlist`、为空三种）→ 行**文本**仍等于 `name` 原样（`UI-L1` 不受影响）、`toolTip` 第一行 = 原文且第二行为 `mm:ss` 或 `--:--`、快照缺项按 `0` 处理且不越界、不抛异常 |
| L | `UI-L10` | 自动 | 同名不同目录两条（`A/same.mp3`、`B/same.mp3`）→ 相邻两行**条目文本相同**、`toolTip` **第三行不同**；目录为空的两条 → `toolTip` 为两行且不含空行（§3.1 注记第 1/3 条；与 `UI-L9` 共用同一注入夹具，差异只在目录快照） |
| L | `UI-L11` | 自动 | 两处列表都压满到出滚动条（40 行）→ `0 < panelSbW < mainSbW`：面板滚动条**比主列表窄**（§8.6 登记的有意密度差异）。只判关系、不判字面像素；`StyleSheetScope` 包住窗口构造，且构造前断言 `qApp->styleSheet()` 非空（样式表晚于构造装载会让判据恒绿，§7 更正九第 6–7 条） |
| L | `UI-L12` | 半自动 | 三档现场（`AppUiPorts` 注入空串 / 不存在的路径 / 存在的空临时目录）→ `mEmptyHint` 的 `isVisible()` 与 `text()` 逐字：`NO LIBRARY FOLDER` / `LIBRARY FOLDER MISSING` / 隐藏且空串（§8.13）。任一档追加三条关系式：`sizeHint().width() <= viewport()->width()`、`mEmptyHint` 中心与视口中心差 ≤ 1 px、`testAttribute(Qt::WA_TransparentForMouseEvents)` 为真。`StyleSheetScope` 包住窗口构造且构造前断言 `qApp->styleSheet()` 非空；**不判**像素色值与文案的字面宽度（offscreen 字体库 0 族，§9.7.3 第 5 条） |
| T | `UI-T1`–`UI-T5`、`UI-T7` | 自动 | 点击控件 → fake 口调用序列与次数；`UI-T5` 断言 tooltip 文案循环；`UI-T7` 断言 `setAutoSkipOnError` 全程只被调用一次 |
| T | `UI-T6` | 自动 | 临时 `QSettings` ini + 销毁重建 `MainWindow`，断言模式与勾选恢复 |
| E | `UI-E1`、`UI-E3`、`UI-E5`、`UI-E7` | 自动 | 调 `handlePlayerError(...)` 的 `autoSkip=true` 分支 / 注入带错误 subtitle 的状态 → 断言 ` - SKIPPED`、` AT 00:03`、`N FILES CANNOT BE PLAYED` 形态，且未创建任何顶层窗口 |
| E | `UI-E2` | 自动（文案）+ 人工（呈现） | 六个字段由纯函数断言；`QMessageBox` 的呈现永久人工（§9.7.5） |
| E | `UI-E4`、`UI-E6` | 自动 | 四个不可恢复错误码不带 ` AT `；十三个非 `Ok` 码的固定文案共 10 个不同串且逐字一致（表驱动） |
| P | `UI-P1`–`UI-P3`、`UI-P5`、`UI-P6` | 自动 | 清空 / 预置临时 ini（含 `playback/mode=99`）→ 窗口尺寸与居中、非法值回退并回写、键名集合、最小尺寸下无重叠且列表可滚动 |
| P | `UI-P4` | 人工 | 需无 CJK 字体环境，CI 无法稳定模拟（§9.7.5） |
| V | `UI-V1`、`UI-V2`、`UI-V5`、`UI-V6`、`UI-V7`、`UI-V9`、`UI-V10` | 自动 | 几何断言（两栏顺序、`mapTo` 不重叠、无裁切、滚动条可见）、`icon()` 非空且像素尺寸正确、qss 选择器扫描、qrc 文件存在、浮层 `geometry()` 不越界且空间不足翻转、`windowFlags() & Qt::Popup` 与 Esc / 焦点回归 |
| V | `UI-V3` | 人工 | 判据本身是「目测可读」，且明确不以色值为判据（§9.7.5） |
| V | `UI-V4` | 半自动 | 断言选中 / 播放 / 播放且选中三种 `QBrush` 两两可区分，不判「好看」 |
| F | `UI-F1`–`UI-F4` | 自动 | `isCheckable()` 与 qss 两条图标分支；收藏后重建断言 ini `library/favorites` 含 id；切曲 `checked` 序列；空 id 禁用且点击不写 |
| VOL | `UI-VOL1`–`UI-VOL2` | 自动 | 既有单测承担（`MusicPlayerVolume` 2 例、`PcmGain` 6 例），本目标不重复 |
| VOL | `UI-VOL3`–`UI-VOL4` | 半自动 | 持久化值与 `volume` / `muted` 状态全自动；「输出音量一致」用 `PcmGain` 数学 + ring 采样取证，**不做人耳判断** |
| M | `UI-M1`–`UI-M5` | 自动 | `btn_menu->isEnabled()` 两态、面板条目数与加粗字重、点第 3 行 → `selectTrack(2)` + 面板关闭 + 主列表同步、`next` 后高亮行在视口内 |
| M | `UI-M6` | 自动 | 面板收到同一时长快照后与主列表**共用槽口径**（逐行槽文本一致，含 `--:--` 档）；面板行装饰与 `UI-M2` 的青色前景 + 加粗不变 |
| M | `UI-M7` | 自动 | 面板档三态映射表（2×2×2 含叠加格）：仅当前行 = 背景 `kRowSelectedBg` / 无竖条 / 常规字重 / 默认前景；仅播放 = 无背景 / 加粗 / `#5edcf3`；二者叠加 = 背景 + 加粗 + `#5edcf3`。映射只有一份实现，面板与主列表转调同一函数 |
| M | `UI-M8` | 自动 | 向面板投 `Qt::Key_Down` / `Qt::Key_Up` 后 `mPanelList->currentRow()` 递增 / 递减 1；首行按 `Up`、末行按 `Down` 后停在原行（不越界）。锁的是「方向键作用在 `Delete` 会读的那个量上」 |
| D | `UI-D1`–`UI-D8` | 自动 | `keyClick(Key_Delete)` → `removeTrack(row)` 一次 / 零次；面板内删后 `isVisible()` 仍为真；`CLEAR` → 确认条可见且零命令；`CANCEL` → 复位且零命令；确认 → `clearPlaylist()` 一次且面板关闭；空列表 ⇒ `btn_menu` 禁用且面板不可停留；删后 `currentRow == min(p, n-1)` |
| LIB | `UI-LIB1`–`UI-LIB11` | 自动 10 / 半自动 1 | `btn_add` 恒可用、三项菜单可见；选择器注入 → `FakeCommandPort` 记录 `addTrack` 顺序与次数；取消/空返回零命令；空列表首条 → `currentRow == 0` 且选中；选目录 → `clearPlaylist` 先于 `addMusicDirectory`（空帧后）且写键；列表空时选目录 → 无 `clearPlaylist`；合成 `QDropEvent` → 先 `addTrack` 后 `addMusicDirectory`；剔除档文案 `N FILES IGNORED - UNSUPPORTED FORMAT`；全剔除 → 零命令；启动根解析三级（真实临时目录两态 + 预置 ini + 日志）；显式失败 → 基础文案无后缀 |
| LIB | `UI-LIB12`–`UI-LIB17` | 自动 6 | 菜单四项可见、点 `Open URL` → `mUrlPopup` 可见且 `mUrlEdit` 空并持焦点；`setText` + `OPEN` → `addTrack` 恰一次且参数逐字（含 query）、浮层关闭；预检表驱动（`https://` / `.MPD` / 空白）→ 零命令 + 对应文案或零变化；`CANCEL` / Esc（含 `mUrlEdit` 持焦点）→ 零命令；合成 `QDropEvent` 混合批 → 文件 → 目录 → URL；混入 `https://` 或 `.mpd` → `dragEnter` 拒且零命令 |

合计：自动 50 条、半自动 4 条、人工 3 条（`UI-E2` 计入「自动（文案）+ 人工（呈现）」，只在其人工半边计数）。

**注记（2026-11-22，执行票 [#257](https://github.com/wt159/SoundBridge/issues/257) 落地）**：上表 `S` 行判别式「按住期间断言位置标签不变」与判据表 `UI-S6` 行「位置标签仍显示播放位置」相互矛盾。实现取判据表 + §6 渲染契约：按住滑块期间**滑块值**冻结、位置标签随状态帧继续更新（`s6` 用例断言 `value()==40` 且标签为 `01:00`）。§9.3 步骤 5 的「拖动中标签不动」按「标签不跟随拖动位置」解释，与此相容。三处原文均保留，本注记只在裁决处引用。

**注记（2026-11-22，地图 [#260](https://github.com/wt159/SoundBridge/issues/260)）**：上表新增 `D` 区 8 条，全部为自动分级。在册总数 **57 → 65**，自动 **50 → 58**，半自动 4、人工 3 不变。本小节标题「（在册 57 条）」与上表之后的「合计」行保留时点原文，实际计数以本注记为准。`D` 区的判别式全部落在既有 `sdk_app_ui_tests`（第 15 个目标），不新增 ctest 目标——ADR [0017](../docs/adr/0017-app-ui-test-host-and-target-budget.md) 的一次性例外已用掉。

**注记（2026-11-23，地图 [#285](https://github.com/wt159/SoundBridge/issues/285) / 执行票 [#289](https://github.com/wt159/SoundBridge/issues/289)）**：上表新增 `S` 区 `UI-S9`–`UI-S10` 两行，全部为自动分级。在册总数 **65 → 67**，自动 **58 → 60**，半自动 4、人工 3 不变（合计行与标题计数保留时点原文）。判据落在既有 `sdk_app_ui_tests`，不新增 ctest 目标；不新增锚点（复用 `mNowPlayingSubtitle`）。

**注记（2026-11-30，地图 [#374](https://github.com/wt159/SoundBridge/issues/374)）**：上表新增 `LIB` 区 11 条，在册总数 **67 → 78**，自动 **60 → 70**，半自动 **4 → 5**，人工 3 不变（合计行与标题计数保留时点原文）。`UI-LIB10`（启动根解析三级）为半自动：需真实临时目录两态 + 预置 ini + 日志捕获。全部落在既有 `sdk_app_ui_tests`，**不新增 ctest 目标**（ADR [0017](../docs/adr/0017-app-ui-test-host-and-target-budget.md) 的一次性例外已用掉）；新增锚点 5 个（§1.3）。

**注记（2026-12-06，地图 [#417](https://github.com/wt159/SoundBridge/issues/417)）**：上表新增 `LIB` 区 6 条（`UI-LIB12`–`UI-LIB17`），在册总数 **78 → 84**，自动 **70 → 76**，半自动 5、人工 3 不变（合计行与标题计数保留时点原文）。6 条全为自动分级，落在既有 `sdk_app_ui_tests`，**不新增 ctest 目标**、不改 `TIMEOUT`；新增锚点 5 个（§1.3），`AppUiTests.cpp` 的 `kAnchors` 常量必须同步追加（实现期项）。

**注记（2026-12-06，裁决 [#431](https://github.com/wt159/SoundBridge/issues/431)）**：上表 `V` 行 `UI-V4` 的判别式「断言选中 / 播放 / 播放且选中三种 `QBrush` 两两可区分」由 §7 更正五取代——改判通道三元组 `(背景, 竖条, 字重)`，分级仍为半自动、仍 1 条。在册总数 **84 不变**，自动 76 / 半自动 5 / 人工 3 不变（合计行与标题计数保留时点原文）。不新增 ctest 目标、不新增锚点；测试函数 `v4_state_colors_pairwise_distinct` 随之更名为 `v4_state_channels_pairwise_distinct`，`V` 区函数数仍为 9。

**注记（2026-12-06，地图 [#427](https://github.com/wt159/SoundBridge/issues/427) / 执行票 [#438](https://github.com/wt159/SoundBridge/issues/438)）**：上表新增 `LYR` 区 7 条（`UI-LYR1`–`UI-LYR7`），在册总数 **84 → 91**，自动 **76 → 80**，半自动 **5 → 8**，人工 3 不变（合计行与标题计数保留时点原文）。

| 区 | 判据 | 分级 | 判别式 |
|---|---|---|---|
| LYR | `UI-LYR1` | 自动 | 注入无当前曲目的状态帧（列表空 / `currentTrackIndex == -1`）→ `mode() == Empty` 且 `statusText()` 为空串 |
| LYR | `UI-LYR2` | 半自动 | 真实临时目录（音频文件存在、同目录**零** `.lrc`）→ `mode() == NoLyrics` 且 `statusText() == "NO LYRICS"`；空文件与仅有 `[ti:]` 元数据的文件同档 |
| LYR | `UI-LYR3` | 自动 | `parseLrc()` 表驱动：基本标签 / 一行多标签 / `[offset:]` 正负 / 元数据行整行忽略 / 乱序稳定排序 / 纯文本无标签 / CRLF 与三位小数 |
| LYR | `UI-LYR4` | 自动 | 直接驱动 `LyricsView`：注入固定 `positionMs` 序列 → `currentLine()` 只在跨过时间点时前进、首行之前为 `-1`、纯文本恒 `-1` |
| LYR | `UI-LYR5` | 半自动 | 真实临时目录两曲（A 有 `.lrc`、B 无）→ 切 A/B/A 与清空四帧：`Lines` / `NoLyrics` / `Lines`（重载）/ `Empty`，且旧词在切走那一帧即消失 |
| LYR | `UI-LYR6` | 半自动 | 真实临时目录：`locateLrcFile()` 忽略大小写命中、`<基名>.<lang>.lrc` 变体命中且精确匹配优先、基名不同的 `.lrc` 不采、`http://` 与无目录段 id 恒空 |
| LYR | `UI-LYR7` | 自动 | 布局：`mLyricsView` 存在且占原封面位（在 `mDurationSlider` 之上、宽度 ≥ 320），960×540 下落在窗口内；全窗口仍只有一个 `QListWidget` |
| LYR | `UI-LYR8` | 自动 | 命中与截断判定（纯函数表驱动）：`lineIndexAt` 对首行上沿 / 末行下沿 / 上下越界 / 行间空白区的返回值（未命中 `-1`）；`isLineElided` 两态；`toolTipFor` 返回被悬停行的**原文逐字**，未截断行返回空串 |
| LYR | `UI-LYR9` | 半自动 | 向 `mLyricsView` 投递悬停事件后 `QToolTip::text()` 等于被悬停行的原文；未截断行与空白区两态为空串（offscreen 宿主下若 `QToolTip` 不可断言，降为人工并登记） |
| LYR | `UI-LYR10` | 自动 | 共享件 `LyricsTag`（`sdk_unit_tests` 的 `test_lyrics.cpp`，不新增测试目标）：归一（剥前导 BOM / 剥尾 NUL / 内部 NUL → `encoding` / 非法 UTF-8 → `U+FFFD` / 不 trim / 仅 ASCII 空白 → 空串）；`USLT` 编码 0–3 解码与选帧（空描述档优先、各档帧序、被拒或空白继续、首条非空白胜出）；`VORBIS_COMMENT`（`LYRICS` 先、`UNSYNCEDLYRICS` 回退、键大小写不敏感、流式有界、坏长度仅判 `malformed`）；三上限边界（原始 256 KiB / 归一化 64 KiB / 2048 行：等于保留、+1 超限）；`Collector` 拒绝汇总（成功非空清拒绝记录；最终空且曾拒只记首个 `reason` / `bytes`） |
| LYR | `UI-LYR11` | 半自动 | 真实临时目录五格式夹具（mp3 `USLT` / flac `VORBIS_COMMENT` / m4a `©lyr` / ape `Lyrics` / asf·wma `WM/Lyrics` 与 `lyrics*`）经 `soundbridge::Player::addMusicDirectory` 探测：`trackLyrics(i)` 逐字等于期望归一文本；无标签 / 仅空白 / 被拒（畸形 / 编码 / 超限）/ 越界 / 未知下标一律空串；同批正常曲目 `trackDuration(i) > 0` 且 `error_count == 0`（探测与入列不受被拒影响） |
| LYR | `UI-LYR12` | 半自动 | `AppUiTests` 真实临时目录 + 注入 `PlayerViewState::embeddedLyrics`：两源并存只显示 `.lrc`（内嵌被忽略、不追加行）；切到无 `.lrc` 曲目同帧显示内嵌；`.lrc` 仅元数据 / 空文件回退内嵌；两源皆无与内嵌仅元数据均为 `NoLyrics`（`NO LYRICS`）；同身份键下 `embeddedLyrics` 变化即重载；切回仍 `.lrc` 优先；列表清空同帧 `Empty`；无来源指示、无新增控件 |

7 条全部落在既有 `sdk_app_ui_tests`（第 15 个目标），**不新增 ctest 目标**、不改 `TIMEOUT`；新增锚点 1 个（`mLyricsView`，§1.3），`AppUiTests.cpp` 的 `kAnchors` 常量已同步追加。`UI-LYR2` / `UI-LYR5` / `UI-LYR6` 为半自动的理由与 `UI-L6`、`UI-LIB10` 同构：需真实临时目录/文件，判定值仍是机器可读。

**注记（2026-12-20，地图 [#652](https://github.com/wt159/SoundBridge/issues/652) / 裁决 [#655](https://github.com/wt159/SoundBridge/issues/655) / [#656](https://github.com/wt159/SoundBridge/issues/656) / [#657](https://github.com/wt159/SoundBridge/issues/657) / [#658](https://github.com/wt159/SoundBridge/issues/658) / 执行票 [#659](https://github.com/wt159/SoundBridge/issues/659)）**：`LYR` 区新增 3 条（`UI-LYR10` 自动，`UI-LYR11` / `UI-LYR12` 半自动）。在册总数 **115 → 118**，自动 **102 → 103**，半自动 **10 → 12**，人工 3 不变（合计行与标题计数保留时点原文）。三条分开登记的理由：`UI-LYR10` 判的是 SDK 共享件的归一 / 解码 / 选帧 / 上限（纯函数，无界面可判，落既有 `sdk_unit_tests`）；`UI-LYR11` 判的是五格式经 `Player` 快照读出的值与空串边界（需真实临时目录与夹具，落既有 `sdk_unit_tests`），半自动理由与 `UI-LYR2` / `UI-LYR5` 同构；`UI-LYR12` 判的是 app 侧两源优先级、回退与同帧切换（真实临时目录 `.lrc` + 注入视图态，落既有 `sdk_app_ui_tests`），半自动同构。**不新增 ctest 目标**（ADR [0017](../docs/adr/0017-app-ui-test-host-and-target-budget.md)）、不改 `TIMEOUT`、**不新增锚点**（§1.3 仍 39，`kAnchors` 不变）、不新增区段；上方「7 条全部落在既有 `sdk_app_ui_tests`」与「`UI-LYR9` 半自动理由」为时点口径，原文保留。P2 后续扩写只扩 `UI-LYR11` 的覆盖格式，**不新增条目、不改计数**。

**注记（2026-12-20，执行票 [#660](https://github.com/wt159/SoundBridge/issues/660)，内嵌文本歌词 P2）**：上条「P2 后续扩写只扩 `UI-LYR11` 的覆盖格式」按本条执行——`UI-LYR11` 判据行原文保留，判定对象扩为 P1 五格式 + P2 容器：ogg（Vorbis 第 2 个 packet 的 VorbisComment，按 lacing 跨页重组，`LYRICS` → `UNSYNCEDLYRICS`）、mkv / mka（Matroska Tags，文件级与音频流级 metadata 都查，`LYRICS` → `UNSYNCEDLYRICS`，忽略 `LYRICS-<lang>` / `lyrics-<lang>` 与自定义键）、opus（OpusTags 落音频流 metadata，`LYRICS` → `UNSYNCEDLYRICS`）、aiff / aif（`ID3 ` chunk 的 `USLT`，既有 chunk 循环与奇偶 padding）、wav（`id3 ` / `ID3 ` chunk，含 `data` 之后置位与奇偶 padding、合法无 ID3 对照）；并含 `.w64` / `.au` / `.nsp` / `.amr` 仍为空串的对照。夹具全部由 `TempMediaDir` 在临时目录合成或就地改写真实素材副本，不落库二进制；断言含键优先级 / 回退 / 忽略自定义键、坏标签只丢歌词不影响探测（`error_count == 0`、同批曲目仍入列且 `trackDuration > 0`）。**不新增条目、不改计数**（在册仍 **118**，分级见 §11 文末）、不改 `UI-LYR10` / `UI-LYR12`，不新增 ctest 目标 / 锚点 / ADR。

**注记（2026-12-10，地图 [#459](https://github.com/wt159/SoundBridge/issues/459) / 执行票 [#462](https://github.com/wt159/SoundBridge/issues/462)）**：`LYR` 区新增 2 条（`UI-LYR8` 自动、`UI-LYR9` 半自动）。在册总数 **97 → 99**，自动 **86 → 87**，半自动 **8 → 9**，人工 3 不变（合计行与标题计数保留时点原文）。两条落在既有 `sdk_app_ui_tests`，**不新增 ctest 目标**（ADR [0017](../docs/adr/0017-app-ui-test-host-and-target-budget.md)）、**不新增锚点**（第 1124 行「新增锚点 1 个」是 2026-12-06 的时点记录；本批沿用 `mLyricsView`，§1.3 仍 34 个，`kAnchors` 不变）。`UI-LYR9` 的半自动理由与前 6 条不同：不是需要真实临时目录，而是需要**浮层真的抬头**——`QToolTip` 在 offscreen 宿主下的可断言性须实测，不可断言则降为人工（人工 3 → 4、半自动 8 → 7），判定对象不变。

**注记（2026-12-10，地图 [#459](https://github.com/wt159/SoundBridge/issues/459) / 执行票 [#462](https://github.com/wt159/SoundBridge/issues/462)，收口审计的实施期实测）**：上条预案的「不可断言则降为人工」**未被采用**，改为**收窄判定对象**，分级与计数不变（半自动仍 9、人工 3、在册 99）。实测两条：① 长行的 `QToolTip::text()` **仍可逐字断言**，故上表「等于被悬停行的原文」半边成立；② 未截断行与行间空白区的「两态为空串」半边**不可成立**——offscreen 宿主下 `QToolTip::hideText()` 即使直接调用也不生效（`isVisible()` 仍为真、`text()` 保留上一次的值），该半边因此改判**控件是否接管 `QEvent::ToolTip`**（`QHelpEvent::isAccepted()` 为假 = 交回 Qt = 等同无提示）。落点共三态：未截断行不接管、截断行接管且 `text()` 逐字等于原文、空白区不接管；「浮层抬头与收回」的目视半边走 §9.3 步骤 28 的人工冒烟（该步已含悬停一步）。上表行内文字保留时点原样。

**注记（2026-12-10，地图 [#466](https://github.com/wt159/SoundBridge/issues/466) / 执行票 [#469](https://github.com/wt159/SoundBridge/issues/469)，裁决 [#467](https://github.com/wt159/SoundBridge/issues/467) / [#468](https://github.com/wt159/SoundBridge/issues/468)）**：上表 `M` 区新增 2 条（`UI-M7` / `UI-M8`，均自动）。在册总数 **99 → 101**，自动 **87 → 89**，半自动 9、人工 3 不变（合计行与标题计数保留时点原文）。两条落在既有 `sdk_app_ui_tests`，**不新增 ctest 目标**（ADR [0017](../docs/adr/0017-app-ui-test-host-and-target-budget.md)）、**不新增锚点**（`mPanelList` 已在册，§1.3 仍 34）。`UI-M7` 与 `UI-V4` 同构——锁三态映射的确定取值而非像素；`UI-M8` 锁的是 `currentRow` 这个 `Delete` 会读的量，而不是「界面变了」。**为什么不断言像素**：offscreen 宿主下 `viewport()->grab()` 取不到 QSS 绘制的背景（实测选中行与未选中行的采样点全等、基色为白），像素断言会假绿；「看得见」的目视半边走 §9.3 冒烟。

**注记（2026-12-06，裁决 [#439](https://github.com/wt159/SoundBridge/issues/439)）**：本节 `S` 区新增 `UI-S11` 一条（登记在 §9.7.2 首表末尾，紧邻 `UI-S9`–`UI-S10`），自动分级。在册总数 **91 → 92**，自动 **80 → 81**，半自动 8、人工 3 不变（合计行与标题计数保留时点原文）。判别式锁的是 §2.4 注记裁定「保持单帧」所依赖的那条不变量——**位置帧只推行位置、不重建列表、不改身份**；「列表未重建」以首项实例指针与测试写入的自定义角色标记共同观测（重建会丢两者，实例地址可能被分配器复用，故不单靠指针）。落在既有 `sdk_app_ui_tests`，**不新增 ctest 目标**、不新增锚点。

**注记（2026-12-10，地图 [#442](https://github.com/wt159/SoundBridge/issues/442) / 执行票 [#445](https://github.com/wt159/SoundBridge/issues/445)）**：上表新增 4 条——`S` 区 `UI-S12`、`L` 区 `UI-L8`–`UI-L9`、`M` 区 `UI-M6`，全部为自动分级。在册总数 **92 → 96**，自动 **81 → 85**，半自动 8、人工 3 不变（合计行与标题计数保留时点原文）。四条落在既有 `sdk_app_ui_tests`，**不新增 ctest 目标**（ADR [0017](../docs/adr/0017-app-ui-test-host-and-target-budget.md)）；**不新增锚点**——时长槽由既有委托绘制、面板仍用 `mPanelList`，`AppUiTests.cpp` 的 `kAnchors` 常量不变（§1.3 仍 34 个）。

**注记（2026-12-10，地图 [#453](https://github.com/wt159/SoundBridge/issues/453) / 执行票 [#456](https://github.com/wt159/SoundBridge/issues/456)）**：上表新增 1 条 `L` 区 `UI-L10`（自动），并对两条既有判据**追加半边**（不新增条目、不新增锚点）：① `UI-L9` 在既有「第一行 = 原文、第二行 = 时长」之外**追加第三行 = 相对目录**的断言，前两行逐字不变；`trackDirectory` 为空时必须**仍是两行**。② `UI-M6` 由「共用槽口径」扩为「共用槽口径 **+ `toolTip` 逐字一致**」。在册总数 **96 → 97**，自动 **85 → 86**，半自动 8、人工 3 不变（合计行与标题计数保留时点原文）。落在既有 `sdk_app_ui_tests`，**不新增 ctest 目标**（ADR [0017](../docs/adr/0017-app-ui-test-host-and-target-budget.md)）；**不新增锚点**（`toolTip` 走既有 `mListWidget` / `mPanelList`，`AppUiTests.cpp` 的 `kAnchors` 常量不变，§1.3 仍 34 个）。`UI-L10` 与 `UI-L9` 共用**快照注入**夹具（注入 `playlist` + `playlistDirectories`，**不落盘、不建目录树**）；相对化本身（剥根成功 / 根外回落绝对 / 空串）由 `listrow::relativeDirectory` 的**纯函数断言**覆盖，不为判据引入文件系统依赖。

**注记（2026-12-11，地图 [#476](https://github.com/wt159/SoundBridge/issues/476) / 执行票 [#481](https://github.com/wt159/SoundBridge/issues/481)，裁决 [#478](https://github.com/wt159/SoundBridge/issues/478) / [#480](https://github.com/wt159/SoundBridge/issues/480)）**：本批**不新增判据**——`UI-M2` 等价改判、`UI-M6` 删「装饰」半句、`UI-M7` 整条反转并追加竖条像素半边、`UI-L4` / `UI-L5` 只改归属口径，四条均以 §7 更正八为准。在册总数 **101 不变**，自动 **89 不变**、半自动 9、人工 3 不变（合计行与标题计数保留时点原文）。**本条是计数注记里唯一一条「数字不变」的记录**，登记理由必须留在注记里：本图是**口径收敛**，不是能力扩张，没有一个新行为需要新判据；后续读者发现数字未变时**不得**据此认为漏改。判据落在既有 `sdk_app_ui_tests`，**不新增 ctest 目标**（ADR [0017](../docs/adr/0017-app-ui-test-host-and-target-budget.md)）、**不新增锚点**（§1.3 仍 34，`AppUiTests.cpp` 的 `kAnchors` 不变）。自动化实现在图外执行票，本条只登记口径。

**注记（2026-12-11，地图 [#487](https://github.com/wt159/SoundBridge/issues/487) / 裁决 [#489](https://github.com/wt159/SoundBridge/issues/489) / [#490](https://github.com/wt159/SoundBridge/issues/490)）**：本批**不新增判据**——载体是**改写 `UI-L8`**，在册总数 **101 不变**，自动 89 / 半自动 9 / 人工 3 不变（合计行与标题计数保留时点原文）。与上一条同型：口径收敛不产生新行为，数字未变**不是**漏改。

`UI-L8` 行原文保留（「行布局纯函数在 310 px 下给出名称区与槽区不重叠……」），其判定对象按本条执行：

1. **行宽**：原文的「310 px」按 §7 更正九读作 `viewport()->width()`，不由控件宽推导。
2. **字体**：取 `list->font()`，**不是** `QApplication::font()`（后者是 9 pt 默认值，与生产的 16 px / 13 px 不同源，量出的名称区偏大——这正是旧用例测不到回归的原因）。
3. **内边距与省略口径取生产实现**：内边距经委托的 `padding()`、省略后的串经 `listrow::elidedName(...)`，与 `paint()` 共用同一份实现（`grep -rn "elidedText" app/` 只允许命中一处）。
4. **追加一条断言**：对 `music/` 的 21 条现役素材与 12 个已注册扩展名（`.wav` `.aac` `.mp3` `.flac` `.m4a` `.ogg` `.aiff` `.asf` `.ape` `.mkv` `.wma` `.m3u8`），行内可见串的**尾部包含格式段**（§3.1 注第 1 条）。断言的是**返回值**，不是截图采样。12 个扩展名的样本须**长到足以触发省略**，且用例须同时断言「该样本确实被省略」——否则整条 fit 时断言恒真，等于没测。
5. **不测的东西**：不判「不存在第二份实现」（不可判定，见 §3.1 注第 7 条）、不判退化两态（生产不可达，见 §3.1 注第 5 条）、不判两处可见串逐字相同（行宽与字号不同，本就不可达）。
6. **落点**：既有 `sdk_app_ui_tests`，**不新增 ctest 目标**（ADR [0017](../docs/adr/0017-app-ui-test-host-and-target-budget.md)）、**不新增锚点**（§1.3 仍 34，`kAnchors` 不变）。实现走图外执行票，本条只登记口径。

**注记（2026-12-12，执行票 [#518](https://github.com/wt159/SoundBridge/issues/518)：样本批计数随注册表变更）**：上条第 4 点的「21 条现役素材 / 12 个已注册扩展名」为**时点值**，原文不改，判定按本条执行——注册 `.aif` 后为 **22 条 / 13 个**，`sdk_app_ui_tests` 的两个计数常量已同步（重估依据与结论见 §3.1 同日的 #518 注：只多一条素材与一个扩展名样本，判法、判据总数、锚点均不变）。

**注记（2026-12-12，执行票 [#523](https://github.com/wt159/SoundBridge/issues/523)：同上，第二次触发）**：上条第 4 点列出的 12 个扩展名与两条注记里的「22 / 13」都是**时点值**，原文不改。注册 `.mka` / `.au` / `.w64` / `.nsp` 后为 **23 条现役素材 / 17 个已注册扩展名**，`sdk_app_ui_tests` 的两个常量同步为 `23` 与 `17`。**本点判据的形态一字未变**：仍是「逐个扩展名跑一遍省略路径 + 断言该样本确实被省略 + 断言可见串尾部含格式段」，新增的四个扩展名只是多了四个循环项（重估结论见 §3.1 同日的 #523 注）。`UI-L8` 的判据条目、`UI-A1` 的锚点集合、判据分级计数（自动 90 / 半自动 10 / 人工 3）均不变。

**注记（2026-12-12，缺陷票 [#520](https://github.com/wt159/SoundBridge/issues/520)：同上，第三次触发但只加素材）**：上条第 4 点与三条注记里的样本计数都是**时点值**，原文不改。新增 `music-s24.wav`（24-bit / 3 B/采样）后为 **24 条现役素材 / 17 个已注册扩展名**，`sdk_app_ui_tests` 的样本数常量同步为 `24`，注册表常量仍 `17`。**位深维度不改变本点判据的形态**：`.wav` 的格式段长度未变，循环项仍是那 17 个扩展名（重估结论见 §3.1 同日的 #520 注）。`UI-L8` 的判据条目、`UI-A1` 的锚点集合、判据分级计数（自动 90 / 半自动 10 / 人工 3）均不变。

**注记（2026-12-12，缺陷票 [#521](https://github.com/wt159/SoundBridge/issues/521)：同上，第四次触发但只加素材）**：上条第 4 点与四条注记里的样本计数都是**时点值**，原文不改。新增 `music-aif-24bit.aif`（24-bit / 44.1 kHz / 单声道 / 44101 帧，`SSND` 为奇数长度、尾部带 1 字节 padding）后为 **25 条现役素材 / 17 个已注册扩展名**，`sdk_app_ui_tests` 的样本数常量同步为 `25`，注册表常量仍 `17`。**布局维度同样不改变本点判据的形态**：`.aif` 的格式段长度未变，循环项仍是那 17 个扩展名（重估结论见 §3.1 同日的 #521 注）。`UI-L8` 的判据条目、`UI-A1` 的锚点集合、判据分级计数（自动 90 / 半自动 10 / 人工 3）均不变。

**注记（2026-12-13，素材票 [#527](https://github.com/wt159/SoundBridge/issues/527)：同上，第五次触发且**新增 2 个扩展名**）**：上条第 4 点与五条注记里的样本计数都是**时点值**，原文不改。新增 `music-amr.amr` 与 `music-opus.opus` 后为 **27 条现役素材 / 19 个已注册扩展名**，`sdk_app_ui_tests` 的样本数常量同步为 `27`、注册表常量 `17` → `19`。**本条与前四条不同：它确实改变了循环项集合**（多两个扩展名），所以是一次真重估而非「只加素材」。重估结论与 #518/#523 相同：本点依赖的是「逐个扩展名跑一遍省略路径」，不改变任何宽度算法、行宽、字号或内边距——两个新扩展名的格式段是 `.amr`（4 字符）与 `.opus`（5 字符），两者都不超过既有 `.aif`/`.flac` 的 4/5 字符档，最小保全宽不变。`UI-L8` 的判据条目、`UI-A1` 的锚点集合、判据分级计数（自动 90 / 半自动 10 / 人工 3）均不变。

**注记（2026-12-21，本地修复：同上，第六次触发但只加素材）**：上条第 4 点与六条注记里的样本计数都是**时点值**，原文不改。纳入两首带 LRC 的演示曲目（4 个文件）后为 **31 个文件 / 19 个已注册扩展名**，`sdk_app_ui_tests` 的样本数常量由 `27` 同步为 `31`，注册表常量仍 `19`。新增格式段 `.mp3` / `.lrc` 均不超过既有最长档 `.flac`，判据形态、最小保全宽、`UI-L8` 的判据条目、`UI-A1` 的锚点集合与判据分级计数均不变（重估结论见 §3.1 同日注）。

**注记（2026-12-12，执行票 [#493](https://github.com/wt159/SoundBridge/issues/493)；来自地图 [#487](https://github.com/wt159/SoundBridge/issues/487) 的裁决 [#492](https://github.com/wt159/SoundBridge/issues/492)）**：上表新增 1 条 `L` 区 `UI-L11`（自动）。在册总数 **101 → 102**，自动 **89 → 90**，半自动 9、人工 3 不变（合计行与标题计数保留时点原文）。判据落在既有 `sdk_app_ui_tests`，**不新增 ctest 目标**（ADR [0017](../docs/adr/0017-app-ui-test-host-and-target-budget.md)）、**不新增锚点**（§1.3 仍 34，`kAnchors` 不变）。

`UI-L11` 的口径按 §7 更正九第 6–7 条执行：

1. **断言对象是两处生产控件之间的关系**：`0 < panelSbW < mainSbW`，编码 §8.6 登记的「面板更窄」。不写 `== 6` / `== 8`，也不由它推导行宽（§7 更正九第 2–3 条）。
2. **前置条件**：两处列表都压满到出滚动条（40 行），否则滚动条不可见时 `width()` 不是生产取值——用例对两处都断言 `isVisible()`。
3. **顺序要求**：`StyleSheetScope` 必须包住窗口**构造**，且构造前断言 `qApp->styleSheet()` 非空。运行期重新 `setStyleSheet` 会对既有控件重新 polish，把构造顺序的缺陷一起抹平（缺陷态下也绿），故作用域位置本身由断言守护（§7 更正九第 7 条）。
4. **承重性验证（变异）**：① 面板改回有父构造 → `UI-L11` 红（面板 14 px > 主列表 8 px，offscreen 下的原生 extent）；② 作用域下移到断言处 → 红在顺序断言上。两条一起证明「关系式」与「作用域位置」都是承重件。

**注记（2026-12-12，地图 [#498](https://github.com/wt159/SoundBridge/issues/498) / 裁决 [#501](https://github.com/wt159/SoundBridge/issues/501)、[#502](https://github.com/wt159/SoundBridge/issues/502)）**：上表新增 1 条 `L` 区 `UI-L12`（**半自动**），并对 `UI-LIB1` **追加半边**（不改条目、不改计数）。在册总数 **102 → 103**，自动 **90 不变**，半自动 **9 → 10**，人工 **3 不变**（合计行与标题计数保留时点原文）。

1. **为什么是半自动**：沉默档需要「根存在但 0 行」的**真实临时目录**现场，理由与 `UI-L6`、`UI-LIB10` 同构；判定值仍然全由机器读出（可见性 / 文本逐字 / 两条关系式 / 一条属性位），没有一条依赖人眼。
2. **`UI-LIB1` 的追加半边**：把「`btn_add` 恒可用」从单点取样扩到**两态**——空列表帧下同样断言 `isVisible() && isEnabled() && text() == "Add music"`。空列表是 §8.10 指定的「最需要入口」的场景，该承诺此前**没有任何判据守着**。不新增条目、不改计数（等量扩写，先例为 [#453](https://github.com/wt159/SoundBridge/issues/453) 对 `UI-L9` / `UI-M6` 的做法）。
3. **锚点与落点**：新增锚点 1 个（`mEmptyHint`，§1.3 **34 → 35**），`AppUiTests.cpp` 的 `kAnchors` 常量在图外实现票同步追加；落在既有 `sdk_app_ui_tests`（第 15 个目标），**不新增 ctest 目标**（ADR [0017](../docs/adr/0017-app-ui-test-host-and-target-budget.md)）、不改 `TIMEOUT`、不动 `AppUiPorts` 四字段。
4. **承重性验证（变异，图外票执行）**：① 把档 2 的判定改成恒假（永不进入档 2）→ 红在 `LIBRARY FOLDER MISSING` 的逐字断言；② 去掉 `WA_TransparentForMouseEvents` → 红在属性断言；③ 用「往 `QListWidget` 塞占位行」替代叠层 label → 红在 `count()` 相关既有判据（该载体已被实测判死，[#500](https://github.com/wt159/SoundBridge/issues/500)，不得作为备选）。三条各红一次，缺一条即视为判据未承重。

**注记（2026-12-13，地图 [#535](https://github.com/wt159/SoundBridge/issues/535) / 裁决 [#541](https://github.com/wt159/SoundBridge/issues/541) / [#542](https://github.com/wt159/SoundBridge/issues/542) / [#539](https://github.com/wt159/SoundBridge/issues/539) / [#540](https://github.com/wt159/SoundBridge/issues/540)）**：上表新增 **11 条**，全部为**自动**分级——`D` 区 `UI-D9`–`UI-D11`（重排入口，§8.14）、`L` 区 `UI-L13`–`UI-L17`（过滤，§8.15）、`L` 区 `UI-L18`–`UI-L20`（排序，§8.16）。在册总数 **103 → 114**，自动 **90 → 101**，半自动 10、人工 3 不变（合计行与标题计数保留时点原文）。

| 区 | 判据 | 分级 | 判别式 |
|---|---|---|---|
| D | `UI-D9`–`UI-D11` | 自动 | **重排入口（§8.14）**。`UI-D9`：点 `btn_moveUp` / `btn_moveDown` ⇒ `moveTrack(from, to)` **恰一次**且 `(from, to)` 逐值；**连点两次**时第二次的 `from` 等于第一次的 `to`（锁的是落点已复位）；点后 `isVisible()` 仍为真。`UI-D10`：禁用表——首行 `MOVE UP` 禁用、末行 `MOVE DOWN` 禁用、`count < 2` 两条禁用、`currentRow == -1` 两条禁用；对**禁用**按钮 `click()` ⇒ **零命令**。`UI-D11`：确认态下 `btn_moveUp` / `btn_moveDown` / `btn_clear` 三者 `isVisible()` **全假**且零命令；`CANCEL` 后三者恢复可见。 |
| L | `UI-L13`–`UI-L17` | 自动 | **过滤（§8.15）**。`UI-L13` 命中集：`setText("abc")` ⇒ 可见行数 = 按 `name` 子串、大小写不敏感算出的期望值，逐行文本断言；负例两条——① 大小写混写命中一致；② **同名不同路径**的两条同进同出（证明没有拿 `id` 的 Windows 折叠当匹配键）。`UI-L14` 切歌非对称：过滤态点命中行 ⇒ 命令口记录 `stop` → `setCurrentTrack(global)` → `play` **三条**且 `global` 是全局下标（不是行号）；过滤态触发 SDK 自动推进（`next`）⇒ 命令口**零** `selectTrack` / `setCurrentTrack`。`UI-L15` 空结果 + 提示档：全量非空 + 查询零命中 ⇒ `count() == 0`、`mEmptyHint` 可见且 `text() == "NO MATCHES"`、零命令；全量为空 + 任意查询 ⇒ `mEmptyHint` 仍是配置档两条之一，**逐字不等于** `NO MATCHES`。`UI-L16` 清空查询恢复：过滤后 `setText("")` ⇒ 全量重建、`currentRow == currentTrackIndex` 且该行居中、`mEmptyHint` 隐藏；**不恢复旧滚动偏移**。`UI-L17` 载体不变量：`mSearchEdit` 恒可见且 `y() + height() <= mListWidget->y()`；空文本 `setText("")` ⇒ `item(0)` 指针不变（不触发重建）；`Esc` 清空后同一断言。 |
| L | `UI-L18`–`UI-L20` | 自动 | **排序（§8.16）**。`UI-L18`：注入含 4 条的 `playlist`（构造大小写与同键对），点 `btn_sort` ⇒ 命令口记录 `setPlaylistOrder` **恰一次**、参数逐值等于稳定升序排列；重建后逐行文本断言；`btn_sort->text() == "SORT ASC"`；`trackCount()` 不变。`UI-L19`：再点一次 ⇒ 参数逐值等于稳定降序排列；**同键对（`a.flac` / `A.flac`）在两个方向下的相对序一致**（这条是该判据的全部意义：`reverse()` 实现会在这里红）；`text() == "SORT DESC"`；再点回到升序。`UI-L20`：`count < 2` ⇒ `btn_sort` 禁用且 `click()` 零命令；空列表同断言；`count == 2` 时可用。**SDK 半边**（`sdk_player_tests`）：`setPlaylistOrder` 的非法入参（长度不符 / 越界 / 重复下标）⇒ 零回调且列表不变；合法排列 ⇒ 恰一次 `onPlaylistChanged`，当前曲目下标变化时补一次 `onTrackChanged`，播放状态与位置不变。 |
| L | `UI-L21` | 自动 | **排序指示复位（§8.16 注，缺陷票 [#548](https://github.com/wt159/SoundBridge/issues/548)）**。注入 4 条（含同键对）⇒ 点 `btn_sort` 后 `text() == "SORT ASC"`；注入**空 `playlist`**（清空帧）⇒ `text() == "SORT"` 且按钮禁用；再注入**顺序不同的新列表**（扫描序）⇒ `text()` 仍为 `"SORT"`、按钮可用，点一次得 `"SORT ASC"`（复位到 `None`，**不是**接着上一轮降序），且 `setPlaylistOrder` 的参数是新列表上的稳定升序排列。反向变异：去掉空帧复位 ⇒ 红在空帧后 `text()` 的逐字断言。 |

- **落点**：11 条全部落在既有 `sdk_app_ui_tests`（第 15 个目标），**不新增 ctest 目标**（ADR [0017](../docs/adr/0017-app-ui-test-host-and-target-budget.md) 的一次性例外已用掉）、不改 `TIMEOUT`；`UI-L20` 的 SDK 半边落在 `sdk_player_tests`，**不另立判据条目**（引用既有目标的先例：`VOL` 行的 `MusicPlayerVolume` / `PcmGain`）。⇒ 判据计数 **114**（自动 101 / 半自动 10 / 人工 3）。
- **锚点**：**35 → 39**（§1.3 末四条）。`AppUiTests.cpp` 的 `kAnchors` 常量由执行票同步追加；落地前 `UI-A1` 必红，属预期（与 `mEmptyHint` 同批的处理方式）。
- **为什么 11 条都是自动**：没有一条需要人眼、人耳或真实文件——注入 `playlist` / 快照即可构造全部前置，判定值是命令口记录、`count()`、行文本、`text()`、`isVisible()` 与属性位。工具提示、像素色值、动画都不在本批判据内（§9.7.4 的「能红」由「禁用按钮 `click()` ⇒ 零命令」「`reverse()` ⇒ 同键序反转」两条变异直接承接）。
- **不新开编号区段**：过滤与排序作用于**主列表自身**（`L` 区）；重排与删除同属**列表编辑**（`D` 区，§9.1 已裁「不并入 `M` 区」——`M` 区判据多数作用于主列表，并入会误导）。⇒ 无新增区、`UI-A1` 的锚点集合是唯一新增的 A 类核对对象。
- **两条观测点禁令**：不得用 `model()->rowCount()` 与 `count()` 交叉验证（两者同源，`count()` 已是唯一量）；不得用 `viewport()->grab()` 采像素（offscreen 下取不到 QSS 背景，已由 [#466](https://github.com/wt159/SoundBridge/issues/466) 实测）。

**注记（2026-12-14，缺陷票 [#548](https://github.com/wt159/SoundBridge/issues/548)，来自地图 [#535](https://github.com/wt159/SoundBridge/issues/535) 的实现期复查）**：上表新增 **1 条**——`L` 区 `UI-L21`（**自动**，排序指示复位）。在册总数 **114 → 115**、自动 **101 → 102**，半自动 10 / 人工 3 不变；上方「11 条」「判据计数 114」两处为 [#535](https://github.com/wt159/SoundBridge/issues/535) 时点口径，原文保留。新增条目不引入锚点、不新增 ctest 目标、不动 `AppUiPorts` 四字段与 `SOUNDBRIDGE_ABI_VERSION`。

**注（2026-12-14，地图 [#549](https://github.com/wt159/SoundBridge/issues/549) / 裁决 [#551](https://github.com/wt159/SoundBridge/issues/551)）**：本批**不新增判据**——`UI-E6` 等量扩写为「十三个非 `Ok` 码的固定文案（9 条可达两两不同 + 4 条零上报共用 `PLAYBACK ERROR`，共 10 个不同串）」、`UI-E3` 同 id 扩一条 `PlayerNoCurrent` 不带 ` AT ` 的负例，id、分级与条数均不变。在册总数仍 **115**（自动 102 / 半自动 10 / 人工 3），锚点 39 不变；`UI-E6` 的 id 与分级不动，故上表无需改行。口径与机械守卫见 `doc/error-and-instrumentation-spec.md` §3。

### 9.7.3 环境与隔离

1. **offscreen 插件必须随测试 exe 部署**。2026-11-22 实测：把 `platforms/qoffscreen.dll` 拷到 exe 同目录后，`SoundBridge.exe` 才能在 `QT_QPA_PLATFORM=offscreen` 下建窗并写出 `render state=` 日志；缺它时进程停在 `Could not find the Qt platform plugin "offscreen"` 的致命对话框上，不返回、不写日志，`timeout` 只能看到退出码 `124`。`windeployqt` 的默认部署不含 offscreen，必须显式拷。
2. **`QMessageBox` 在 Windows + offscreen 下必崩**（栈 `QMessageBox::showEvent → qt_getWindowsSystemMenu`，插件未实现 `nativeInterface()` 得到空指针）；`app/mainwindow.cpp` 的错误路径正踩这条。任何会弹模态框的用例不得在 offscreen 下执行。
3. **QSettings 隔离**：测试 `main()` 先 `QSettings::setDefaultFormat(QSettings::IniFormat)`，再 `QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, <tmp>/pid-N)`。只有 `IniFormat` 下 `setPath` 才生效；Windows 默认的 `NativeFormat` 会写注册表。
4. **曲库与日志**：曲库走注入的临时目录；日志目录用 `sb_test::processId()` 派生，禁止固定名——这是 `ctest -j4` 的前提。
5. **字体**：offscreen 下 `QFontDatabase` 报 `Cannot find font directory`，`res.qrc` 的捆绑字体仍可加载；断言不得依赖像素宽度或文本像素度量。

### 9.7.4 纪律与「能红」

- 目标数 14 → 15 是**显式例外**，写进 `sdk/test/AGENTS.md` 的「CTest 分组与并行」、`sdk/test/CMakeLists.txt` 注释与本规格；后续任何新增目标仍需另开例外。
- 覆盖率分母不受影响：`scripts/coverage/run_linux.sh` 只 `lcov --extract` `sdk/**` 业务源（排除 `sdk/test`、`sdk/3rdparty`），app 源天然不进分母，33% 门禁与其语义不变；**不得把 `app/**` 加入 extract 列表**。
- 「能红」验证：每条新增用例至少做一次变异（改控件文本 / 勾选 / 命令名），确认断言失败，再 `git checkout HEAD -- <file>` 还原。无法变红的断言视为无效断言。

### 9.7.5 永久人工清单

| 判据 | 为什么不能自动 |
|---|---|
| `UI-E2`（弹窗字段与呈现） | Windows + offscreen 下 `QMessageBox` 必崩；文案由纯函数自动断言，弹窗呈现永久人工 |
| `UI-V3`（深色主题可读性） | 判据本身是「目测可读」，且明确不以特定色值为判据 |
| `UI-P4`（无 CJK 字体环境） | 需在无字体机器上跑，CI 无法稳定模拟 |
| `UI-LIB*` 的对话框呈现半边 | native `QFileDialog` 的外观与真实选择结果无法在 offscreen 下程序化驱动（静态入口模态阻塞；程序化点内建 Open 按钮会挂死）；文案与命令口已由 `UI-LIB*` 自动判据覆盖，呈现永久人工 |

### 9.7.6 落地状态（2026-11-22，执行票 [#257](https://github.com/wt159/SoundBridge/issues/257)）

§9.7 随 PR [#258](https://github.com/wt159/SoundBridge/pull/258)（merge `30fba6620`）落地，ADR [0016](../docs/adr/0016-app-ui-test-injection-seams.md) / [0017](../docs/adr/0017-app-ui-test-host-and-target-budget.md) 同批。以下为实现侧的口径，供后续维护对照：

1. **用例规模**：`app/tests/AppUiTests.cpp` 54 个测试函数（53 个判据函数 + `initTestCase` / 初始化 / 清理基建），覆盖 §9.7.2 的自动 50 条与半自动 4 条；人工 3 条（`UI-E2` 呈现半边、`UI-V3`、`UI-P4`）不写用例。
2. **测试缝**：`PlayerController::errorReasonText` / `composeErrorSubtitle` 由匿名命名空间函数上移为静态方法（生产行为等价），`MainWindow::buildErrorMessageBoxText` 承载 `UI-E2` 的文案半边；三者是唯一为可断言性新增的公开面。
3. **`AppUiPorts` 实为三字段**：除 `player` / `musicDirectory` 外多一个 `QObject *playerSignals`——`PlayerCommandPort` 本身不是 `QObject`，无法从接口指针交叉转型取信号面，`SLOT()` 信号连接需要 QObject 面，由注入方显式给出（详见 ADR 0016 追加注记）。
4. **`add_test` 的 PATH 烘焙**：用 `cmake -E env` 包装 `PATH`（3rdparty dist bin + Qt bin + 配置期 PATH）与 Linux `LD_LIBRARY_PATH`，与 `sdk/test` 的 `SDK_TEST_PATH` 同配方；缺它在 CI 上直接 `0xc0000135`。
5. **覆盖率门禁的构建依赖**：`sdk/test/CMakeLists.txt` 的 `coverage` 目标先于 `app/` 解析，`DEPENDS` 无法引用 `AppUiTests`，由 `app/CMakeLists.txt` 侧 `add_dependencies(coverage AppUiTests)` 补挂；分母与 33% 门禁不变。
6. **跨平台测试稳健性**：`QTest::mouseClick` 默认取控件几何中心，Linux runner 字体度量差异会让复选框点击脱靶；复选框类激活一律用 `QAbstractButton::click()`（几何无关）。
7. **「能红」取证**：四轮区域变异（S+L / T+E / P+V / F+VOL+M）加靶向补红，53 条判据函数每条至少红一次；变异经 `git checkout` 还原，工作树与基线逐字节一致。

### 9.7.7 列表编辑的落地状态（2026-11-22，执行票 [#269](https://github.com/wt159/SoundBridge/issues/269)）

`D` 区随本票落地，判据真源仍是 §9.7.2 的 `D` 行；以下是实现侧口径，供后续维护对照：

1. **用例规模**：`app/tests/AppUiTests.cpp` 的测试函数由 54 增至 62（判据函数 53 → 61，新增 `d1`–`d8`），进程内合计 63 例；仍进第 15 个目标 `sdk_app_ui_tests`，不新增 ctest 目标、不动 `TIMEOUT 120`。
2. **锚点集 19 → 23**：`btn_clear` / `mPanelConfirm` / `btn_confirmClear` / `btn_cancelClear` 均已在 §1.3 登记。确认条的提示文案是 `mPanelConfirm` 内**无 `objectName`** 的 `QLabel`——§1.3 不为它登记第二个名字，锚点集合比对（`UI-A1` 同精神）才不会多出一个未登记项。
3. **选中落点**：`MainWindow` 在下发 `removeTrack` **之前**记下删除行与删除后的预期条数，随后的全量重建只有「恰好少一条」才消费这对值（命令被 SDK 丢弃、或期间发生重扫时条数不匹配 ⇒ 锚点作废，不会被下一次重建劫持），换算成 `min(p, n-1)` 后同时交给主列表与面板；`PlaylistPopup::setTracks` 因此新增 `preferredRow` 参数（`-1` = 跟播放行），并把落点行 `EnsureVisible`，连删才看得见邻居。播放标记与加粗仍由 `kRolePlaying` 与播放下标决定，与 `currentRow` 解耦。
4. **`Delete` 的作用范围**：主列表侧只在焦点位于 `mListWidget`（或其 viewport）时生效——焦点在播放键 / 复选框 / 进度条上按 `Delete` 零命令，`d1` 一并断言。面板侧由 `QListWidget` 不处理该键、事件上抛到 `PlaylistPopup::keyPressEvent`；**无选中时也 `accept()`**——否则事件继续冒泡到 `MainWindow`，删掉的会是主列表那一行。
5. **确认只发一次**：`btn_confirmClear` 先 `hide()` 再 `emit`，隐藏后按钮不可能再被点到，`clearPlaylist()` 必然一条；关面板经 `hideEvent` 复位确认态，Esc / 点外 / 点条目 / 再点 `btn_menu` 四条路径共用它（`d5` 覆盖 CANCEL 与 Esc 两条）。
6. **「能红」取证**：四轮变异各红一次——禁用主列表 `Delete` 分支（`d1` / `d8` 红）、`CLEAR` 直接发命令（`d4` / `d6` 红）、去掉空列表关面板（`d7` 红）、面板删完顺手关闭（`d3` 红），每轮后 `git checkout HEAD -- <file>` 还原并复跑全绿。

### 9.7.8 切歌等待呈现的落地状态（2026-11-23，执行票 [#289](https://github.com/wt159/SoundBridge/issues/289)）

`UI-S9` / `UI-S10` 随本票落地，判据真源仍是 §9.7.2 的 `S` 行；以下是实现侧口径：

1. **用例规模**：测试函数 62 → 64（判据函数 61 → 63，新增 `s9` / `s10`），进程内合计 65 例；仍进第 15 个目标 `sdk_app_ui_tests`，不新增 ctest 目标、不动 `TIMEOUT 120`。
2. **计时器**：真实 `QTimer`（150 ms 单发，`MainWindow` 子对象）。不引假时钟——两侧断言留 90 ms 以上余量（60 ms / 260 ms），ci 时钟抖动不吃掉判据；代价是每用例约 500 ms，两个用例共约 1 s，总耗时仍在预算内。
3. **撤回信号**：`PlayerController` 新增 app 层内部 Qt 信号 `trackSwitchSettled()`（`onTrackChanged` 时发射，先于状态帧）；`FakeCommandPort` 加同签名信号 + `emitSwitchSettled()` 驱动。**不是**新增 SDK 回调——`PlayerCallbacks` 虚函数口零改动，与票面「ABI / 接口」条款一致。
4. **撤回三条路**：`trackSwitchSettled`（TC 反映，含同曲重播）；`handlePlayerError`（错误优先于已到达的状态，撤回后立即回写状态文案）；渲染帧发现空列表 / 无当前曲目（清空不产生 TC）。
5. **错误路径不弹窗**：`s10` 的 `emitError` 走 `autoSkip=true` 分支（只打日志），offscreen 安全（§9.7.3 纪律 2）。
6. **「能红」取证**：两个用例各含至少一条可红断言；删守卫启动 / 撤回分支后用例必红（见 #289 resolution）。

## 10. 界外

- SDK 公开契约与 `PlayerViewState` 结构调整（含删除 `artist` / `album` 死字段）。
- 收藏功能、播放列表面板、音量控制（含设备音量接口）。
- 打开文件/目录、拖放、曲库扫描策略与排序。
- 列表搜索、元数据编辑、封面加载（当前封面是固定资源）。
- 视觉重设计：像素级规范、配色体系、亮色主题、图标重绘。
- 键盘快捷键、Tab 顺序、屏幕阅读器支持。
- 多语言与 `tr()`。
- 自动化 UI 测试目标与 CI 改动（条件见 §9.5）。
- 空状态引导文案、首次使用引导、关于对话框。
- 打包、安装器、便携版路径策略。

**注（2026-11-21，地图 [#235](https://github.com/wt159/SoundBridge/issues/235)）**：上列条目保留时点原文，其中三条已被本图显式覆盖——

1. **「收藏功能」「播放列表面板」「音量控制」**已转正，范围见 §8.4–§8.6。仍未纳入的部分：收藏夹列表/筛选/排序、面板的增删重排、**设备音量接口**（SDL2 无设备级音量，ADR [0013](../docs/adr/0013-software-volume-gain.md) 裁决不做）。
2. **「SDK 公开契约」被覆盖一次**：`TrackInfo` 新增派生键 `id`（ADR [0014](../docs/adr/0014-track-identity-and-favorites-ownership.md)），`Player` 新增 `setVolume` / `volume` / `setMuted` / `muted` 四个方法（ADR [0013](../docs/adr/0013-software-volume-gain.md)），`SOUNDBRIDGE_ABI_VERSION` 1 → 2。此覆盖是**定向的**：除这两处外，「不在本图内改动 SDK 公开契约」仍然有效。
3. 其余条目（打开文件/目录、拖放、曲库扫描、搜索、元数据、封面、视觉重设计、快捷键、多语言、自动化 UI 测试、空状态、打包）一律不动。

**注（2026-11-22，地图 [#260](https://github.com/wt159/SoundBridge/issues/260)）**：本图对上列条目的解除是**定向**的，其余一字不动——

1. **「SDK 公开契约」被覆盖第三次**：`Player` 新增 `addTrack` / `removeTrack` / `clearPlaylist` 三个方法（ADR [0018](../docs/adr/0018-playlist-edit-contract.md)）。`PlayerCallbacks` 与 `TrackInfo` 的字段一字未动，`SOUNDBRIDGE_ABI_VERSION` **保持 2**——新增非虚成员函数不改对象布局、不改 vtable（`Player` 无虚成员）、不改任何既有符号的修饰名。app 侧 `PlayerCommandPort` 17 → **19**（`addTrack` 没有 UI 入口，不进端口）。
2. **「播放列表面板」的「增删」被覆盖一半**：删除单条与清空纳入（§8.9），**重排、搜索、拖放、多选仍属界外**。
3. 其余条目一律不动，其中「打开文件/目录」仍是界外——这正是 `addTrack` 只有 SDK 面、没有 UI 入口的原因（`QFileDialog` 是 `QDialog`，被 ADR 0015 否决）。列表跨启动持久化同样不动。

**注（2026-11-30，地图 [#374](https://github.com/wt159/SoundBridge/issues/374)）**：本图对上列条目的解除是**定向**的，其余一字不动——

1. **「打开文件/目录、拖放、曲库扫描策略与排序」按能力拆解**：「打开文件/目录」（`btn_addFiles` / `btn_addDir`）、「外部文件与目录拖入」、「曲库扫描策略」中的**根配置与重扫**已转正，范围见 §8.10。**仍在界外**：排序（含排序 UI 与排序规则）、曲库多根管理、扫描进度/完成提示、播放列表内部拖放重排、从应用内向外拖出。
2. **「SDK 公开契约」本图零改动**：`Player::addTrack` 早已存在（ADR [0018](../docs/adr/0018-playlist-edit-contract.md)），本图只把它接进 `PlayerCommandPort`（app 层接缝，19 → 20）；`SOUNDBRIDGE_ABI_VERSION` 保持 2。ADR [0015](../docs/adr/0015-popup-base-and-list-mask-removal.md) 的适用边界由追加注记澄清（模态文件选择不属浮层范畴），ADR 0015 本身未修订。
3. **「键盘快捷键」仍属界外**：`btn_add` 系列只有鼠标路径，未配快捷键。
4. **「打包、安装器、便携版路径策略」仍属界外**：本图只改**运行期根解析**（两级默认探测），未改打包脚本。
5. 其余条目（列表搜索、元数据编辑、封面、视觉重设计、多语言、自动化 UI 测试目标与 CI、空状态引导）一律不动。

**注（2026-12-02，地图 [#390](https://github.com/wt159/SoundBridge/issues/390)）**：本图对上列条目的解除是**定向**的，其余一字不动——

1. **「打包、安装器、便携版路径策略」整条解除**。契约落点 = 新建 [`distribution-spec.md`](distribution-spec.md)（版本 / 依赖集 / 形态 / 安装器 / 许可随包 / 发布流水线，含 `PKG-A1`–`A13` 与 `PKG-M1`–`M8`），配 ADR [0023](../docs/adr/0023-version-source-and-tag-mirror.md) / [0024](../docs/adr/0024-distribution-shape-and-runtime-state.md)。本文不复制其内容，只在上文四处挂指针注记。
2. **解除的是「交付面」**，不是 UI 面：本文既有的锚点、文案、键表、启动顺序、判据零改动；形态带来的行为补充（便携态 ini、安装态不探测、日志兜底）已在 §6.1 / §6.3 / §8.10 / §9.2 挂注记。
3. **仍在界外**：应用图标（仓库零 `.ico`）、代码签名与 SmartScreen 处理、自动更新与更新服务端、文件关联、依赖静态链接、Linux 分发形态升级与 macOS。逐项登记在 `distribution-spec.md` §9。
4. **另有一道图外闸门**：[#401](https://github.com/wt159/SoundBridge/issues/401)（`app/mainwindow.{h,cpp}` 的第三方 `All rights reserved` 头）关闭前禁止创建任何公开 Release。它不属于本规格的条款，但它是发布的前置。
5. 其余条目（SDK 公开契约、视觉重设计、快捷键与 Tab 顺序、列表搜索/排序/重排、元数据编辑、封面、多语言、空状态引导、关于对话框）一律不动。

**注（2026-12-06，地图 [#417](https://github.com/wt159/SoundBridge/issues/417)）**：本图对上列条目的解除是**定向**的，其余一字不动——

1. **「网络音频源（URL）的 app 侧入口」已转正**，范围见 §8.11 与 §8.10 拖放注记。依据是 [`network-audio-source-spec.md`](network-audio-source-spec.md) §1 界外中的「app UI 实现」一条——该图（[#118](https://github.com/wt159/SoundBridge/issues/118)）只做到 SDK 数据源层，app 侧入口由本图承接。
2. **仍在界外**：`https://` / TLS（构建无 OpenSSL/GnuTLS）、DASH（P4）、直播视觉指示（徽标 / 动画）、ABR 多码率、流内元数据（`StreamTitle`）、URL 的收藏与持久化、公网 URL 进 CI 门禁或产品默认列表。
3. **「SDK 公开契约」本图零改动**：`SOUNDBRIDGE_ABI_VERSION` 保持 2，`PlayerCommandPort` 保持 20 个方法（URL 与本地文件共用 `addTrack`），`AppUiPorts` 保持四字段。
4. 其余条目（视觉重设计、快捷键、搜索/排序/重排、元数据编辑、封面、多语言、空状态引导）一律不动。

**注（2026-12-06，地图 [#427](https://github.com/wt159/SoundBridge/issues/427) / 执行票 [#438](https://github.com/wt159/SoundBridge/issues/438)）**：本图对上列条目的解除是**定向**的，其余一字不动——

1. **「歌词显示」不在上列任何一条里，属未登记能力**（原文第 5 条与第 9 条只覆盖「封面」「空状态引导」），本次按 §1.5 流程登记为新能力，范围见 §8.12。只解除**本地同目录 `.lrc`** 一条路径。
2. **仍在界外**：内嵌歌词 tag 的逐格式实现（五类容器各需新增读取代码）、网络歌词（`https://` 本构建不可用）、逐字 karaoke 对齐、歌词编辑、歌词偏移快捷键。**「SDK 公开契约」本图零改动**——`TrackInfo` 字段未动、`PlayerCommandPort` 保持 20 个方法、`AppUiPorts` 保持四字段、`SOUNDBRIDGE_ABI_VERSION` 保持 2。
3. **「封面」一条按新语义读**：原句「封面加载（当前封面是固定资源）」仍成立且仍属界外——本次不是加载封面，而是**封面位让给歌词**（§7 更正六）；`:/images/cd.png` 保留在 qrc 内但不再显示。
4. **「空状态引导文案」仍属界外**：`NO LYRICS` 是**状态标识**（与 `IDLE` 同档），不带操作引导、不带按钮、不带下一步建议。
5. 其余条目（视觉重设计、快捷键、列表搜索/排序/重排、元数据编辑、多语言）一律不动。

**注（2026-12-13，地图 [#535](https://github.com/wt159/SoundBridge/issues/535) / 裁决 [#537](https://github.com/wt159/SoundBridge/issues/537) / [#538](https://github.com/wt159/SoundBridge/issues/538) / [#539](https://github.com/wt159/SoundBridge/issues/539) / [#540](https://github.com/wt159/SoundBridge/issues/540) / [#541](https://github.com/wt159/SoundBridge/issues/541) / [#542](https://github.com/wt159/SoundBridge/issues/542)）**：本图对上列条目的解除是**定向**的，其余一字不动——

1. **「列表搜索」整条解除**（§8.15）：主列表按 `name` 子串、大小写不敏感过滤；面板**不参与过滤**（刻意单向不同构，§8.6 注）。**仍在界外**：模糊 / 拼音 / 音形归一、多字段检索（目录、艺术家、专辑）、检索历史与持久化、面板侧搜索、命中计数与高亮。
2. **「SDK 公开契约」第四次被覆盖**：`Player` 新增两个**非虚**成员 `void moveTrack(int from, int to)` 与 `void setPlaylistOrder(const std::vector<int> &order)`（§4.5），`PlayerCommandPort` **20 → 22**，`SOUNDBRIDGE_ABI_VERSION` **保持 2**——`Player` 无虚成员、析构非虚、只有 `std::unique_ptr<Impl>` 一个数据成员 ⇒ 新增非虚成员不改对象布局、vtable 与既有符号修饰名；`PlayerCallbacks` 与 `TrackInfo` **一字未动**。
   - **显式记账（本条必须留）**：[#538](https://github.com/wt159/SoundBridge/issues/538) 否决 `setPlaylistOrder` 的理由是「把『唯一真源』掏空成『app 说啥是啥』」，那针对的是**任意列表替换**。[#539](https://github.com/wt159/SoundBridge/issues/539) 把入参**结构性收窄**为「现有下标的排列」（长度 == `trackCount()`、每下标恰一次，否则静默丢弃）后，「SDK 只抄写 app 的顺序」不再成立——SDK 仍持有「有哪些曲目、曲目是什么」，只能改顺序。这是本图唯一一处**推翻既有裁决**，不作登记会被读成「规格自相矛盾」。
   - `sortTracks(key, ascending)` **仍然否决**（#538 的这条否决成立）：姓名比较规则不下沉 SDK，排序计算留在 app。
3. **「播放列表面板」的「重排」解除一半**：只增「上移一行 / 下移一行」两条**按钮命令**（§8.14），解除的是 §8.6「不做」中的「重排」一格。**不增**拖放、快捷键、菜单项、多选、批量移动；「拖放」与「多选」仍在界外。
4. **「曲库扫描策略与排序」的「排序」解除两格**：排序 UI（`btn_sort` 三态，§8.16）与排序规则（只有 `name`、码点序 + `toCaseFolded`、稳定、降序取反）。**仍在界外**：目录键 / 时长键 / 复合键 / 多级排序、自然序（`Track 10` < `Track 2` 已登记为已知代价）、排序持久化与自动重放。**扫描策略本身（根配置 / 重扫）的既有边界不变**。
5. **「键盘快捷键」仍属界外**：本图未注册任何 `QShortcut`、未新增全局快捷键。`Esc` 清空查询与方向键定位都走既有上抛管道（§8.9 / §8.15），不是快捷键；§10 第 9 条（空状态引导）**同样不解除**——`NO MATCHES` 是状态标识（与 `IDLE` / `NO LYRICS` 同档），不带动作指向。
6. **「拖放」「播放列表内部拖放重排」仍属界外**：§8.10 的「仍在界外：…播放列表内部拖放重排」原句继续为真（本图的入口不是拖放，见 §8.14 的否决记录）。
7. 其余条目（视觉重设计、元数据编辑、封面、多语言、关于对话框、自动化 UI 测试目标与 CI、打包）一律不动。

**注（2026-12-20，地图 [#652](https://github.com/wt159/SoundBridge/issues/652) / 裁决 [#655](https://github.com/wt159/SoundBridge/issues/655) / [#656](https://github.com/wt159/SoundBridge/issues/656) / [#657](https://github.com/wt159/SoundBridge/issues/657) / [#658](https://github.com/wt159/SoundBridge/issues/658) / 执行票 [#659](https://github.com/wt159/SoundBridge/issues/659)）**：本图对上列条目的解除是**定向**的，其余一字不动——

1. **「内嵌 tag」界外项定向解除至文本歌词标签逐格式实现**：§8.12「不做」中的内嵌 tag 解除范围为 P1 五格式的**文本歌词标签读取 + 统一归一 + 只读查询暴露**（mp3 `USLT`、flac `VORBIS_COMMENT` 的 `LYRICS` / `UNSYNCEDLYRICS`、m4a `©lyr`、ape `Lyrics`、asf / wma `WM/Lyrics` 与 `lyrics*` 键族，键表与回退见 §8.12 注记）。**仍在界外**：`SYLT` / `SLT`（时间轴同步歌词）、ID3v2.2 `ULT`、ASF 手写回退路径解析、共享 `MKVExtractor` 的 `.w64` / `.au` / `.nsp` / `.amr`、网络源内嵌歌词、P2 其余容器。
2. **「SDK 公开契约」第五次定向覆盖**：仅 `Player` 新增一个**非虚**只读成员 `std::string trackLyrics(int index) const`（契约见 [`player-state-contract.md`](player-state-contract.md) §4.6）；`ExtractorHelper` 增一个内部虚方法 `getLyrics()`（非公开面，仅五个提取器 override，不随 SDK 头发布）。`SOUNDBRIDGE_ABI_VERSION` **保持 2**；`TrackInfo` / `PlayerCallbacks` / `PlayerCommandPort`（22）/ `AppUiPorts`（四字段）**均不动**。`PlayerViewState` 增 `embeddedLyrics` 一个字段属 app 内部接缝（#658），不计入 SDK 公开契约。
3. 其余条目（视觉重设计、元数据编辑、封面、多语言、关于对话框、自动化 UI 测试目标与 CI、打包）一律不动。

**注（2026-12-20，执行票 [#660](https://github.com/wt159/SoundBridge/issues/660)）**：上条第 1 点的「P2 其余容器」按执行票 #660 定向解除为 ogg / mkv / mka / opus / aiff / aif / wav 的文本歌词标签读取（键表、回退与忽略规则见 §8.12 P2 注记），沿用 P1 的统一归一 / 只读查询 / 不合并口径。**仍在界外**：共享 `MKVExtractor` 的 `.w64` / `.au` / `.nsp` / `.amr`（恒空串）、网络源内嵌歌词、`SYLT` / `SLT`（时间轴同步歌词）、ID3v2.2 `ULT`、ASF 手写回退路径解析。**SDK 公开契约零改动**（`trackLyrics` 已在前条新增）：`SOUNDBRIDGE_ABI_VERSION` 保持 2，`TrackInfo` / `PlayerCallbacks` / `PlayerCommandPort`（22）/ `AppUiPorts`（四字段）均不动；不新增判据条目 / 锚点 / ctest 目标，不新建 ADR。`ExtractorHelper::getLyrics()` 由 P1 五格式扩至 P1+P2 共 9 个提取器 override（内部方法，非公开面；P1 注记中的「仅五个提取器 override」为时点原文保留）。

**注（2026-12-22，内部重构，无对外行为变化）**：内嵌文本歌词的收尾收拢到提取器基类 `ExtractorHelper`——公共层持有一份 `lyrics_tag::Collector`（`lyricsCollector()`）与收尾后的最终文本，`finishLyrics(m_dataSource)` 统一落 `m_lyrics` 并在最终为空且曾拒绝时发唯一一条 `lyrics rejected` `LOGW`；`getLyrics()` 改为基类默认实现返回该文本。上一注「P1+P2 共 9 个提取器 override」「各自缓存」为时点原文保留：现由 9 个格式在 init 期只投候选，不再各自 override `getLyrics()` 或各存 `m_lyrics`；各容器读取 / 归一 / 回退规则与空串边界（含 ASF 手写回退、`.w64`/`.au`/`.nsp`/`.amr`、网络源）全部不变，`SOUNDBRIDGE_ABI_VERSION` 仍 2，判据 / 锚点 / ctest 目标数不变。

**注（2026-12-22，内部重构，无对外行为变化）**：SDK 只读面新增 `soundbridge::TrackRecord` 与 `Player::trackRecord(int)` / `Player::trackRecords()`（契约见 [`player-state-contract.md`](player-state-contract.md) §4.7，非虚只读、发布点快照，`SOUNDBRIDGE_ABI_VERSION` 保持 2、`TrackInfo` / `PlayerCallbacks` 一字未动）；`PlayerController::onPlaylistChanged` 由逐首回查 `trackDuration` / `trackDirectory` 与列表尾回查 `trackLyrics` 改为一次 `trackRecords()` 遍历组装视图，`PlayerViewState` 字段、可见结果、判据 / 锚点 / ctest 目标数均不变。

**注（2026-12-22，内部重构，无对外行为变化）**：视图状态派生字段（`title` / `formattedDuration` / `formattedPosition`）收拢到 `app/viewstate.{h,cpp}` 的 `deriveViewState(PlayerViewState&)`——只读 `playlist` / `currentTrackIndex` / `durationMs` / `positionMs` 等原始事实，唯一算式由 `PlayerController::publishViewState()` 与测试注入 `inject()` 共用；`AppUiTests` 删除 25 处手填派生串，改由 `inject()` 先派生再渲染，并新增 `v12_view_state_derivation_pure` 纯断言（不新增判据条目）。`PlayerViewState` / `PlayerCommandPort`（22）/ `AppUiPorts`（四字段）/ `SOUNDBRIDGE_ABI_VERSION` 2 / 锚点 39 / ctest 15 目标均不变；`AppUiTests` 的 `l4` 标题期望随派生由手填缺省 `—` 改为 `Row 0`（与生产一致），其余视图判据不变。

**注（2026-12-22，内部重构，无对外行为变化）**：歌词加载逻辑从 `MainWindow::updateLyrics` 收拢到 `app/lyricssession.{h,cpp}` 的 `LyricsSession`——身份键 + 内嵌原文重载判定、同目录 `.lrc` 定位、文件读取（可注入 seam）、UTF-8 BOM 剥离、`.lrc` 优先 / 内嵌兜底 / 不合并与 `Empty` / `NoLyrics` / `Lines` 三态结果都在会话里；`MainWindow` 删除 `mLyricsTrackId` / `mLyricsEmbedded` 两个缓存字段，只把结果交给 `LyricsView` 并保留原日志（`lyrics open failed` / `lyrics none` / `lyrics loaded`）。来源优先级、NO LYRICS 判据与 `UI-LYR12` 不变；模型的优先级 / BOM / 重载可纯断言（`AppUiTests` 增 `lyr13_lyrics_session_pure_priority_bom_reload`，不新增判据条目）。`PlayerViewState` / `PlayerCommandPort`（22）/ `AppUiPorts`（四字段）/ `SOUNDBRIDGE_ABI_VERSION` 2 / 锚点 39 / ctest 15 目标均不变。

**注（2026-12-22，内部重构，无对外行为变化）**：subtitle 文案状态收拢到纯状态 `app/subtitlestate.{h,cpp}` 的 `SubtitleState`——事件（开始切歌 / 超窗 / 切换落地 / 渲染帧 / 错误 / 常驻提示 / 清除）输入、输出此刻唯一应显示的文案，优先级 `SWITCHING` > 常驻提示 > 状态 / 错误文案；`MainWindow` 删除 `mSwitchingActive` / `mSwitchFromIndex`（只写不读）/ `mFilesIgnoredText` / `mFilesIgnoredActive` 四个字段与三处直写 `mNowPlayingSubtitle`，只在模型输出变化时写 label。150 ms `QTimer` 与超窗事件仍留窗口，模型的迟滞 / 撤回 / 优先级可无时钟断言（`AppUiTests` 增 `s13_subtitle_state_pure_events_and_priority`，不新增判据条目）。判据 `UI-S9` / `UI-S10` 与既有行为不变（命令提交清常驻提示并重启迟滞、超窗上屏 `SWITCHING`、TC / 空帧撤回、错误清常驻提示并撤回守卫且错误文案立即上屏）；常驻提示在显式命令到达时即刻让位（与 §5.2 注记 2 一致，不再残留到下一帧）。`PlayerViewState` / `PlayerCommandPort`（22）/ `AppUiPorts`（四字段）/ `SOUNDBRIDGE_ABI_VERSION` 2 / 锚点 39 / ctest 15 目标均不变。

## 11. 变更记录

- 2026-11-21：定稿。地图 [#216](https://github.com/wt159/SoundBridge/issues/216) 收口；规格与 ADR 0012 同时落地。既有 SDK 规格零改动，`player-state-contract.md` 只加一行纯新增指针。
- 2026-11-21（落地核对）：收窄 `UI-V2` 的通过条件为「默认 1200×720 无裁切」，把 960×540 的布局重排登记为已知缺口（[#228](https://github.com/wt159/SoundBridge/issues/228)）；冒烟步骤 11 同步改为记录现状。
- 2026-11-21（执行落地）：锚点、样式表、占位控件由 PR [#229](https://github.com/wt159/SoundBridge/pull/229) 落地；§9.6 追加落地更新，`UI-V2` / `UI-P6` 仍为 #228。
- 2026-11-21（收口后审计）：补测客户端 `1100×720` 推翻 §6.2「小于 `1200×720` 必裁切」的外推，追加更正；`UI-V8` 的「高度 0」与 `setMinimumHeight(50)` 矛盾，追加更正二；§9.6 注明三处时点文字与落地更新的关系。
- 2026-11-21（[#228](https://github.com/wt159/SoundBridge/issues/228) 落地）：重排最小尺寸布局，`960×540` 恢复为可兑现承诺；§6.2 / §7 / §9.3 / §9.6 各追加时点注记，既有表格单元格与正文未改。
- 2026-11-21（地图 [#235](https://github.com/wt159/SoundBridge/issues/235) 转正）：收藏 / 音量 / 播放列表面板三控件转正。§1.1 增「本地偏好」第四条真相源；§1.3 增 5 个锚点并注明 `mListMask` 作废；§1.4 增控件文案；§6.1 增 3 个键并把命名区扩为 `window` / `playback` / `library`；§7 增 `UI-V9` / `UI-V10` 与更正四；§8 增 §8.4–§8.8；§9 增 `F` / `M` / `VOL` 三个编号区、6 条 A 类核对与 5 步冒烟；§10 注明三条界外被覆盖。ADR [0013](../docs/adr/0013-software-volume-gain.md) / [0014](../docs/adr/0014-track-identity-and-favorites-ownership.md) / [0015](../docs/adr/0015-popup-base-and-list-mask-removal.md) 同批落地。
- 2026-11-21（地图 [#235](https://github.com/wt159/SoundBridge/issues/235) 定稿前修正）：`UI-VOL2` 原文的「非 S16 格式不被误改」与 ADR 0013 的格式分派表自相矛盾——S32 / FLT32 / U8 / S8 是**要改**的，只有未识别格式才直通。改为逐格式表述，§8.5 补一条采样格式说明，§9.2 的 `UI-A11` / `UI-A12` 两行同步补上新增用例类别。因规格与实现同批交付、本节尚未合入 `master`，此处直接改单元格而不是挂更正注记。
- 2026-11-21（地图 [#235](https://github.com/wt159/SoundBridge/issues/235) 收口后审计）：§8 标题改为「占位控件与转正控件」并加读法导语——原标题覆盖不了 §8.4–§8.8。`UI-A7` 补「读取侧丢空串 / 悬挂条目保留」、`UI-A8` 补「钳制后回写修正值 / 类型错误取默认 100」、`UI-A11` / `UI-A12` 由类别枚举改为「套件 + 例数 + 逐例要点」：原写法是局部枚举，会被读成完整清单（#242 / #243 的裁定里有、核对清单里看不见的条目据此补齐）。
- 2026-11-22（地图 [#248](https://github.com/wt159/SoundBridge/issues/248) 执行票 [#257](https://github.com/wt159/SoundBridge/issues/257) 落地）：§9.7 全量判据自动化随 PR [#258](https://github.com/wt159/SoundBridge/pull/258) 落地（54 个测试函数、第 15 个目标 `sdk_app_ui_tests`，双端 CI 绿）。§9.7.2 追加注记登记 `S` 行判别式与判据表 `UI-S6` 行的矛盾及实取口径；新增 §9.7.6 落地状态。既有行一字未改。
- 2026-11-22（地图 [#260](https://github.com/wt159/SoundBridge/issues/260) 执行票 [#269](https://github.com/wt159/SoundBridge/issues/269) 落地）：`D` 区 8 条判据 + `UI-A13` + 冒烟 18–20 + §8.9 + §9.7.7；测试函数 54 → 62，锚点 19 → 23。
- 2026-11-23（地图 [#285](https://github.com/wt159/SoundBridge/issues/285) 执行票 [#289](https://github.com/wt159/SoundBridge/issues/289) 落地）：新增 §2.7「切歌等待的呈现」与判据 `UI-S9` / `UI-S10`；§9.3 加冒烟步骤 21（SSD 快路径不闪烁，人工）；§9.7.2 加注记（65 → 67，自动 58 → 60）；§9.7.8 落地状态。在册 65 条时点计数照旧，测试函数 62 → 64，不新增锚点与 ctest 目标。
- 2026-11-22（地图 [#260](https://github.com/wt159/SoundBridge/issues/260) 收口）：新增播放列表编辑能力（删除单条 / 清空）。§1.3 增 4 个锚点（`btn_clear` / `mPanelConfirm` / `btn_confirmClear` / `btn_cancelClear`）；§1.4 增编辑文案；§2.5 增「运行期删空」注；§8.6 增注说明「不做」中的增删清空已部分解除；新增 §8.9（入口、选中落点、确认条三态、空列表不变量、与 `GLOSSARY.md` 的冲突登记）；§9.1 增 `D` 区，§9.2 增 `UI-A13`，§9.3 增步骤 18–20，§9.7.2 增 `D` 行与计数注记（57 → 65，自动 50 → 58）；§10 增定向解除注记。ADR [0018](../docs/adr/0018-playlist-edit-contract.md) 同批落地。既有行一字未改。
- 2026-11-25（[地图：扫描不阻塞控制面](https://github.com/wt159/SoundBridge/issues/313) 收口，ADR [0021](../docs/adr/0021-scan-thread-model-and-handle-budget.md)）：§8.6 与「扫描顺序即列表顺序」两处既有承诺**不变**——扫描改为专用线程后仍按扫描顺序增量插入（串行产出 + 按到达序插入，ADR 0021 决策 3），不需要重排机制。扫描期**不新增任何可见提示或控件**：不给 subtitle 加「扫描中」，列表逐步变长即唯一可见性；`PlayerState` 不新增状态位。
- 2026-11-28（地图 [#325](https://github.com/wt159/SoundBridge/issues/325) 收口，ADR [0022](../docs/adr/0022-random-shuffle-bag.md)）：§4.2 补一条「显式导航恒顺序、`Random` 下 `next()` / `previous()` 恒为 ±1」；§4.4 补一行注记（随机只覆盖段末自动前进，tooltip 仍是唯一可见表达）。既有行一字未改。

- 2026-11-30（地图 [#374](https://github.com/wt159/SoundBridge/issues/374) 收口）：曲库入口与文件接入。§1.3 增 5 个锚点（`btn_add` / `mAddPopup` / `btn_addFiles` / `btn_addDir` / `btn_rescan`）；§1.4 增四条入口文案；§3.5 增两层来源注记；§5.2 增「显式失败 vs 批量汇总」判别键与剔除汇总档；§6.1 增 `library/music_root` 行与写入档位注记；§6.3 启动顺序第 4 步注记；§8.7 浮层数注记；新增 §8.10（两层模型 / 入口 / 打开文件 / 换根与重扫 / 拖放 / 测试接缝 / 已知代价）；§9.1 增 `LIB` 区，§9.2 增 `UI-A14`–`UI-A18` 与 `UI-A13` 收窄注记，§9.3 增步骤 22–25，§9.7.1 端口 19 → 20 与 `AppUiPorts` 四字段注记，§9.7.2 增 `LIB` 行与计数注记（67 → 78，自动 60 → 70），§9.7.5 增对话框呈现人工项，§10 增定向解除注记。ADR [0015](../docs/adr/0015-popup-base-and-list-mask-removal.md) / [0016](../docs/adr/0016-app-ui-test-injection-seams.md) 各追加注记。本图零代码。
- 2026-12-02（地图 [#390](https://github.com/wt159/SoundBridge/issues/390) 收口）：Windows 分发契约另立 [`distribution-spec.md`](distribution-spec.md)。本文文首加一行增补，§6.1 / §6.3 / §8.10 / §9.2 各追加指针注记（便携态 ini、安装态不探测、日志兜底、`UI-A14` 收窄），§10 追加定向解除注记。**既有行一字未改，在册判据总数不变，零代码**。ADR [0023](../docs/adr/0023-version-source-and-tag-mirror.md) / [0024](../docs/adr/0024-distribution-shape-and-runtime-state.md) 同批落地。
- 2026-12-06（地图 [#417](https://github.com/wt159/SoundBridge/issues/417) 收口）：app 侧网络音频源入口。§1.3 增 5 个锚点（`btn_addUrl` / `mUrlPopup` / `mUrlEdit` / `btn_urlConfirm` / `btn_urlCancel`）；§1.4 增网络音频源入口文案（`Open URL` / `OPEN` / `CANCEL`）；§5.2 增两条 UI 侧拒绝档；§8.7 浮层数注记（三 → 四）；§8.10 拖放表下增时点注记（`http://` 放行，`https://` / `.mpd` 仍整批拒绝）；新增 §8.11（入口 / 提交与校验 / 能力边界与呈现 / 已知代价 / 判据）；§9.3 增步骤 26–27；§9.7.1 增「不新增注入缝」注记；§9.7.2 增 `LIB` 行与计数注记（78 → 84，自动 70 → 76）；§10 增定向解除注记。ADR 无新增、无修订（ADR 0015 不豁免、ADR 0016 不改）。**既有行一字未改，零代码**，执行走图外票。
- 2026-12-06（裁决 [#431](https://github.com/wt159/SoundBridge/issues/431)，地图 [#427](https://github.com/wt159/SoundBridge/issues/427) 首个裁决）：列表行三态通道分离与样式收敛。§3.1 增 `toolTip` 注记（截断时以同一条目文本原文作提示，不改写、不带路径）；§3.2 增「三态通道分离」注记（hover / 选中 / 播放中各自独占通道，文本色不承载状态，背景三档压缩为两档，常量改为 `kRowHoverBg` / `kRowSelectedBg` / `kRowPlayingBar`）；§7 增更正五（`UI-V4` 改判通道三元组 `(背景, 竖条, 字重)`、`UI-V2` 滚动条半边口径不变、`UI-V6` 扩为含运行期 `setStyleSheet`）；§9.7.2 增 `UI-V4` 口径注记。**既有行一字未改，在册判据总数 84 不变，零代码**，执行走图外票。
- 2026-12-06（裁决 [#430](https://github.com/wt159/SoundBridge/issues/430)，地图 [#427](https://github.com/wt159/SoundBridge/issues/427) 第二个裁决）：`TrackInfo.name` 形态变更。§3.1 增注记（最初三条的第二、三条收窄：`name` = 基名 + 最后一个扩展名、不含目录、分隔符统一 `/`；UI 仍原样显示不解析；登记「跨目录同名不可辨」残余风险）；§3.6 增 `UI-L1` 口径注记（「含相对路径形态」半边作废，改为「基名 + 扩展名，不含目录」）。**`TrackInfo` 字段与 `SOUNDBRIDGE_ABI_VERSION` 保持 2，公开面零改动**；既有行一字未改，在册判据总数 84 不变，零代码，执行走图外票。
- 2026-12-06（执行票 [#438](https://github.com/wt159/SoundBridge/issues/438)，地图 [#427](https://github.com/wt159/SoundBridge/issues/427)）：本地 `.lrc` 歌词显示。§1.3 增 1 个锚点（`mLyricsView`）；§1.4 增歌词文案（`NO LYRICS`，无曲目时不显示文案）；§7 增更正六（`UI-V1` 右栏首项由「封面」改为「歌词」，封面位既有几何与 `UI-V2` 口径不变）；新增 §8.12（数据来源 / 解析口径 / 呈现与状态 / 不做 / 判据）；§9.7.2 增 `LYR` 区 7 条与计数注记（84 → 91，自动 76 → 80，半自动 5 → 8）；§10 增定向解除注记。**零 SDK 改动**：`TrackInfo` / `PlayerCallbacks` / `SOUNDBRIDGE_ABI_VERSION` 2 / `PlayerCommandPort` 20 / `AppUiPorts` 四字段全部不动；不新增 ctest 目标、不改 `TIMEOUT`。取证快照归档进 `docs/research/lyrics-and-position-channel-facts.md`。
- 2026-12-06（裁决 [#439](https://github.com/wt159/SoundBridge/issues/439)，地图 [#427](https://github.com/wt159/SoundBridge/issues/427) 第三个裁决）：位置通道形态。§2.4 增注记（裁定**保持单帧**、不拆窄信号、不改 `playlist` / `trackIds` 为共享只读；附 4×2 实测成本表与三条依据；固定两条不变量；给出量化重开条件）；§8.12 增指针注记（本节「是否换窄信号」一问已由上注记结案）；§9.7.2 增 `S` 区 `UI-S11` 与计数注记（91 → 92，自动 80 → 81）。**零代码、零 SDK 改动**：`PlayerViewState` 字段与类型不变、`PlayerCommandPort` 保持 20 个方法、`AppUiPorts` 四字段、`SOUNDBRIDGE_ABI_VERSION` 保持 2；不新增 ctest 目标、不新增锚点。地图明示「仅在裁决为『必须新开通道』时才建 ADR」，故本次**不新建 ADR**（ADR [0012](../docs/adr/0012-app-ui-contract.md) 未修订）。
- 2026-12-10（地图 [#442](https://github.com/wt159/SoundBridge/issues/442) / 执行票 [#445](https://github.com/wt159/SoundBridge/issues/445)，裁决 [#444](https://github.com/wt159/SoundBridge/issues/444)）：列表时长槽与按条时长查询。§3.1 增两条注记（时长槽：行尾右对齐、恒定宽度、`durationMs == 0` 渲染 `--:--`、时长口径复用 `formatTime`、槽不承载行状态；`toolTip` 两行化，第二行**只放时长、不切扩展名**）；新增 §3.7「行内布局」（单行 / 分区 / 槽宽按字体量测 / 恒定槽 / 名称区变窄的代价登记）；§8.6 增注（面板同步同一槽与同一口径、共用绘制单元但装饰各自不变、§8.9 的「不加控件或装饰」读作「不加编辑入口」）；§9.7.2 增 `UI-S12`、`UI-L8`–`UI-L9`、`UI-M6` 与计数注记（92 → 96，自动 81 → 85）；[`player-state-contract.md`](player-state-contract.md) 增 §4.3（按条时长查询 / 发布点快照 / 可在回调内调用）。**ABI 定向声明**：`Player` 新增**非虚** `uint64_t trackDuration(int index) const`，`TrackInfo` / `PlayerCallbacks` 一字未动，`SOUNDBRIDGE_ABI_VERSION` 保持 2、`PlayerCommandPort` 保持 20 个方法、`AppUiPorts` 四字段，**不新建 ADR**（先例 ADR 0018）。研究快照 `docs/research/list-info-density-facts.md` 随本批归档进 master；不新增 ctest 目标、不新增锚点。执行走图外票 [#445](https://github.com/wt159/SoundBridge/issues/445)。
- 2026-12-10（地图 [#453](https://github.com/wt159/SoundBridge/issues/453) / 执行票 [#456](https://github.com/wt159/SoundBridge/issues/456)，裁决 [#454](https://github.com/wt159/SoundBridge/issues/454) / [#455](https://github.com/wt159/SoundBridge/issues/455)）：跨目录同名曲目的可辨性。§3.1 增一条注记（`toolTip` 三行化：第三行 = 相对曲库根的全相对目录、含末尾 `/`；目录置于**第三行**以保前两行逐字不变；空目录退回两行；剥根失败回落绝对目录；面板同步且共用组装函数；登记「目录默认不可见」为接受的取舍与再开条件）；§8.6 增注（`toolTip` 属共用的一半，面板由此新开 `toolTip` 通道）；§9.7.2 增 `UI-L10`、为 `UI-L9` 追加第三行半边、为 `UI-M6` 追加 `toolTip` 逐字一致半边，与计数注记（96 → 97，自动 85 → 86）；[`player-state-contract.md`](player-state-contract.md) 增 §4.4（按条目录查询 / 发布点快照 / 空串边界）。**ABI 定向声明**：`Player` 新增**非虚** `std::string trackDirectory(int index) const`，`TrackInfo` / `PlayerCallbacks` 一字未动，`SOUNDBRIDGE_ABI_VERSION` 保持 2、`PlayerCommandPort` 保持 20 个方法、`AppUiPorts` 四字段，**不新建 ADR**（先例 ADR 0018）。不新增 ctest 目标、不新增锚点。
- 2026-12-10（地图 [#459](https://github.com/wt159/SoundBridge/issues/459) / 执行票 [#462](https://github.com/wt159/SoundBridge/issues/462)，裁决 [#460](https://github.com/wt159/SoundBridge/issues/460) / [#461](https://github.com/wt159/SoundBridge/issues/461)）：歌词长行的截断与全文可及。§8.12 呈现与状态增两条注记（`Lines` 档的全文可及通道：`ElideRight` 截断的行悬停以浮层显示该行原文、未截断的行不弹、浮层不改行状态与布局；「不响应鼠标」读作「不接受点击 / 选中 / 滚动 / 键盘」、悬停提示不构成交互、控件不再声明 `WA_TransparentForMouseEvents`，而拖放按 `findDnDTarget` 的父链上溯仍由主窗口处理）；§8.12 判据段增注（区扩为 `UI-LYR1`–`UI-LYR9`、人工冒烟追加悬停一步、绘制与命中几何须共用同一份纯函数结果）；§9.3 步骤 28 增人工半边注记；§9.7.2 增 `UI-LYR8` / `UI-LYR9` 与计数注记（97 → 99，自动 86 → 87，半自动 8 → 9）。**零 SDK 改动**（`TrackInfo` / `PlayerCallbacks` / `SOUNDBRIDGE_ABI_VERSION` 2 / `PlayerCommandPort` 20 / `AppUiPorts` 四字段）、不新增锚点（§1.3 仍 34）、不新增 ctest 目标、不新建 ADR（可逆的注记收窄，且列表侧已有两次同构先例）。
- 2026-12-10（地图 [#466](https://github.com/wt159/SoundBridge/issues/466) / 执行票 [#469](https://github.com/wt159/SoundBridge/issues/469)，裁决 [#467](https://github.com/wt159/SoundBridge/issues/467) / [#468](https://github.com/wt159/SoundBridge/issues/468)）：播放列表面板的当前行可见呈现与键盘语义。§8.6 增两条注记（①「无行背景」读作「**播放行**不用背景表达」，当前行由与主列表同一个 `kRowSelectedBg` 表达、面板仍无竖条、三态表与叠加态取值、三态映射只有一份实现、hover 统一由委托承担且 `#mPanelList::item:hover` 的 `background` 改 `transparent` 但规则保留、不构成视觉语言收敛；② 面板内方向键只用于定位删除目标、`Enter` 无动作，焦点给列表是为 `§8.9` 的 `Delete` 连删服务）；§9.3 面板目视冒烟追加一步（方向键移动光标应见底色变化、随后 `Delete` 删掉的正是该行）；§9.7.2 增 `UI-M7` / `UI-M8` 与计数注记（99 → 101，自动 87 → 89；不断言像素，理由为 offscreen 下 `viewport()->grab()` 取不到 QSS 背景）。**零 SDK 改动**（`TrackInfo` / `PlayerCallbacks` / `SOUNDBRIDGE_ABI_VERSION` 2 / `PlayerCommandPort` 20 / `AppUiPorts` 四字段）、不新增锚点（§1.3 仍 34）、不新增 ctest 目标、不新建 ADR。
- 2026-12-11（收口审计，[#474](https://github.com/wt159/SoundBridge/issues/474)）：常量值的单一来源。§7 增更正七（本节首行「本文不写像素与色值」收窄为「**判据**不以字面色值 / 像素为通过条件」，描述性段落与映射表判据可引用实现常量）。代码侧消除两处重复副本：① `#mListWidget` 的 `font-size` 原文在 `style.qss` 与 `mainwindow.cpp` 各写一份且取值不同（`15px` 胜出、`gridSize` 按 16 px 量测），删除 qss 副本，生效字号回到代码与 §3.7 的 16 px；② 强调色相在 C++ 侧原有两份字面量（`kSelectedBg` / `kPlayingBar` 与面板前景），改为唯一来源 `listrow::kAccent` 派生，并把 `MainWindow::kRow*` 由值拷贝改为引用绑定——派生值属动态初始化，值拷贝会踩跨 TU 初始化顺序（实测播放竖条消失，`UI-V4` 稳定红，改引用后复绿）。判据数量与分级不变（真源见 §9.7.2 计数注记）、锚点 34、`SOUNDBRIDGE_ABI_VERSION` 2、`PlayerCommandPort` 20、`AppUiPorts` 四字段、ctest 15 目标均不变；既有行一字未改，不新增用例。
- 2026-12-11（地图 [#476](https://github.com/wt159/SoundBridge/issues/476) / 执行票 [#481](https://github.com/wt159/SoundBridge/issues/481)，裁决 [#478](https://github.com/wt159/SoundBridge/issues/478) / [#480](https://github.com/wt159/SoundBridge/issues/480)）：两套列表视觉语言的收敛。§3.2 增注记（三态通道适用范围扩到 `#mListWidget` 与 `#mPanelList` 两处、竖条归 `rowVisual` 且宽度提为 `kBarWidth` 逻辑像素、叠加态逐字同构、hover 同值、不引入焦点态、「同视觉不同语义」的三条边界）；§7 增更正八（`UI-M2` / `UI-M6` / `UI-M7` 的判定口径改判、`UI-L4` / `UI-L5` 的归属纠正、计数 101 不变、三条已知弱判据）；§8.6 增注记（面板外观改为「背景 + 3 px 竖条 + 加粗」、前景退出状态通道、作废 [#466](https://github.com/wt159/SoundBridge/issues/466) 注记第 1 条与第 6 条的「无竖条」表述、登记刻意不统一的密度参数、记录代码时点）；§9.3 增步骤 29（两处同构的目视对比）；§9.7.2 增计数注记（101 不变，等量替换）。**零代码**——`app/` 与 `sdk/` diff 归零，实现走图外执行票；不新建 ADR（适用范围扩张，不构成新的架构取舍）；`SOUNDBRIDGE_ABI_VERSION` 2、`PlayerCommandPort` 20、`AppUiPorts` 四字段、锚点 34、ctest 15 目标均不变。
- 2026-12-11（执行票 [#483](https://github.com/wt159/SoundBridge/issues/483) / PR [#484](https://github.com/wt159/SoundBridge/pull/484)，`e62d148e7`）：地图 [#476](https://github.com/wt159/SoundBridge/issues/476) 的实现落地。`listrow` 增 `kBarWidth = 3`（竖条宽度唯一字面量）、`rowVisual` 返回三项全部（背景 / 竖条 / 字重）；`MainWindow::listRowStyle` 改逐项复制共享映射，`ListRowStyle` 补 `bar` 字段、委托不再把竖条色贴回去；`PlaylistPopup::updateCurrentIndex` 删 `setFont` / `setForeground`、改 `setData(kRolePlaying)`。判据按更正八改写：`UI-M2`（三层断言 + 两条否证）、`UI-M6`（删装饰半句）、`UI-M7`（反转，8 组逐项全等）；`UI-M4` 与删除态的探针由 item 级字体改读角色位（**观察通道替换，判定口径不变**，不入更正九）。**实现本身零规格改动**，本条只补追溯标注（§8.6 落地更新 + 本行）；判据在册 101、锚点 34、`SOUNDBRIDGE_ABI_VERSION` 2、`PlayerCommandPort` 20、`AppUiPorts` 四字段、ctest 15 目标均不变；三条已知弱判据（竖条宽度 / 第三装饰 / 双源同值）沿更正八第 6 条保留。
- 2026-12-11（地图 [#487](https://github.com/wt159/SoundBridge/issues/487)，裁决 [#489](https://github.com/wt159/SoundBridge/issues/489) / [#490](https://github.com/wt159/SoundBridge/issues/490) / [#492](https://github.com/wt159/SoundBridge/issues/492)）：列表行内格式的可读性。§3.1 增两条注记（① 把 [#430](https://github.com/wt159/SoundBridge/issues/430) 注「格式已在第一行原文里」的**结论**升为**行为式不变量**——两处生产行宽下行内可见串的尾部包含格式段；禁止写像素阈值（闭式经实测缺口 24–52 px 已证伪）；与名称总长无关；成立范围显式有界；退化两态登记为生产不可达并给出两处锁宽点；兜底 = `toolTip` 首行原文；两处同构的判法为「单一纯函数 + 单一委托」，且不以判据证明「无第二份实现」。② `#427` 四项未取项的终态表：时长 / 目录 / 两套视觉语言三项已结清，格式一项本图关闭；检索排序等从未被取、仍属 §10 界外）；§3.7 增注（截断方式改 `Qt::ElideMiddle` 且方法由委托单点决定、视图级 `setTextElideMode` 属「声明值 ≠ 生效值」此后不得再写、行宽一律读 `viewport()->width()`、竖条不占名称区）；§7 增更正九（`#476` 注第 4 条的「滚动条 8 vs 6 px」是假值，时点值 8 / 17；行宽真源 = `viewport()->width()`；滚动条宽度是样式偏好不是契约）；§8.6 增注（面板行宽真源、槽宽量测输入、格式不变量在面板独立成立）；§9.3 增步骤 30（人工：行尾格式段不悬停可辨 + 最小窗口 + 面板）；§9.7.2 增计数注记（**101 不变**，等量替换 `UI-L8`：行宽改 `viewport()->width()`、字体改 `list->font()`、内边距与省略口径取生产实现、追加「尾部包含格式段」一条）。研究快照 [`docs/research/list-format-visibility-facts.md`](../docs/research/list-format-visibility-facts.md) 随本批归档进 master（[#442](https://github.com/wt159/SoundBridge/issues/442) 先例）。**零代码、零 SDK 改动**：`TrackInfo` / `PlayerCallbacks` / `SOUNDBRIDGE_ABI_VERSION` 2 / `PlayerCommandPort` 20 / `AppUiPorts` 四字段不变，不新增 ctest 目标、不新增锚点（§1.3 仍 34）。实施走图外执行票（切 `ElideMiddle` + 删两处视图级声明 + 两个接缝 + 改写 `UI-L8`）；滚动条宽度本身另走 [#493](https://github.com/wt159/SoundBridge/issues/493)。不新建 ADR（一行实现改动、可逆，权衡已定量）。
- 2026-12-11（执行票 [#495](https://github.com/wt159/SoundBridge/issues/495)）：上条的实现落地。`listrow::elidedName` 成为列表行唯一的省略点（`paint()` 与判据共用），截断方式切 `Qt::ElideMiddle`；删除 `mainwindow.cpp` / `popuppanel.cpp` 两处视图级 `setTextElideMode`（委托先 `opt.text.clear()` 再进 `CE_ItemViewItem`，视图那一路对文本不生效）；`RowDelegate::padding()` 暴露生产内边距；`UI-L8` 等量改写（行宽取 `viewport()->width()`、字体取 `list->font()`、内边距与省略口径取生产实现、追加「行内可见串尾部包含格式段」两条样本批，扩展名批同时断言「确实被省略」）；`AppUiTests` 增 `sdk/cosmos` 编译期 include 以便扩展名样本查 `ExtractorFactory::registeredExtensions()`（不另立第二套白名单，§8.10）。规格侧两处**纯新增**注记：§3.1 注第 7 点后的 grep 表达式收窄（今日实测 `elidedText` 3 处：`listrow.cpp` 1 + `lyricsview.cpp` 2，后者属 §8.12 另一份契约且本票不动），§9.3 步骤 30 的样本更正（`.amr` 未注册、不入列表，改为两首可入列变体 + `十七岁-陶喆.96.wma`）。四条变异各红一次（`ElideRight` → 素材格式段丢失；行宽写死 288 → 288 ≠ 308；字体取 `QApplication::font()` → 17 ≠ 16；内边距写死 8 → 8 ≠ 6）。判据在册 101（自动 89 / 半自动 9 / 人工 3）、锚点 34、`SOUNDBRIDGE_ABI_VERSION` 2、`PlayerCommandPort` 20、`AppUiPorts` 四字段、ctest 15 目标均不变；现役素材在两种行宽下仍全部 fit，故 `UI-V2` / `UI-V4` 基线不重拍。
- 2026-12-12（执行票 [#493](https://github.com/wt159/SoundBridge/issues/493)，来自地图 [#487](https://github.com/wt159/SoundBridge/issues/487) 的裁决 [#492](https://github.com/wt159/SoundBridge/issues/492)）：面板滚动条宽度的构造顺序缺陷。§7 增更正九第 6–7 条（① 构造顺序契约：列表一律无父构造、`objectName` 在首次 polish 之前就位；面板按此修正后滚动条 17 → 6，§8.6 [#476] 注记第 4 条的「8 vs 6 px」重新为真，面板行宽 271 → 282、名称区 218 → 229。② 更正九第 3 条的边界：该条禁止以滚动条宽度**为前提**推导行宽与钉字面值，不禁止把两处控件的相对关系作断言对象；`UI-L11` 的样式表作用域必须包住窗口构造，位置由状态断言守护）；§8.6 增注（上条第 3 条的数值按新取值更新，口径不变）；§9.7.2 增 `UI-L11` 与计数注记（**101 → 102**，自动 **89 → 90**，半自动 9 / 人工 3 不变）。代码侧：`popuppanel.cpp` 的 `new QListWidget(this)` 改为 `new QListWidget()`（无父构造 + `setObjectName` + 交给布局），qss 一字未改；两轮变异各红一次（面板改回有父构造 → 关系断言红，面板 14 px > 主列表 8 px；作用域下移到断言处 → 顺序断言红）。**不改 SDK、不改 ABI**：`SOUNDBRIDGE_ABI_VERSION` 2、`PlayerCommandPort` 20、`AppUiPorts` 四字段不变；不新增 ctest 目标、不新增锚点（§1.3 仍 34）。不新建 ADR（一行构造改动、可逆、权衡已定量）。
- 2026-12-12（地图 [#498](https://github.com/wt159/SoundBridge/issues/498)，裁决 [#499](https://github.com/wt159/SoundBridge/issues/499) / [#501](https://github.com/wt159/SoundBridge/issues/501) / [#502](https://github.com/wt159/SoundBridge/issues/502)，研究 [#500](https://github.com/wt159/SoundBridge/issues/500)）：空列表的可发现性。§1.3 增 1 个锚点（`mEmptyHint`，**34 → 35**）；§1.4 增空态文案（`NO LIBRARY FOLDER` / `LIBRARY FOLDER MISSING`，数据态不显示）；§2.5 增注（两处契约陈述的**判定对象**改写，原文保留）；§3.5 增注（目录不存在的可见结果，Warning 与「不弹窗」不变）；§7 增更正十（分界线是「引导 = 动作指向」而非「能否出现文字」；**§10 第 9 条不解除**、不新增解除注记；可发现性由可见的文字入口 `Add music` 兑现，不为同一件事新增第二条判据；真值条件限定**配置层**，禁写数据层断言）；新增 §8.13（数据来源 / 三态判定 / 呈现 / 与扫描中间态的关系 / 不做 / 判据）；§9.3 增步骤 31（三档现场 + 入口同屏共存）；§9.7.2 增 `UI-L12`（**半自动**）与 `UI-LIB1` 追加半边、计数注记（**102 → 103**，自动 90 不变，半自动 **9 → 10**，人工 3 不变）；[`distribution-spec.md`](distribution-spec.md) §4.4 增注（「前者静默」读作「不告警」）。**零代码、零 SDK 改动**：`TrackInfo` / `PlayerCallbacks` / `SOUNDBRIDGE_ABI_VERSION` 2 / `PlayerCommandPort` 20 / `AppUiPorts` 四字段不变，不新增 ctest 目标、不改 `TIMEOUT`；`app/` 与 `sdk/` 的 diff 归零，实现走图外执行票。不新建 ADR（一条可逆的注记收窄，先例 ADR 0018 / [#459](https://github.com/wt159/SoundBridge/issues/459)）。
- 2026-12-12（执行票 [#504](https://github.com/wt159/SoundBridge/issues/504)，来自地图 [#498](https://github.com/wt159/SoundBridge/issues/498) 的裁决 [#499](https://github.com/wt159/SoundBridge/issues/499) / [#501](https://github.com/wt159/SoundBridge/issues/501) / [#502](https://github.com/wt159/SoundBridge/issues/502) 与研究 [#500](https://github.com/wt159/SoundBridge/issues/500)）：上条的实现落地。`mainwindow.{h,cpp}` 增 `mEmptyHint`（`mListWidget->viewport()` 上的居中叠层 `QLabel`：零边距 `QBoxLayout` + `Qt::AlignCenter`，`setFont(mNowPlayingSubtitle->font())`，`WA_TransparentForMouseEvents`）与扫描快照 `mRootState`；新增 `updateEmptyHint()` 定档，重算点只有两处（列表帧与 `scanLibraryRoot()`），位置帧零写入；`style.qss` 增 `QLabel#mEmptyHint`（只写 `color`、禁 `font-size`）；`AppUiTests` 补 `kAnchors` 的 `mEmptyHint`（锚点 **35**）、新增 `UI-L12`（三档现场 + 三条关系式 + 非空列表反面断言）、`UI-LIB1` 追加 `isVisible` 半边。规格侧两条**纯新增**注记（§8.13）：① 三档的前提是「列表零行」——档 1 可与满列表共存（`Open files` 与拖入都不写 `mMusicDirectory`），故档位判定实现为 `count() == 0` **且**配置层条件；② `UI-L12` 另含那条反面断言，计数不变。**既有行一字未动**。四条变异各红一次（档 2 判定恒假 → `isVisible` 红；档 2 文案改字 → 逐字红；去 `WA_TransparentForMouseEvents` → 属性红；改伪首行载体 → `count()` 0→1 红在 `AppUiTests.cpp:1222`）。判据在册 **103**（自动 90 / 半自动 10 / 人工 3）、锚点 **35**、`SOUNDBRIDGE_ABI_VERSION` 2、`PlayerCommandPort` 20、`AppUiPorts` 四字段、ctest 15 目标均不变；§9.3 步骤 31 三档实机目视通过（另加最小窗口 960 px 一档）。不新建 ADR（锚点已登记、实现可逆、权衡已定量）。
- 2026-12-12（收口后审计，[#507](https://github.com/wt159/SoundBridge/issues/507)）：地图 [#498](https://github.com/wt159/SoundBridge/issues/498) 收口后的独立复核，**零行为改动**。§8.13 增一条**纯新增**注记（「不做」第 3 条原文一字不动）：① 该条里的 `onFilesIgnored` 是**简写、不是符号**（`app/` 与 `sdk/` 均无此名），实际机制为 `onMusicPlayListError` → `showPinnedNotice()` / `mFilesIgnoredActive`；② 「没有『扫描完成』这一可观测事实」补源码依据（`player.h:37-48` 六个回调无完成通知、`MusicPlayList.cpp:365-382` 提交即返回、`847-849` 空拒绝集合直接返回、`1330-1332` 零结果不发布列表）⇒ 该档是**在 app 层不可判**，非「未观测」。`mainwindow.cpp` 的定档注释同步更正符号名（注释级）。复核同时确认：判据 **103**（按 §9.7.2 表展开区间独立重算，90 / 10 / 3 与注记链一致）、锚点 **35**（§1.3 表 36 行含已作废的 `mListMask`）、`SOUNDBRIDGE_ABI_VERSION` 2、`PlayerCommandPort` 20、`AppUiPorts` 四字段、`ctest -N` 15 目标均不变。不新增判据 / 锚点 / ctest 目标，不新建 ADR。
- 2026-12-12（地图 [#509](https://github.com/wt159/SoundBridge/issues/509) 收口，裁决 [#511](https://github.com/wt159/SoundBridge/issues/511) 关门，研究 [#510](https://github.com/wt159/SoundBridge/issues/510)）：扫描终态的可判性与零结果反馈。§8.13 增一条**纯新增**注记（五段：① 数据态沉默的依据由「app 层不可判」（[#507](https://github.com/wt159/SoundBridge/issues/507) 的推论）升级为「**契约层明文禁止**」——`player-state-contract.md` §4.1「空列表的可观测性」+ 命名用例 `updateList with empty playlist does not call callback` + `MusicPlayList.h:408`；② 门禁判的是「**列表非空**」而非「扫描产出非空」⇒ 零回调只在「扫描结束时列表为空」成立，列表非空时零结果扫描已发 1 帧且该帧不可判别；③ 另三条候选路径（新增回调 / 非虚查询 / 应用侧探测）各有硬障碍，逐项代价见研究快照；④ 三条量化重开条件；⑤ 零增）。**§10 零解除、不挂解除注记**；§1.4 / §8.10 / §9.7.2 / [`player-state-contract.md`](player-state-contract.md) 一字未动。**零代码、零契约改动**：`TrackInfo` / `PlayerCallbacks` / `SOUNDBRIDGE_ABI_VERSION` 2 / `PlayerCommandPort` 20 / `AppUiPorts` 四字段、判据 **103**（自动 90 / 半自动 10 / 人工 3）、锚点 **35**、ctest 15 目标均不变。研究快照 [`docs/research/scan-terminal-facts.md`](../docs/research/scan-terminal-facts.md) 随本批归档进 master（[#442](https://github.com/wt159/SoundBridge/issues/442) / [#487](https://github.com/wt159/SoundBridge/issues/487) 先例），行号为时点值、冲突以源码为准。不新建 ADR（未触发公开契约变更，无决策需固化）。
- 2026-12-12（收口后审计，[#515](https://github.com/wt159/SoundBridge/issues/515)）：地图 [#509](https://github.com/wt159/SoundBridge/issues/509) 收口（`ef57cd299`）后的独立复核，**零行为改动**。§8.13 增一条**纯新增**注记（① 「不做」第 3 条的重开指针由 [#499](https://github.com/wt159/SoundBridge/issues/499) 收窄为上条 [#509](https://github.com/wt159/SoundBridge/issues/509) 注记第 4 点的三条；② `mainwindow.cpp` 定档注释的措辞更正；③ 归档快照的 (c) 行判定与裁决相反，已在快照 §11 追加事后更正块）；[`player-state-contract.md`](player-state-contract.md) §4.1 增一条**纯新增**注记（括注 `MusicPlayList.cpp:564-569` 已失效——该区间现落 `seatingOrder()`；守卫实证位置 `_updateList():1328-1333`，调用点 `:441` / `:1168`，取消与换代在 `:1153-1158` 早退；**承诺原文不动**）；`app/mainwindow.cpp` 注释一处更正（「零文件全程零回调」→「零结果扫描只在列表为空时才零回调」，`app/` 的唯一改动、行为零变化）。复核同时确认：合并提交 `ef57cd299` 只动 `doc/` 与 `docs/`；新注记的六处行号引用（`player-state-contract.md:166`、`test_playlist.cpp:515`、`MusicPlayList.h:408`、`MusicPlayList.cpp:1330`、`FileSearch.cpp:23`、`version.h:9`）全部仍指向断言所称之物；归档快照与 `research/scan-terminal-observability` 上的复核版本**逐字节相同**（blob `7dc7c48`）；`maybeFinishScan` 的三道早退与 `Player` 的 11 个非虚 `const` 成员均核实。判据 **103**（自动 90 / 半自动 10 / 人工 3，按 §9.7.2 表展开区间重算零重复）、锚点 **35**、`SOUNDBRIDGE_ABI_VERSION` 2、`PlayerCommandPort` 20、`AppUiPorts` 四字段、ctest 15 目标均不变；不新增判据 / 锚点 / ctest 目标，不新建 ADR。
- 2026-12-12（格式面执行，[#518](https://github.com/wt159/SoundBridge/issues/518)）：注册 `.aif`（`.aiff` 的别名扩展名，同一 `AIFFExtractor`、零新代码），`defaultExtractorMap` / 工厂注册表 / `doc/format-support.md` 三处同步；§3.1 与 §9.7.2 各增一条**纯新增**注记，登记样本批由「21 条素材 / 12 个扩展名」变为「22 / 13」及其重估结论。判据 **103**（自动 90 / 半自动 10 / 人工 3）、锚点 **35**、`SOUNDBRIDGE_ABI_VERSION` 2、`PlayerCommandPort` 20、`AppUiPorts` 四字段、ctest 15 目标均不变；`sdk_app_ui_tests` 的两个计数常量同步（21 → 22、12 → 13）。格式解析本身的变更（未知 chunk 跳过 + 奇偶 padding）属 SDK 侧，见 `doc/format-support.md`。
- 2026-12-12（格式面执行之二，[#523](https://github.com/wt159/SoundBridge/issues/523)）：注册 `.mka` / `.au` / `.w64` / `.nsp` 四个扩展名，全部复用 `MKVExtractor`（`avformat_open_input(..., nullptr, ...)` 内容探测 ⇒ 零新读取代码，`sniff()` 只认 EBML、只挂 `.mkv` 一项）；`defaultExtractorMap` 12 → 16、工厂注册表 13 → 17，`doc/format-support.md` 受支持表加 4 行、覆盖度基线 16/12 → 20/16。§3.1 与 §9.7.2 各增一条**纯新增**注记，登记样本批由「22 条素材 / 13 个扩展名」变为「23 / 17」及其重估结论；`.wsig` 补一条确定性拒绝用例（`createExtractor` 返回空 + `isSupportedExtension` 为假）。判据 **103**（自动 90 / 半自动 10 / 人工 3）、锚点 **35**、`SOUNDBRIDGE_ABI_VERSION` 2、`PlayerCommandPort` 20、`AppUiPorts` 四字段、ctest 15 目标均不变；`sdk_app_ui_tests` 的两个计数常量同步（22 → 23、13 → 17）。
- 2026-12-12（格式面执行之三，缺陷票 [#520](https://github.com/wt159/SoundBridge/issues/520)：24-bit 从「打开即失败」改为可用）：三处代码点，都不改 `bytesPerSample` 语义——① `AIFFExtractor::AudioBuffer2HostEndian` 补 `== 3` 逐样本换序分支；② `AudioResample::AudioSpec2AudioResampleSpec` 把 `AudioFormatS24` 映射到 `AV_SAMPLE_FMT_S32`（swr 无 24 位输入格式）；③ `AudioResample::Impl` 用**调用方帧宽**（3×声道）算样本数、把 3 字节打包左移 8 位扩宽进 S32 缓冲（等值扩宽）。素材 `music-s24.wav` 进覆盖度矩阵：**20 → 21 行**、扩展名仍 16；`sdk_app_ui_tests` 样本数常量 23 → 24（注册表常量仍 17）；§3.1 与 §9.7.2 各增一条**纯新增**注记，`doc/format-support.md` 增「位深」一节并更正 `.au`/`.nsp`/`.w64` 的过期「从未注册」行（同日 #523 的表格漏改）。判据 **103**（自动 90 / 半自动 10 / 人工 3）、锚点 **35**、`SOUNDBRIDGE_ABI_VERSION` 2、`PlayerCommandPort` 20、`AppUiPorts` 四字段、ctest 15 目标均不变。四条变异各红一次（S24 映射落回 default、AIFF 3 字节分支短路、样本数按 swr 帧宽算、以及 `start()` 基线）。
- 2026-12-12（缺陷修复，[#521](https://github.com/wt159/SoundBridge/issues/521)：AIFF 已知块也按奇偶补 padding）：`AIFFExtractor::init` 把「奇数 chunkSize 后跟 1 字节 padding」从未知块分支提到循环尾部统一处理（FORM 例外——它的 payload 就是后续所有 chunk）。修掉的是「尾部带 padding 的 `SSND` 让整份 `.aif` 判 NO_INIT」：`SSND` 的 `chunkSize = 8 + 数据字节`，24-bit 单声道配奇数帧即为奇数，少补 1 字节后 `offset` 停在 padding 上、下一轮当 chunk 头读、`readAt` 不足 8 字节 ⇒ `m_validFormat = false` ⇒ 上层只能报「文件损坏」。由真实上游素材逼出：TagLib `noise.aif`（1ch / 24-bit / 44.1 kHz / 101 帧 / `FLLR` 4034 + `SSND` 311）此前在提取器构造期即失败，mutagen `8k-4ch-1s-silence.aif`（`CHAN` 在 COMM 之前、4ch / 8kHz）同时验证 `frameBytes = channels × bytesPerSample`；两份均**未入库**（许可与体积），库内等价形状由 `music-aif-24bit.aif`（44.1 kHz / 24-bit / 44101 帧）承担并进覆盖度矩阵（21 → 22 行，扩展名仍 16）。`SyntheticAiff` 补三个开关（`framesOverride` 造奇数长度 SSND、`unknownChunksBeforeComm` 复刻 CHAN 位置、`formSizeShortByOne` 复刻 TagLib 少算的 formSize）；§3.1 与 §9.7.2 各增一条**纯新增**注记（样本批 24 → 25，扩展名仍 17）。判据 **103**（自动 90 / 半自动 10 / 人工 3）、锚点 **35**、`SOUNDBRIDGE_ABI_VERSION` 2、`PlayerCommandPort` 20、`AppUiPorts` 四字段、ctest 15 目标均不变；`sdk_app_ui_tests` 样本常量 24 → 25、注册表常量仍 17。两条变异各红一次（删统一 padding 规则、去掉 FORM 例外）。格式面细节见 `doc/format-support.md` 的「chunk 对齐」一节。
- 2026-12-13（格式面执行之四，素材票 [#527](https://github.com/wt159/SoundBridge/issues/527)：`.amr` / `.opus` 从「明确摘除」转为受支持）：两个扩展名都注册到 `MKVExtractor`（通用 avformat 读取器，同 #523 的形状、不带 sniffer），`defaultExtractorMap` 16 → 18、工厂注册表 17 → 19。三处代码点都不新增读取代码——① `AudioCommon.hpp` 补 ffmpeg `AVCodecID` 的 `0x12000` 段锚点（`AUDIO_CODEC_ID_AMR_NB = 0x12000` / `AMR_WB`）并加一条**字面值**判据锁住「枚举与 ffmpeg 逐位对齐」（值只经 `static_cast` 来回传递，写错不编译失败、也不改任何运行期行为）；② `AudioDecode` 不再为 `AV_CODEC_ID_OPUS` 建 parser——ffmpeg 4.4 的 opus parser 对**完整包一包都不吐**（实测 41 包 / 9338 B 整块喂入，`av_parser_parse2` 全部消耗、输出 0 包 ⇒ 解出 0 帧），修前 `.opus` 的仪器路径是 `mergeDecodeBuffer size: 0`；③ 素材入库 `music-amr.amr`（AMR-NB 裸流 8 kHz 单声道 5.68 s）与 `music-opus.opus`（Ogg Opus 48 kHz 立体声 0.807 s），源头为 ffmpeg fate-suite 的 `amrnb/12.2k.amr` 与 `ogg/intro-partial.opus`（**`fate-suite.ffmpeg.org` 实为可直连**，旧记载的「TLS 握手失败」实际是 schannel 吊销检查，`curl --ssl-no-revoke` 即可）。覆盖度基线 22 → 24 行 / 16 → 18 个扩展名（`declared/measured` 为 5680/5680ms 与 807/812ms）；`doc/format-support.md` 受支持表加 2 行、不支持表头两行补**作废注**、补「最后六行」说明；§3.1 与 §9.7.2 各增一条**纯新增**注记（样本批 25 → 27、扩展名 17 → 19）。`test_extractor.cpp` 里 `.amr` / `.opus` 的反向断言翻成正向（原断言挡的是「注册了却解不出来」，该职责现由覆盖度矩阵承担）；`test_stream_decoder.cpp` 新增 `avformat-sourced Opus and AMR play through the ffmpeg packet loop`（spec + `start()` + 产出量三段）。判据 **103**（自动 90 / 半自动 10 / 人工 3）、锚点 **35**、`SOUNDBRIDGE_ABI_VERSION` 2、`PlayerCommandPort` 20、`AppUiPorts` 四字段、ctest 15 目标均不变；`sdk_app_ui_tests` 样本常量 25 → 27、注册表常量 17 → 19。三条变异各红一次（撤掉 Opus 的 parser 豁免、AMR 枚举锚点写错、白名单漏 `.opus`）。AMR-WB 仍未纳入：fate-suite 的 `amrwb/*.awb` 实测是 3GP 容器而非裸 `.awb`。
- 2026-12-13（收口后审计，[#529](https://github.com/wt159/SoundBridge/issues/529)）：格式面四张票（[#518](https://github.com/wt159/SoundBridge/issues/518) / [#523](https://github.com/wt159/SoundBridge/issues/523) / [#520](https://github.com/wt159/SoundBridge/issues/520) / [#521](https://github.com/wt159/SoundBridge/issues/521)）与素材票 [#527](https://github.com/wt159/SoundBridge/issues/527) 全部合并、地图 open 票归零之后的独立复核，**零代码改动**（`sdk/**` 下唯一改动是 `sdk/extractor/asf/AGENTS.md` 这份知识库文档，`app/` 的 diff 为零）。查出两处文档漂移：① `sdk/extractor/asf/AGENTS.md` 仍把 `.amr` 记为 ASF 目录的自有扩展名（5 处：OVERVIEW / 扩展名入口 / 回归入口 / ANTI-PATTERNS / NOTES），而该目录 `.cpp` / `.hpp` 里 `grep -i amr` **零命中**、`ExtractorFactory.cpp:342` 自 #527 起为 `REGISTER_EXTRACTOR(".amr", MKVExtractor)`、运行期日志亦为 `[MKVExtractor] initWithFFmpegDemux ok, codec=0x12000` + `amr_nb` ⇒ 五处全部收窄为 `.asf` / `.wma` 两扩展，并把「`.amr` 已转给通用 avformat 读取器」写成可检索的一句，防止再被写回来；② §9.3 步骤 30 的 #495 更正注前提失效（四个扩展名已注册、只剩 `.wsig` 未注册），增一条**纯新增**注记（原文与 #495 注一字不动）登记「三变体形态恢复 / 两变体读法仍成立 / `.96.amr` 行尾格式段来自文件名而非内容 / `music/` 27 个文件里 26 个可入列」。复核同时补上 `doc/format-support.md` 那句「按内容解复用成 WMA 播放」的实证证据（`SB_MEDIA_FILTER=.amr` 跑 `TestSdkSuite media`：`MediaSmoke decoded files: 2`，后者 `codec=0x15008` / `wmav2` / `audioPackets=802`）。判据 **103**（自动 90 / 半自动 10 / 人工 3）、锚点 **35**、`SOUNDBRIDGE_ABI_VERSION` 2、`PlayerCommandPort` 20、`AppUiPorts` 四字段、ctest 15 目标均不变；不新增判据 / 锚点 / ctest 目标，不新建 ADR。
- 2026-12-13（地图 [#535](https://github.com/wt159/SoundBridge/issues/535) 收口，裁决 [#537](https://github.com/wt159/SoundBridge/issues/537) / [#538](https://github.com/wt159/SoundBridge/issues/538) / [#539](https://github.com/wt159/SoundBridge/issues/539) / [#540](https://github.com/wt159/SoundBridge/issues/540) / [#541](https://github.com/wt159/SoundBridge/issues/541) / [#542](https://github.com/wt159/SoundBridge/issues/542)，研究 [#536](https://github.com/wt159/SoundBridge/issues/536)）：列表视图能力（搜索 / 排序 / 重排与顺序真源）。§1.3 增 4 个锚点（`mSearchEdit` / `btn_sort` / `btn_moveUp` / `btn_moveDown`，**35 → 39**）；§1.4 增列表视图文案（`NO MATCHES` / `SORT` / `SORT ASC` / `SORT DESC` / `MOVE UP` / `MOVE DOWN`，占位符不属锁定文案、不用箭头字形、不设 tooltip）；§3.3 增注（过滤态行号先过 `rowToGlobal`、显式切歌走命中集）；§3.4 增注（任何重建后按 `currentTrackIndex` 恢复并居中、重建后按 `text()` 重投影、不恢复滚动偏移，并写明这是「不新增无条件补发 `onTrackChanged`」的兜底）；新增 §3.8（唯一顺序真源 / 匹配规则 / 「显式走命中集、自动推进走全体」的非对称 / 当前曲目不在命中集 / 排序态 / 排序与过滤组合 / 与既有条款的关系表）；§8.6 增注（「重排」「搜索」纳入、拖放与多选仍界外、面板不参与过滤的刻意单向不同构）；§8.9 增两条注（`GLOSSARY.md` 的「重排」一半已解除；底部操作条扩为整行、确认态隐藏整行）；§8.13 增注（第四档 `NO MATCHES` 属视图态、不并入三档判定轴、零新增锚点）；新增 §8.14（重排入口 `MOVE UP` / `MOVE DOWN`：入口表、`moveTrack` 的 `to` 语义、边界表、落点通道**禁复用** `mPendingSelectCount`、可用态三处重算、确认态整行隐藏、三个被否决入口、多选另开图）、§8.15（过滤载体 `mSearchEdit`：几何门槛只锁 `UI-V2` 与列表 ≥150、`textChanged` 接线、查询生命周期表、五处行号映射、空结果三行真值表、浮层否决记录）、§8.16（排序 `btn_sort` 三态、`setPlaylistOrder` 的排列收窄与「999 帧 × 2.44 ms」的量化理由、一次重建、四条已知代价）；§9.2 增注（`UI-A15` 端口目标值 **20 → 22**、`UI-A1` 锚点 **35 → 39**）；§9.3 增步骤 32–34（重排 / 过滤 / 排序，不新增人工判据条目，人工仍 3）；§9.7.1 增注（端口 20 → 22）；§9.7.2 增 `D` 区 `UI-D9`–`UI-D11`、`L` 区 `UI-L13`–`UI-L17` 与 `UI-L18`–`UI-L20`（11 条全部自动）及计数注记（**103 → 114**，自动 **90 → 101**，半自动 10 / 人工 3 不变）；§10 增定向解除注记（搜索整条解除、SDK 公开契约第四次覆盖并**显式记账**「`setPlaylistOrder` 的否决被收窄为排列后推翻」、重排解除一半、排序解除两格、快捷键 / 拖放 / 多选 / 空状态引导仍界外）；[`player-state-contract.md`](player-state-contract.md) 增 §4.5（`moveTrack` / `setPlaylistOrder` 的入参语义、静默丢弃清单、回调序、播放不中断、`Random` 袋口径、不新开 ADR 的理由与 ABI 结论）；ADR [0018](../docs/adr/0018-playlist-edit-contract.md) 追加注记（**原文一字不动**）。**零代码、零 ABI 变更**：`PlayerCallbacks` / `TrackInfo` / `PlayerViewState` 一字未动，`SOUNDBRIDGE_ABI_VERSION` **2**、`AppUiPorts` 四字段、ctest **15** 目标、工厂注册表 19 / 白名单 18 均不变；`app/` 与 `sdk/` 的 diff 归零，端口 22 与锚点 39 为**目标值**，实现走图外执行票。研究快照 [`docs/research/list-view-filter-facts.md`](../docs/research/list-view-filter-facts.md) 随本批归档进 master（[#442](https://github.com/wt159/SoundBridge/issues/442) / [#487](https://github.com/wt159/SoundBridge/issues/487) 先例）。判据 **114**（自动 101 / 半自动 10 / 人工 3）、锚点 **39**；不新建 ADR（同族命令的机械延伸，唯一新决策是可逆的入参收窄，已记账）。
- 2026-12-14（缺陷票 [#548](https://github.com/wt159/SoundBridge/issues/548)，来自地图 [#535](https://github.com/wt159/SoundBridge/issues/535) 的实现期复查）：排序指示在列表被整体替换后的假陈述。§8.16 增注（「没有第四态」的前提只在**同一个列表实例**内成立；换根 / 重扫 / 删到空造出的是新列表实例，其顺序就是扫描序 ⇒ 保持 `SORT ASC` 才是假陈述）；口径补一条——**列表空帧到达时复位为 `None`、指示写回 `SORT`**，复位点就是 §8.10 的「等空帧再扫」必经点（零新钩子），三态循环与「没有第四态」的结论均不变（复位后下一次点击回到升序）。§9.7.2 增 `L` 区 `UI-L21`（**自动**）与计数注记（**114 → 115**，自动 **101 → 102**，半自动 10 / 人工 3 不变）。`app/mainwindow.cpp` 在既有渲染帧的 `mSortButton` 分支里加复位（空 `playlist` 且状态非 `None` ⇒ 复位 + 重写指示），不新开重算点；`AppUiTests` 增 `UI-L21` 一例。变异取证：删掉复位分支 ⇒ `UI-L21` 红在空帧后 `text()` 的逐字断言（实际 `SORT ASC`、期望 `SORT`）。判据 **115**（自动 102 / 半自动 10 / 人工 3）、锚点 **39**、`SOUNDBRIDGE_ABI_VERSION` 2、`PlayerCommandPort` 22、`AppUiPorts` 四字段、ctest 15 目标均不变；不新增锚点、不新建 ADR（一条可逆的指示复位，无决策需固化）。
- 2026-12-15（地图 [#549](https://github.com/wt159/SoundBridge/issues/549) 收口，裁决 [#551](https://github.com/wt159/SoundBridge/issues/551) / [#552](https://github.com/wt159/SoundBridge/issues/552) / [#553](https://github.com/wt159/SoundBridge/issues/553) / [#554](https://github.com/wt159/SoundBridge/issues/554) / [#556](https://github.com/wt159/SoundBridge/issues/556)，落地票 [#555](https://github.com/wt159/SoundBridge/issues/555)）：错误码与观测出口单点化。§5.2 基础文案表追加 7 行（原 6 行逐字不动）并增 2026-12-14 注（13 行 / 10 串、规则 1 加 `action != None`、内部术语边界）；§5.5 `UI-E6`、§9.2 `UI-A6`、§9.7.1 E 行文案同步；§9.7.2 计数不变注；新增 `doc/error-and-instrumentation-spec.md` 与 `scripts/metrics_report.py`，`errorReasonText` 改 14 标签穷举无 `default:`，`sdk/error_impl.cpp` 补 31 条 `static_assert` + 5 条 `offsetof`，`audit_invariants.py` 增 12 项断言。判据 **115**（自动 102 / 半自动 10 / 人工 3）、锚点 **39**、`SOUNDBRIDGE_ABI_VERSION` 2、`PlayerCommandPort` 22、`AppUiPorts` 四字段、ctest 15 目标均不变。
- 2026-12-20（地图 [#652](https://github.com/wt159/SoundBridge/issues/652) / 裁决 [#655](https://github.com/wt159/SoundBridge/issues/655) / [#656](https://github.com/wt159/SoundBridge/issues/656) / [#657](https://github.com/wt159/SoundBridge/issues/657) / [#658](https://github.com/wt159/SoundBridge/issues/658) / 执行票 [#659](https://github.com/wt159/SoundBridge/issues/659)）：内嵌文本歌词 P1。新增 SDK 共享件 `sdk/extractor/LyricsTag.{hpp,cpp}`（统一归一：剥前导 BOM / 剥尾 NUL / 内部 NUL 判 `encoding` / 非法 UTF-8 → `U+FFFD` / 不 trim；`USLT` 编码 0–3 解码与选帧；`VORBIS_COMMENT` 流式有界读；三上限 256 KiB / 64 KiB / 2048 行；`Collector` 空且曾拒时至多一条 `LOGW` 带 `path` / `reason` / `bytes`）；`ExtractorHelper::getLyrics()` 仅五格式 override（mp3 `USLT`、flac `VORBIS_COMMENT` `LYRICS`→`UNSYNCEDLYRICS`、m4a `©lyr`→`lyrics`、ape `Lyrics`、asf/wma 仅 avformat 主路径 `WM/Lyrics`→`lyrics*` 键族，手写回退不解析），经 `MusicProperties::lyrics` / `MusicIndex::lyrics` / `PlayerCallbacksAdapter` 快照暴露为 `Player::trackLyrics(int) const`（非虚只读，`sdk/version.cpp` 断言 28 → 29）；app 侧 `PlayerViewState::embeddedLyrics` + `PlayerController` 在 `onTrackChanged` / `onPlaylistChanged` 刷新 + `MainWindow::updateLyrics` 三参（`.lrc` 优先、内嵌兜底、不合并；以 `(trackId, embeddedLyrics)` 为重载键）；§8.12 增主注记与两态人工步骤注、§9.3 步骤 28 增两态复核注、§9.7.2 `LYR` 区增 `UI-LYR10`（自动）/ `UI-LYR11` / `UI-LYR12`（半自动）与计数注（**115 → 118**，自动 **102 → 103**，半自动 **10 → 12**，人工 3 不变）、§10 增两条定向解除注、[`player-state-contract.md`](player-state-contract.md) 增 §4.6；测试 `sdk/test/unit/test_lyrics.cpp`（`UI-LYR10` 13 例 / `UI-LYR11` 5 例）与 `AppUiTests` `UI-LYR12`。变异取证三条各红一次（破坏归一 BOM 剥除 / 去掉 mp3 歌词解析调用 / 去掉 app 内嵌回退分支）。判据 **118**（自动 103 / 半自动 12 / 人工 3）、锚点 **39**、`SOUNDBRIDGE_ABI_VERSION` 2、`PlayerCommandPort` 22、`AppUiPorts` 四字段、ctest 15 目标均不变；不新增判据区段、锚点、ctest 目标，不新建 ADR（非虚只读成员与同批 `trackDirectory` 同型，无新取舍面）。
- 2026-12-20（执行票 [#660](https://github.com/wt159/SoundBridge/issues/660)，内嵌文本歌词 P2）：在 P1 共享件 `sdk/extractor/LyricsTag.{hpp,cpp}` 上抽 `VorbisCommentView`（FLAC 与 OGG 共用同一份 `KEY=value` 解析状态机，不复制第二份）与 `collectUslt` / `collectUsltFromId3Chunk`（mp3 与 aiff / wav chunk 共用同一份 ID3 `USLT` 选帧与归一，chunk 按 min(声明长度, 文件剩余) 且 ≤ 3 MiB 有界读入）。五族提取器各自新增 `getLyrics()` override 并在 init 期缓存：ogg——按 Ogg lacing / `headerType & 0x01` 跨页重组音频流第 2 个 packet（只记字节区间、不整包读入），`\x03vorbis` 后交共享 VorbisComment 解析（`LYRICS` → `UNSYNCEDLYRICS`）；mkv / mka——Matroska `Tags` 同时查 `AVFormatContext.metadata` 与音频流 `AVStream.metadata`（`av_dict_get` 整键大小写不敏感，`LYRICS` → `UNSYNCEDLYRICS`，忽略 `LYRICS-<lang>` / `lyrics-<lang>` 与自定义键）；opus——同一入口只对 Ogg-Opus 读音频流 `AVStream.metadata` 的 `LYRICS` → `UNSYNCEDLYRICS`；aiff / aif——`ID3 ` chunk 交同一份 ID3 `USLT` 解析，保留既有 chunk 循环与奇偶 padding；wav——`id3 ` / `ID3 ` chunk（含 `data` 之后：`init` 在 `data` 之后只读扫描并按 RIFF 奇偶 padding 前移，尾部畸形静默停止）交同一份 `USLT` 解析，不改 PCM 数据边界 / 解码路径，无 ID3 chunk 时与原行为逐字等价；共享 `MKVExtractor` 的 `.w64` / `.au` / `.nsp` / `.amr` 仍恒返回空串。测试 `sdk/test/unit/test_lyrics.cpp` 增 `UI-LYR11` P2 用例 6 组（ogg / mkv·mka / opus / aiff·aif / wav / `.w64`·`.au`·`.nsp`·`.amr` 空串对照；`TempMediaDir` 临时合成或就地改写真实素材副本，覆盖跨页 lacing、`data` 后置 ID3、奇偶 padding、键优先级 / 回退 / 忽略语言后缀与自定义键、坏标签只丢歌词不影响探测）；§8.12 主注记后追加 P2 注记、§9.7.2 追加 `UI-LYR11` 覆盖格式扩写注（不新增条目）、§10 追加定向解除注、`player-state-contract.md` §4.6 文末追加 P2 注（既有行一字未改）。变异取证按容器族各至少一次（ogg 去 continued 标志 ⇒ 跨页夹具备注红；mkv·mka 去 `AVStream.metadata` 查询 ⇒ 流级夹具与 opus 夹具备注红；opus 关 Ogg-Opus 门控 ⇒ opus 三例红；aiff·aif 去 ID3 chunk 解析 ⇒ 五例红；wav 去尾部奇数块 padding 跳过 ⇒ 奇数块夹具备注红；wav 去 data 自身 padding 跳过 ⇒ 奇数 data 夹具备注红），每次重编红、逐字节还原后全绿。判据 **118**（自动 103 / 半自动 12 / 人工 3）
