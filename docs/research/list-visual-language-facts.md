# 两套列表视觉：差异矩阵与判据现状（时点事实）

> 研究票 [#477](https://github.com/wt159/SoundBridge/issues/477)，地图 [#476](https://github.com/wt159/SoundBridge/issues/476)。
> **时点快照**：2026-12-11，master `ebccf65af`（`fix(app): 列表字号与强调色各收敛为一个来源（审计 #474）`）。
> 行号为时点值，冲突以源码为准。本文件只记事实与指针，不含裁定、不含建议。
> 涉及的两处列表：主列表 `mListWidget`（`app/mainwindow.cpp`）、播放列表面板 `mListPanel` 即 `mPanelList`（`app/popuppanel.cpp`）。

## 0. 取证方法与两处环境差异（读数前必读）

| 项 | 事实 | 位置 |
|---|---|---|
| 委托绘制顺序 | 先 `fillRect` 背景 / 竖条，再 `drawControl(CE_ItemViewItem)` 交给样式（样式只负责块与焦点框） | `app/listrow.cpp:133-154` |
| 委托清状态 | 进样式前 `opt.text.clear()` + `opt.state &= ~State_Selected` + `backgroundBrush = NoBrush` | `app/listrow.cpp:149-151` |
| 字体族来源 | 运行期探测：`QFontDatabase().families()` 命中最先含 `CJK` / `Microsoft YaHei` / `SimHei` … 的族，否则装捆绑 `NotoSansCJK` | `app/main.cpp:129-162`（`:148` 为捆绑分支） |
| 本机命中的族 | `Microsoft YaHei UI`（9 pt 默认字号） | 本机实测（Qt 5.14.2 mingw73_64，真实 `windows` 平台插件） |
| offscreen 宿主 | **无字体目录**：`QFontDatabase: Cannot find font directory …`，`QFontMetrics::height()` 退化为等于像素字号、`descent == 0`。故 ctest 下的任何度量/像素断言都不代表真实行高 | 本机实测（`QT_QPA_PLATFORM=offscreen` 跑同一探针） |
| 实测方式 | 仓库外临时 Qt 探针（复刻 `initCJKFont` + 两处 qss 片段 + 直接调用 `listrow::RowDelegate::paint`），未新增仓库文件 | 本文件 §5 数值均来自该探针 |

据此，下文所有像素值都带前提「本机 + `Microsoft YaHei UI` + 真实 `windows` 平台」。换族、换 DPI、offscreen 三者任一变化，数值即变（§4 给出算式，可复算）。

## 1. 状态通道矩阵（逐通道取值）

委托只拿到三个布尔量：`hovered = State_MouseOver`、`selected = State_Selected`、`playing = index.data(kRolePlaying)`（`app/listrow.cpp:127-131`）。三态到视觉的映射**只有一份实现** `listrow::rowVisual`（`app/listrow.cpp:110-119`）。

### 1.1 主列表 `mListWidget`

调用链：`MusicItemDelegate` 构造 → 转调 `MainWindow::listRowStyle` → 转调 `listrow::rowVisual`，再追加竖条（`app/mainwindow.cpp:56-66`、`:190-199`）。

| 状态 | 背景 | 竖条 | 字重 | 前景 | 来源 |
|---|---|---|---|---|---|
| 静默 | 不画 | 无 | 常规 | 白（qss `color: white`） | `listrow.cpp:115-117`；`style.qss:15` |
| hover | `kHoverBg` = rgba(255,255,255,10) | 无 | 常规 | 白（不变） | `listrow.cpp:106`、`:116` |
| 选中 | `kSelectedBg` = rgba(94,220,243,56) | 无 | 常规 | 白（不变） | `listrow.cpp:107`、`:116` |
| 播放 | `kSelectedBg` | 3 px `kPlayingBar` = rgba(94,220,243,200) | 加粗 | 白（不变） | `listrow.cpp:108`、`:138`、`:141-143`；`mainwindow.cpp:196` |
| 选中 + 播放 | `kSelectedBg`（同一档） | 有 | 加粗 | 白 | `listrow.cpp:115-117`；`mainwindow.cpp:196` |
| hover + 选中 | 等于「选中」 | 无 | 常规 | 白 | `listrow.cpp:116`（`playing\|\|selected` 先判） |
| hover + 播放 | 等于「播放」 | 有 | 加粗 | 白 | 同上 |

- 竖条尺寸硬编码 `QRect(rect.left(), rect.top(), 3, rect.height())`（`app/listrow.cpp:138`）——**3 px 的唯一字面量**。
- 竖条色值来自 `MainWindow::kRowPlayingBar`，在委托构造时写入 `visual.bar`（`app/mainwindow.cpp:63`），**不看** `listRowStyle` 返回的 `row.bar`（`listRowStyle` 只设 `paintBar`，`app/mainwindow.cpp:196`）。
- `kRow*` 三个常量是引用绑定（`app/mainwindow.cpp:186-188`），值本体在 `app/listrow.cpp:104-108`；`kSelectedBg` / `kPlayingBar` 由 `kAccent(94,220,243)` 派生（`:107-108`）。

### 1.2 播放列表面板 `mPanelList`

调用链：面板自己构造 `listrow::RowDelegate`，回调直接返回 `listrow::rowVisual`（`app/popuppanel.cpp:225-229`）；另一条通道在委托之外——`PlaylistPopup::updateCurrentIndex` 直接写 `QListWidgetItem` 的字体与前景（`app/popuppanel.cpp:464-484`）。

| 状态 | 背景 | 竖条 | 字重 | 前景 | 来源 |
|---|---|---|---|---|---|
| 静默 | 不画 | 无 | 常规 | 白 | `popuppanel.cpp:478`（`QColor(Qt::white)`） |
| hover | `kHoverBg` | 无 | 常规 | 白 | `popuppanel.cpp:227` |
| 当前行（`setCurrentRow` ⇒ `State_Selected`） | `kSelectedBg` | 无 | 常规 | 白 | `popuppanel.cpp:227`、`:481` |
| 播放 | **不画**（见下） | 无 | 加粗 | `kAccent` = (94,220,243) | `popuppanel.cpp:475-478` |
| 当前行 + 播放 | `kSelectedBg` | 无 | 加粗 | `kAccent` | 同上两条叠加 |
| hover + 当前行 | 等于「当前行」 | 无 | 常规 | 白 | `listrow.cpp:116` |

**面板的 `playing` 位恒为 false**：`kRolePlaying` 在整个 `app/popuppanel.cpp` 内**零写入**（全仓写入点只有 `app/mainwindow.cpp:1308`（false）与 `:1317`（true））。因此面板委托里的 `rowVisual(hovered, selected, playing=false)` 永远走不到播放分支——面板的「播放」语义完全由 `setFont(bold)`（`:475-477`）与 `setForeground(kAccent)`（`:478`）承担，这两处都在委托之外。

推论（事实层）：「面板的播放行有没有背景」取决于该行**同时是不是当前行**，而不是取决于播放位。面板打开时 `updateCurrentIndex(index)` 会把播放行设为当前行（`app/popuppanel.cpp:481`），所以刚打开面板时播放行**有** `kSelectedBg` 背景；方向键把当前行移走后，播放行背景消失、只剩加粗 + 青色前景。

### 1.3 两处逐通道差

| 通道 | 主列表 | 面板 | 差异来源 |
|---|---|---|---|
| 背景 | 三态全用（hover / 选中+播放共档） | 只用 hover / 当前行 | 面板不写 `kRolePlaying` |
| 竖条 | 播放时 3 px | 恒无 | `listrow::rowVisual` 不产竖条（`listrow.h:63-67`），竖条由 `listRowStyle` 追加（`mainwindow.cpp:196`） |
| 字重 | 委托内 `opt.font.setBold` | item 字体（委托内那条永不触发） | `listrow.cpp:141-143` vs `popuppanel.cpp:475-477` |
| 前景 | 不随状态变（qss `color: white`） | 随播放变（`ForegroundRole`） | `style.qss:15` / `style.qss:153` vs `popuppanel.cpp:478` → 委托读取 `ForegroundRole`（`listrow.cpp:164-170`） |
| 字号 | 16 px Medium（代码） | 13 px（qss） | `mainwindow.cpp:348-351` / `style.qss:154` |

## 2. 装饰来源边界全表

| 来源 | 负责的视觉量 | 位置 | 是否与他人重叠写入 |
|---|---|---|---|
| `listrow::rowVisual` | 背景开关 + 背景色（两档）、是否加粗 | `app/listrow.cpp:110-119` | 字重与面板 item 字体重叠（见 §2.1） |
| `listrow::RowDelegate::paint` | 背景填充、竖条、`opt.font` 加粗、名称区文本 + `ElideRight`、时长槽（次色 alpha 0.55）、清 `State_Selected` | `app/listrow.cpp:121-185`（`:134-136` 背景，`:137-140` 竖条，`:141-143` 字重，`:149-151` 清状态，`:174-175` 名称，`:178-182` 槽） | 背景与 qss `::item { background }` 同址（§2.2） |
| `MusicItemDelegate` 构造 | 绑定映射、**覆盖** `visual.bar = kRowPlayingBar`、硬编码 `padding = 8` | `app/mainwindow.cpp:52-70`（`:63`、`:67`） | 与 `style.qss:22` 的 `8px` 双写 |
| `MainWindow::listRowStyle` | 追加竖条（`paintBar = playing`） | `app/mainwindow.cpp:190-199`（`:196`） | 无 |
| 面板委托构造 | 只转调 `rowVisual`；`padding = 6` | `app/popuppanel.cpp:225-229`（`:229`） | 与 `style.qss:158` 的 `6px` 双写 |
| `PlaylistPopup::updateCurrentIndex` | item 字体加粗、item 前景（`kAccent` / 白）、`currentRow`、滚动居中 | `app/popuppanel.cpp:464-484`（`:475-478`、`:481-482`） | 字重与委托重叠；前景是面板独有通道 |
| `PlaylistPopup::setTracks` | 建项、`kRoleDuration`、`toolTip` | `app/popuppanel.cpp:365-393`（`:376`、`:378-380`） | 无 |
| `style.qss` `#mListWidget` | 文本色白、1 px 边框、透明底 | `app/style.qss:14-18` | 无 |
| `style.qss` `#mListWidget::item` | 透明底、`padding: 4px 8px`、1 px 分隔线 | `app/style.qss:20-24` | padding 与委托 `8` 双写；背景与委托填充同址 |
| `style.qss` `#mListWidget::item:hover` | 空规则（背景 transparent） | `app/style.qss:26-28` | 无（实测非 hover 到达的必要条件，§6） |
| `style.qss` `#mListWidget` 滚动条 | 宽 8、槽底 rgba(255,255,255,14)、handle rgba(…,96) / r4 / min-height 24 | `app/style.qss:30-51` | 无 |
| `style.qss` `#mPanelList` | 透明底、无边框、文本白、**`font-size: 13px`** | `app/style.qss:150-155`（`:154`） | 字号是面板唯一来源，规格未登记 |
| `style.qss` `#mPanelList::item` | 只 `padding: 2px 6px`（无背景、无分隔线） | `app/style.qss:157-159` | padding 与委托 `6` 双写 |
| `style.qss` `#mPanelList::item:hover` | 空规则（背景 transparent） | `app/style.qss:161-166` | 无 |
| `style.qss` `#mPanelList` 滚动条 | 宽 6、槽底 transparent、handle rgba(…,60) / r3 / min-height 24 | `app/style.qss:168-188` | 无 |
| `QListWidgetItem::setFont` | 仅面板，每行都写（bold 或非 bold） | `app/popuppanel.cpp:477` | 与委托 `:141-143` 同一视觉量 |
| `QListWidgetItem::setForeground` | 仅面板，每行都写 | `app/popuppanel.cpp:478` | 委托读 `ForegroundRole` 是一次消费，不是二次写入 |
| `QListWidgetItem::setData` | `kRoleDuration`（两处）、`kRolePlaying`（仅主列表） | `app/mainwindow.cpp:1291`、`:1308`、`:1317`；`app/popuppanel.cpp:376` | 无 |

### 2.1 重叠写入清单（同一视觉量有两个写入点）

1. **面板字重**：`item->setFont(bold)`（`popuppanel.cpp:477`）+ 委托 `opt.font.setBold(visual.boldText)`（`listrow.cpp:141-143`）。后者在面板恒不生效（`playing` 恒 false，§1.2）——即当前只有一处**实际**生效，但两处代码都还在。
2. **面板前景**：`item->setForeground`（`popuppanel.cpp:478`）写 `ForegroundRole`，委托 `listrow.cpp:164-170` 读它并覆盖 `QPalette::Text`。这是「唯一写入 + 唯一消费」，不是双写。
3. **内边距**：`8` 出现在 `mainwindow.cpp:67` 与 `style.qss:22`；`6` 出现在 `popuppanel.cpp:229` 与 `style.qss:158`。两处数值必须一致才不产生「文字起点与行内留白错位」，但代码里没有编译期或运行期的一致性约束。
4. **背景**：委托 `fillRect`（`listrow.cpp:134-136`）与 qss `::item` 的 `background`（主列表显式 `transparent`，`style.qss:21`；面板无声明）同一块像素。委托先画、样式后画（§0），故 qss 一旦给 `::item` 上色会盖住委托填充。
5. **字号**：主列表 `16 px` 只在代码（`mainwindow.cpp:349`），面板 `13 px` 只在 qss（`style.qss:154`）。#474 修的「同一控件两副本」只针对主列表（`doc/app-ui-spec.md:1309`），面板字号从未进入代码、也未进入规格正文。

## 3. 密度参数全表

| 参数 | 主列表 | 面板 | 唯一来源 / 副本 |
|---|---|---|---|
| 字号 | 16 px、`QFont::Medium` | 13 px（qss） | 代码唯一 `app/mainwindow.cpp:349-350`；qss 唯一 `app/style.qss:154` |
| 字体族 | 继承 `QApplication::font()`（本机 `Microsoft YaHei UI`） | 同族（qss 只改 size） | `app/main.cpp:129-162`；qss 不声明 family |
| 行高机制 | `setGridSize(0, QFontMetrics(font).height() + 10)` | 无显式行高：由 `QStyledItemDelegate::sizeHint` + qss padding 决定 | `app/mainwindow.cpp:355-356` / `app/style.qss:158` |
| 行高实测（本机） | `QFontMetrics.height() = 21` ⇒ **gridSize = 31 px**；`visualItemRect` 高 32 px、行距 31 px | **25 px**（`sizeHintForRow(0) = 25`，行距 25） | 同上 |
| 垂直内边距 | qss `4px`，但**不参与行高**（gridSize 固定） | qss `2px`，参与行高 | `style.qss:22` / `style.qss:158` |
| 水平内边距 | 8（双写） | 6（双写） | `mainwindow.cpp:67` + `style.qss:22`；`popuppanel.cpp:229` + `style.qss:158` |
| 分隔线 | `border-bottom: 1px solid rgba(255,255,255,16)` | **无** | `style.qss:23` / 面板无对应规则 |
| 省略策略 | `setTextElideMode(Qt::ElideRight)` + 委托 `metrics.elidedText(..., ElideRight)` | 同 | `mainwindow.cpp:354`、`popuppanel.cpp:218`、`listrow.cpp:175` |
| 滚动条宽 | 8 px（margin 2 2 2 0） | 6 px（margin 2 2 2 0） | `style.qss:30-34` / `style.qss:168-172` |
| handle | rgba(255,255,255,96)、r4、min-height 24 | rgba(255,255,255,60)、r3、min-height 24 | `style.qss:36-40` / `style.qss:174-178` |
| 槽（轨道）底色 | rgba(255,255,255,14) | transparent | `style.qss:31` / `style.qss:169` |
| 列表宽 | 左栏固定 310（`resize` / min / max 均 310）⇒ viewport 308 | `setPreferredSize(300, 260)` − 外边距 6×2 ⇒ 288 | `mainwindow.cpp:341`、`:394-395`、`:418`；`popuppanel.cpp:207`、`:210` |
| 槽宽（本机实测） | `max(adv("--:--")=32, adv("99:59")=40) + 8×2 = 56` | `max(27, 35) + 6×2 = 47` | 算式 `listrow.cpp:79-84`，常量 `m_padding` |
| 名称区宽（行宽 308 / 288） | 308 − 56 − 8 = 244 | 288 − 47 − 6 = 235 | `listrow.cpp:86-91` |
| 槽内宽 | 56 − 16 = 40（恰好容纳 `99:59`） | 47 − 12 = 35（恰好容纳 `99:59`） | `listrow.cpp:93-99` |

「#474 刚修过两处副本」的现状：主列表 `font-size` 的 qss 副本已删除（`style.qss` 内已无 `#mListWidget` 的字号声明，`app/style.qss:11-13` 注释登记原因）；强调色 C++ 字面量已收敛为 `listrow::kAccent`（`listrow.cpp:104`，唯一字面量 `(94, 220, 243)`），`kRow*` 改为引用绑定（`mainwindow.cpp:186-188`）。**仍未收敛**：水平内边距双写（8 / 6，§2.1 第 3 条）、面板字号只存在于 qss 且未登记到规格。

## 4. 几何可行性

### 4.1 行高实测与构成（本机，`Microsoft YaHei UI`，真实 `windows` 平台）

| 量 | 16 px Medium（主列表） | 13 px（面板） |
|---|---|---|
| `QFontMetrics::height()` | 21（ascent 17 + descent 4 + leading 0） | 19（ascent 15 + descent 4 + leading 0） |
| `adv("99:59")` / `adv("--:--")` | 40 / 32 | 35 / 27 |
| 行高 | `21 + 10 = 31`（`mainwindow.cpp:355-356`） | 25（`sizeHintForRow(0)`，来源 = 19 + qss `2px`×2 及其它样式内边距） |
| `visualItemRect` 高 / 行距 | 32 / 31 | 25 / 25 |

- 同为「字体高度 + 内边距」，两处差 **6 px**：其中 2 px 来自字号（21 vs 19），4 px 来自垂直 padding（4×2 vs 2×2）。**与竖条无关**（竖条不参与行高，§4.2）。
- 主列表的 `visualItemRect` 高 32 与行距 31 不等（样式 `border-bottom` 计入 `sizeHint`，而 gridSize 固定 31）——相邻行矩形在纵向重叠 1 px。此为 `gridSize` 与 `sizeHint` 两个量并存所致，是否造成可见副作用（如分隔线与下一行背景互相覆盖）**未实测**。
- 同一算式在 offscreen（ctest）下给出 `height == pixelSize`、`descent == 0` 的退化值（§0），**不可用**。

### 4.2 3 px 竖条是否需要改 `sizeHint`

- 竖条画在 `opt.rect` 内部 `QRect(left, top, 3, height)`（`app/listrow.cpp:138`），不参与任何宽度/高度预算；`RowDelegate` **未重写** `sizeHint`（`app/listrow.h:78-103` 仅声明 `paint` 与 `visualFor`）。
- 名称区左边界只由 `padding` 决定：`left = rowRect.left() + padding`（`listrow.cpp:86-91`）；槽右边界 `rowRect.right() - padding`（`:93-99`）。**两个函数都不含竖条宽度项**。
- 因此：面板补 3 px 竖条**不需要改 `sizeHint` / `gridSize`**；若要给文字让位，只能改 `padding`（而 padding 是 §2.1 第 3 条的双写量）。

### 4.3 padding 8 vs 6 与竖条宽 3 的关系（确定结论）

- **无关**。`8` 与 `6` 的差是 `2`，而竖条宽是 `3`；两处 padding 的**横纵两轴同时**差 2（`4px 8px` vs `2px 6px`，`style.qss:22` / `:158`），与竖条无关。
- 主列表正文起点 8 px，竖条占 0–2 px ⇒ 文字距竖条 5 px 间隙；面板若补竖条且 padding 仍为 6，则文字距竖条 3 px 间隙（0–2 竖条，3–5 空，6 起文字）。

## 5. 判据现状（6 条）

| 判据 | 断言语义（实现） | 位置 | 规格原文 |
|---|---|---|---|
| `UI-M2` | 面板条目数 = 主列表；`item(1).font().bold()` 为真；`item(1).foreground().color() == QColor(94,220,243)`；`item(0)` 不加粗 | `app/tests/AppUiTests.cpp:1863-1882`（`:1879-1881`） | `doc/app-ui-spec.md:686` |
| `UI-M6`（含 `UI-M2` 半边） | 逐行 `kRoleDuration` 与槽文本一致；`toolTip` 逐字一致；再断 `bold + foreground == (94,220,243)`；两边委托 `dynamic_cast<RowDelegate*>` 成功 | `:1969-2009`（装饰断言 `:2001-2004`） | `doc/app-ui-spec.md:1119` |
| `UI-M7` | `rowVisual` 五组取值断言（`:2021-2045`）；`rowVisual` 8 种组合**一律无竖条**（`:2047-2054`）；`listRowStyle(false,true,true)` 三项与 `both` 逐项相同（`:2057-2061`）；活对象上 `panelDelegate->visualFor(false,true,false)` 等于 `cursor` 且无竖条（`:2080-2083`） | `:2011-2084` | `doc/app-ui-spec.md:1120`（判定表） |
| `UI-M8` | `Key_Down`/`Key_Up` 使 `mPanelList->currentRow()` ±1；末行/首行不越界；`Enter` 零 `selectTrack` | `:2086-2130` | `doc/app-ui-spec.md:1121` |
| `UI-V4` | 主列表 `listRowStyle` 五组：静默不画、hover 只动背景、hover≠选中背景、播放三项齐、叠加不丢、三元组两两不同、hover 被选中/播放吸收（`:1459-1485`）；再用 `itemDelegate()->paint()` 画到 `QImage` 取色（`:1487-1552`） | `:1448-1557` | `doc/app-ui-spec.md:523`、`:1114`、`doc/app-ui-spec.md:541-543`（更正五） |
| `UI-L4` | 点击第 2 行 → `selectTrack` 恰一次、参数 `"1"`；无新顶层窗；标题仍 `—` | `:841-860` | `doc/app-ui-spec.md:283` |
| `UI-L9` | 条目文本 = `name` 原样；`kRoleDuration` 同序、缺项 0；`toolTip` 二/三行逐字 | `:935-980` | `doc/app-ui-spec.md:1103` |

### 5.1 「面板补 3 px 竖条 + 删除 `setForeground`」后逐条判定（只判机制，不判是否该做）

| 判据 | 补竖条 | 删 `setForeground` | 说明 |
|---|---|---|---|
| `UI-M2` | 不影响 | **变红** | `:1880` 断 `foreground().color() == (94,220,243)`；不 `setForeground` 后该行 `foreground()` 回落到默认 `QBrush`（`color()` 为黑），比较失败 |
| `UI-M6` | 不影响 | **变红** | `:2003` 是同一断言，`UI-M6` 携带 `UI-M2` 半边 |
| `UI-M7` | **变红** | 不变 | 两处：若竖条进 `rowVisual`，`:2052` 的 8 组合循环红；若只在面板 lambda 追加（仿 `listRowStyle`），`:2082-2083` 的「panel row must stay bar-free」红。`:2058` 的 `mainBoth.paintBar` 不受影响 |
| `UI-M8` | 不变 | 不变 | 只断 `currentRow` 与 `Enter` 零命令（`:2112-2129`） |
| `UI-V4` | 不变 | 不变 | 只走 `MainWindow::listRowStyle` 与主列表委托；面板不入镜 |
| `UI-L4` | 不变 | 不变 | 只断命令转发与顶层窗计数；**不涉几何、不涉装饰** |
| `UI-L9` | 不变 | 不变 | 只断条目文本、`kRoleDuration`、`toolTip` |

**没有一条断言会因此变绿**：全仓没有任何用例断言「面板播放行不是青色」「面板没有竖条以外的装饰缺失」，反向断言只存在于 `UI-M7` 的「无竖条」一侧。

### 5.2 依赖「面板永不画竖条」这一前提的断言

1. `AppUiTests.cpp:2047-2054`：`for (mask = 0..7) !rowVisual(h, s, p).paintBar`，注释原文「面板档没有竖条——竖条是主列表独有的装饰」。
2. `AppUiTests.cpp:2082-2083`：活对象 `panelDelegate->visualFor(false,true,false).paintBar == false`。
3. `doc/app-ui-spec.md:1120`（`UI-M7` 判定表「无竖条」）、`:634`（「面板仍是『播放中青色前景 + 加粗』」）、`:642`、`:645-649`（面板三态表「竖条 = 无」）、`app/listrow.h:63-67`（「竖条是主列表独有的装饰 … 面板永不加」）。

## 6. qss 与委托的相互影响

### 6.1 委托清 `State_Selected` 后，`#mPanelList::item` 的 padding 是否仍生效

- **仍生效，且与状态无关**。`padding` 属于几何：`QStyledItemDelegate::sizeHint` 经 `QStyleSheetStyle::sizeFromContents` 把 `::item` 的 padding 计入行高；`SE_ItemViewItemText` 的 `subElementRect` 也带 padding。选择器 `QListWidget#mPanelList::item` 不带伪状态，`State_Selected` 是否存在都命中。
- 实测（面板 qss，同一行）：`subElementRect(SE_ItemViewItemText)` 在 `state = Enabled` 与 `state = Enabled|Selected` 下**完全相同**（`QRect(6,2 …)`）；主列表同测（`QRect(8,4 …)`）亦相同。
- 清 `State_Selected`（`listrow.cpp:150`）只影响样式是否画「选中块」与 `::item:selected` 规则是否命中，**不影响** padding、行高、名称起点。

### 6.2 `State_MouseOver` 的到达条件

- 委托从 `opt.state` 取（`listrow.cpp:127`）；值由视图在 `HoverMove` 后写入。
- 实测三组配置，`State_MouseOver` **全部到达**目标行：① 完全无 qss；② 只有 `::item { padding }`（无 hover 规则）；③ `::item` + `::item:hover { background: transparent }`。
- 实测属性：`viewport()->testAttribute(Qt::WA_Hover)` 三种配置下**恒为 true**（由视图自身设置）；「控件自身 `WA_Hover`」只在存在 hover 规则时为 true，但它不是委托取到 `State_MouseOver` 的必要条件。

### 6.3 两处空 `::item:hover` 规则的必要性是否同构

| 项 | 主列表 | 面板 |
|---|---|---|
| 规则 | `QListWidget#mListWidget::item:hover { background: transparent; }`（`style.qss:26-28`） | `QListWidget#mPanelList::item:hover { background: transparent; }`（`style.qss:161-166`） |
| 保留理由（注释原文） | 「删掉这条规则 hover 背景会整个消失」（`style.qss:9-10`） | 「删掉它会让 viewport 失去 hover 追踪，委托就拿不到 `State_MouseOver`」（`style.qss:161-163`） |
| 委托承担 hover 背景的实现 | `listrow.cpp:134-136` + `rowVisual` | 同一函数、同一档色 |

- 两处规则**结构同构**（都只把背景置空），理由陈述也同构。
- 但该理由在本机实测下**不成立**（§6.2②：无 hover 规则时 `State_MouseOver` 仍到达）。规则的实际作用只剩一条：如果删除后由其它来源（例如样式回落到原生绘制）补上 hover 底色，委托填充才会被覆盖；**这一点本票未验证**（见 §9）。

## 7. 同屏可感知证据

- **仓库内没有任何两处列表同屏的截图或人工冒烟记录**：受跟踪的 20 张图片里 19 张是 `app/images/` 的按钮素材、1 张是 `doc/class-uml.png`（类图），无 UI 截图；`scripts/ui.py` 具备 `shot` / `map` / `click` 能力（`scripts/ui.py:1-60`），但仓库内没有它的产出。
- 工作区里存在的图片均**未受跟踪**（`.gitignore:4` `build`、`.gitignore:17` `.workbuddy/`），不能作为版本库证据：
  - `build/popup.png`（2026-12-04）：是「添加音乐」菜单（Open files / Set library folder / Rescan library），不是播放列表面板。
  - `.workbuddy/final-list.png`（2026-12-06）：主列表单屏，可见当前行 `kSelectedBg` + 左侧 3 px 竖条 + 加粗，**无面板**。
  - `.workbuddy/shot-screen.png`：桌面截图，只有一条 WorkBuddy 通知，无应用窗口。
- 规格侧对「截图」的唯一要求是 `UI-V4` 的 B 类形态「同屏存在选中行与播放行时对比截图」（`doc/app-ui-spec.md:523`）——主语是**主列表内的两种状态**，不涉及「两处列表同屏」。
- 结论（事实）：**需人工补拍**（步骤见 §8）。

## 8. 需人工补拍（最小步骤）

1. 启动应用，曲库放 ≥ 3 首；点第 1 行播放（该行同时是选中 + 播放），再点第 3 行使其选中（此时列表内选中行与播放行不同行）。
2. 点 `btn_menu` 打开播放列表面板（`Qt::Popup`），按 `Down` 一次把面板当前行移开播放行。
3. `python scripts/ui.py shot --all --out docs/research/evidence/list-vs-panel-<date>.png`（`--all` 截主屏，`shot` 默认只裁客户区，浮层是独立顶层窗，**必须整屏**才能同屏拍到两处）。
4. 再用 `python scripts/ui.py shot --hwnd <面板句柄> --out …` 单独拍面板，取面板当前行 / 播放行 / hover 三态；句柄从 `python scripts/ui.py where --pid <pid>` 的同级窗口列表取。
5. 目视核对清单：① 面板播放行是否青色前景 + 加粗；② 面板当前行是否有 `kSelectedBg` 底色且**无**竖条；③ 主列表播放行竖条宽度相对行高（3 : 31）；④ 两处行距差（本机 31 vs 25）；⑤ 两处字号差（16 vs 13）。
6. 若要走 `UI-V4` 的 B 类形态，另需一张主列表内「选中行 ≠ 播放行」的同屏图（当前工作区**没有**）。

## 9. 更正候选（只登记，不改结论、不裁决）

| # | 既有注记 / 代码注释的位置 | 原文要点 | 时点事实 |
|---|---|---|---|
| C1 | `app/style.qss:9-10`、`:161-163`（qss 注释）、`doc/app-ui-spec.md:653`（§8.6 #467 注第 5 条） | 保留空 `::item:hover` 规则，理由是「删掉会让 viewport 失去 hover 追踪、`State_MouseOver` 收不到」 | 本机实测：无该规则（乃至无任何 qss）时 `State_MouseOver` 仍到达目标行，`viewport` 的 `WA_Hover` 恒 true。理由不成立；删除后的实际后果未验证（§6.3 末条） |
| C2 | `doc/app-ui-spec.md:1120`（`UI-M7` 判定表「仅播放 = 无背景 / 加粗 / `#5edcf3`」） | 把「面板三态表」与「`rowVisual` 纯函数断言」写在同一句 | `AppUiTests.cpp:2038-2040` 断的是 `rowVisual(false,false,true).paintBackground == true` 且 `background == kSelectedBg`（即**主列表**语义）；面板的 `playing` 位恒 false（`popuppanel.cpp` 零写 `kRolePlaying`），面板渲染上「仅播放 = 无背景」成立。同一句的左半与右半各自成立，但**指的不是同一实现路径** |
| C3 | `app/listrow.h:7-8` | 「行装饰（背景 / 左侧竖条 / 字重）不在此处决定 … 面板不装饰」 | 面板自 #467 起传 `rowVisual` 并画 hover / 当前行背景（`popuppanel.cpp:225-229`）。注释停留在 #467 之前 |
| C4 | `doc/app-ui-spec.md:253`（§3.2「文本色不承载任何行状态：`::item:hover` 与 `::item:selected` 一律不得声明 `color`」） | 以主列表为语境，措辞是全局判断句 | 面板把**前景**当状态通道的正式一列（`doc/app-ui-spec.md:645-649`、`popuppanel.cpp:478`）。§3.2 与 §8.6 对「文本色可否承载状态」的适用范围只在 §3.2 行文里隐含，未显式限定 |
| C5 | `docs/research/list-info-density-facts.md:81` | 「`UI-L4`：`scrollToItem` 后断言目标行落在 `visualItemRect` 可见区；行高变化会改可见条数」 | `UI-L4` 实现只断命令转发与顶层窗计数（`AppUiTests.cpp:841-860`）；「`visualItemRect` 可见区」是 `UI-L5`（`:862-882`）。行高敏感的判据是 `UI-L5` / `UI-V2` / `UI-P6` |
| C6 | `docs/research/list-info-density-facts.md:72-74` | 行号 `mainwindow.cpp:355/369/367`、委托「50-87」 | 时点漂移：现为 `:341`（`resize(310,265)`）、`:355-356`（行高 / gridSize）、`:353`（uniform）；委托为 `:52-70` |
| C7 | `doc/app-ui-spec.md:1309`（#474 收口注） | 「字号…重复副本」已消除，读起来像「字号已全部单一来源」 | 只针对 `#mListWidget`；`#mPanelList` 的 `font-size: 13px`（`style.qss:154`）是面板字号的**唯一**来源，且规格正文（§3.7 / §8.6）从未登记 13 px 这个值 |

## 10. 未实测 / 待人工

| 项 | 状态 |
|---|---|
| 删除空 `::item:hover` 规则后，样式是否回落到原生 hover 高亮并覆盖委托填充 | 未验证（需真实窗口 + 取色；本机探针的 `::item` 规则命中不稳定，无法归因） |
| 主列表 `visualItemRect` 高 32 与行距 31 的 1 px 纵向重叠是否造成可见副作用 | 未验证（需实拍放大图） |
| 面板在出现垂直滚动条时的实际行宽（288 − 6 − 2） | 按 qss 推算，未实测 |
| 高 DPI（`AA_EnableHighDpiScaling`，`main.cpp:168`）下两处行高与 3 px 竖条的实际像素 | 未实测（本机为 100% 缩放） |
| 面板窄行宽下时长槽与名称区的实际争夺（`ElideRight` 落点） | 未实测，仅算式（名称区 235 px） |
| 两处列表同屏对比图 | **需人工补拍**（§8） |
