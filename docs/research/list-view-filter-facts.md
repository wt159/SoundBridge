# 列表过滤 / 排序通道：Qt5 事实与可判性（时点快照）

> 研究票 [#536](https://github.com/wt159/SoundBridge/issues/536)，地图 [#535](https://github.com/wt159/SoundBridge/issues/535)。
> **时点快照**：2026-12-13，master `b46afaef1`。行号为时点值，冲突以源码为准。
> 本文件只记事实与指针，**不含裁定**。
> **实测环境**：Qt **5.14.2** / MinGW **7.3.0** / `QT_QPA_PLATFORM=offscreen` / 本机（8 核）。探针源码在
> `build/_probe536/probe2.cpp`…`probe6.cpp`（`build/` 在 `.gitignore:4`，**未入库**），复跑命令与最小探针见 §6。

## 摘要（一句话版）

`QListWidget` 上的过滤**只有一条真通道**：全量 `clear()` + 只建命中项（既有 §3.4 重建路径），一千条含 `setData`/`setToolTip` 合计 **≈2.5 ms**、**1 帧绘制**，`setUpdatesEnabled(false)` 与 `QSignalBlocker` 的差值在噪声内（它们省的是**信号**不是时间）。

另外三条通道各有硬伤：(a) `QSortFilterProxyModel` 套 `QListWidget` 是**静默空操作**（`setModel` 是 private override 且有守卫），要 proxy 必须换 `QListView` + 自建 model；(c) 三条「隐藏行」里，**行高 0 在生产几何下完全无效**（`setGridSize` 压过 `setSizeHint`，实测 h 恒 17），`setHidden` 有效但项仍留在 `count()` / `row()` 里且**仍可被 `setCurrentRow` 命中**，委托跳过只留一个 17 px 的空洞；(d) `sortItems()` 按 `text()` 的**locale 规则**排（不走 `UserRole`，唯一自定义钩子是覆写 `QListWidgetItem::operator<`），并**保住当前项**（`currentRow` 改号跟随）。

最后一条对下游最要命：**全量重建不复位滚动位置**（1000→1000 时 `493→493`；1000→100 命中时 `493→86`、首条命中 `y=-1462` ⇒ 列表停在命中集中段），而 `currentRow` 一律变 `-1`；且重建路径与 #478 的写入序都**默认「列表下标 == playlist 下标」**，过滤一旦改变下标空间，`mainwindow.cpp:1389` 的边界判断会把播放标记落到命中集里的**别的行**。

## 1. 现状事实（源码位置）

| 项 | 事实 | 位置 |
|---|---|---|
| 控件形态 | `QListWidget`（item-based，自持 `QListModel`；`count()` 直接返回 `model->rowCount()`） | `app/mainwindow.cpp:341` |
| **`setModel` 可见性** | `void setModel(QAbstractItemModel *) override;` 声明在 `private:` 段 | `qlistwidget.h:326`（`D:/Qt/5.14.2/mingw73_64/include/QtWidgets/`） |
| 列表几何 | `setSpacing(0)`、`setUniformItemSizes(true)`、**`setGridSize(QSize(0, QFontMetrics(16px Medium).height() + 10))`** | `mainwindow.cpp:354-355,360-361` |
| 横向滚动 | `ScrollBarAlwaysOff`（纵向 `AsNeeded`） | `mainwindow.cpp:344-345` |
| 委托 | `MusicItemDelegate`，绘制口径收敛在 `listrow::rowVisual` / `elidedName` | `mainwindow.cpp:348`；`listrow.cpp:103,126-168` |
| 重建路径 | `playlistChanged` ⇒ `setUpdatesEnabled(false)` → `clear()` → 逐项 `addItem` + `setData(kRoleDuration)` + `setToolTip` → `setUpdatesEnabled(true)` → `doItemsLayout()` → `viewport()->update()` → `updateEmptyHint()` | `mainwindow.cpp:1352-1377,1424-1433` |
| #478 写入序 | 全量 `setData(kRolePlaying,false)` → `clearSelection()` → 命中项 `true` + `setCurrentItem` + `setSelected` + `scrollToItem(PositionAtCenter)` → `setCurrentRow(index)` | `mainwindow.cpp:1379-1401` |
| 角色定义 | `kRolePlaying = Qt::UserRole + 1`、`kRoleDuration = Qt::UserRole + 2` | `listrow.h:26-28` |
| 面板重建 | `setTracks()`：`clear()` + 逐项建（**无** `setUpdatesEnabled`），再 `updateCurrentIndex()` | `popuppanel.cpp:376-404` |
| 面板播放标记 | `updateCurrentIndex()`：**单趟**逐项 `setData(kRolePlaying, i == index)`（每项恰好写一次；注释里的「先全量置假再置真」在实现上就是这个单趟） | `popuppanel.cpp:475-496`（写点 `:490`） |
| 空态定档 | 档位前提 `mListWidget->count() == 0`（**只看行数**，不看「是否在过滤」） | `mainwindow.cpp:1010` |
| 排序钩子 | `virtual bool operator<(const QListWidgetItem &other) const;` | `qlistwidget.h:159` |
| 隐藏 API | `setHidden(bool)` / `isHidden()` 为 `inline` 成员（`QListWidget::isItemHidden` 已弃用） | `qlistwidget.h:78-79,352-355` |

## 2. 通道对照表

图例：**实测**＝本轮探针在本机 offscreen 下取数；**源码级**＝读源码/头文件得出、未跑。

### (a) `QSortFilterProxyModel` 套 `QListWidget`

| 问题 | 结论 | 依据 |
|---|---|---|
| 能不能套上 | **不能**。`QListWidget::setModel` 是 `private` 且 `override`；经 `QListView*` 静态类型调用可编译，运行期**静默无效**：`model_unchanged=1`、`count=10`、`proxy_rows=1`、**零 `qWarning`** | 实测（probe2 §9）；头 `qlistwidget.h:326` |
| 有没有别的绕法 | 有两条，都不是「套在 `QListWidget` 上」：① 换 `QListView` + `QStandardItemModel`（实测 1000→1 行过滤成立，`currentIndex().row()` 可用）；② 保留 `QListWidget` 作数据源，**另开**一个 `QListView` 用 `proxy->setSourceModel(lw->model())` ⇒ 只读过滤视图成立（实测 `rows=1`，源 model reset 会传播：清空后 `0`、回填后 `1`） | 实测（probe2 §10、probe3 §1、probe6 §C） |
| 「必须换 `QListView` + 自建 model」是否成立 | **成立**（对「让主列表自己过滤」这个诉求）。②的代价是**两套视图**：`UI-L7`（`mListWidget` 存在且唯一，`doc/app-ui-spec.md:341`）、`findChild<QListWidget*>` 全量断言、面板同构（`popuppanel.cpp:236` 另一套 delegate）、选中/当前行不再共享 | 源码级 |
| 换 model 的外溢 | `QListWidget` 的便捷 API（`item()` / `row()` / `addItem()` / `currentRow()` / `visualItemRect()`）在 `QListView` 上**全部没有**；实测 `QListView` 只有 `visualRect()`（编译错误即证据）。`AppUiTests.cpp` 现役断言大量落在这些 API 上（`count()==1000` 见 `:722,756,780`） | 实测（编译器）+ 源码级 |

### (b) 过滤 = 全量 `clear()` + 只 `addItem` 命中项

| 项 | 结论 |
|---|---|
| 可用性 | **可用，且是现役代码路径**（`mainwindow.cpp:1359-1374`），过滤只需改「哪些项进循环」 |
| 成本 | 1000 条（文本 + `setData` + 3 行 `setToolTip`，`uniformItemSizes` + `gridSize` 生产几何）**≈2.5 ms**；只建 1/10 命中项 **≈0.64 ms**（全量 1.43 ms 的同口径对照，见 §4 表注） |
| 绘制帧数 | 每次重建**恒 1 帧**（`viewport_paints=7/7`），与是否 `setUpdatesEnabled(false)` 无关 |
| 副作用 | `currentRow → -1`；**滚动像素位置不复位**（见 §5.1） |

### (c) 委托层过滤（三条子通道）

| 子通道 | 是否可用 | 实测 | 硬伤 |
|---|---|---|---|
| `paint` 跳过 | 能写，**但只留空洞** | `count=8`、`paint_calls=8`、`skipped=1`、被跳过行 `visualItemRect().height()` 仍 **17**、`scrollbar_max=0` | 视图仍为该项分配行高：视觉上一块空白，命中项位置不动；`count()`/paint 次数**都区分不出**「过滤是否生效」 |
| `QListWidgetItem::setHidden(true)` | **可用**（Qt 5.13+ API，5.14.2 在位） | 无 `gridSize` 时：`count=5`、`hidden=1`、`row_of_2=2`、`rect` 由 `y34 h17` 变 `y0 h0 / valid=0`、后继行上移 **17 px**（`51→34`）；**生产几何**下同样：`rect valid=0`、`y5 85→68`、`count=10`、`row=3` | ① 逻辑层不变：`count()` / `model()->rowCount()` 仍含隐藏项（实测 `10/10`）；② **仍可被 `setCurrentRow(3)` 命中**（实测 `currentRow=3`）——与「`Delete` 读 `currentRow()`」的既有链路（`doc/app-ui-spec.md:747`、`UI-D*`）直接冲突；③ 方向键会跳过隐藏行（实测 1 → 3），但 `setCurrentRow` 不会 ⇒ 两条入口语义不一致 |
| 行高置 0（`setSizeHint(QSize(0,0))`） | **生产几何下无效** | 无 `gridSize`：`h 17→0`、后继行上移 17；**有 `gridSize(0,17)`：`h` 恒 17**，给 `setSizeHint(0,60)` 也恒 17 | `setGridSize` 是行高的**唯一真源**（`mainwindow.cpp:361`，§3.1 注 / §3.7），单条 `sizeHint` 被它压过 ⇒ 要用这条通道就得先放弃 `gridSize`，即放弃行高单源 |

### (d) 排序 = `QListWidget::sortItems()`

| 问题 | 结论 | 实测 |
|---|---|---|
| 比的是哪个 role | **`text()`**，不看 `UserRole`：`UserRole+2` 与文本序完全无关时，结果仍按文本 | `sort10 after=[_x,10,100,9,a,A,b,B,eclair,Eclair]`，`userRole2=[991,996,994,995,998,999,1000,997,992,993]` |
| 比较规则 | **locale 规则**，既不是 `QString::operator<` 也不是纯 `CaseInsensitive`：标点在数字前（`_x` 居首）、数字按字符序（`10 < 100 < 9`）、大小写小写在前（`a` 前 `A`、`eclair` 前 `Eclair`） | 对照：`QString("a") < QString("A")` 为 **false**、`A<a` 为 true、`10<9` 为 true、`compare(a,A,CaseInsensitive)=0`。三组都与观测不符 ⇒ 走 locale-aware 比较（Windows 排序规约）。**源码级确切调用未查**（本机无 Qt Src） |
| 自定义排序键 | **唯一钩子 = 覆写 `QListWidgetItem::operator<`**（虚函数，`qlistwidget.h:159`）。实测子类按 `UserRole+2` 排序后 `sortItems()` 真按该键排（`[apple/1,berry/2,mango/3,zebra/4]`）⇒ `sortItems()` 确实经 `operator<` 分派 | 实测（probe6 §A） |
| 对 `currentRow` 的影响 | **跟随项，不是跟随行号**：`currentRow 2 → 4`（文本仍是 `a`）；千条下 `500 → 499`（文本仍是 `0500`） | 实测（probe2 §3-§4） |
| 对滚动的影响 | 千条 `sortItems()` 前后 `scroll 493 → 493`、`item(500).y() 119 → 119`（像素偏移保留，内容重排） | 实测 `sort_ms=2.20` |
| 自动排序 | `setSortingEnabled(true)` 后 `addItem` 即插入到排序位（`z,m,a` → `[a,m,z]`） | 实测（probe2 §5） |

## 3. 可判性表（offscreen）

先例（沿用，不重复实测）：`count()` 变化可断；`currentRow()` 可断；`QTest::keyClick` 绕过焦点路径（`doc/app-ui-spec.md:747` 记 `focusWidget()` 是浮层自身）；`viewport()->grab()` 取不到 qss 背景（`doc/app-ui-spec.md:1356`，空视口基色 `#000000`）；列表伪行判死（`count()` 必然 0→1、`NoItemFlags` 仍绘制、真行下标 +1）。

| 通道 | 能断什么（可靠） | 不能断什么（假绿） | 替代观测点 |
|---|---|---|---|
| (b) 全量重建过滤 | ① 命中集合：`count()` + 逐条 `item(i)->text()`（`UI-L1` 现役形态，`doc/app-ui-spec.md:1294`）；② 「列表被重建过」：`item(i)` 指针全换（`mainwindow.cpp:1361-1373` 每次 `new`） | 「用户看到的是过滤后的列表」——`count()` 只证明行数，不证明**哪几行**；`viewport_paints==1` 对过滤与不过滤都成立 | 逐条文本序列（排序/命中都要按位比，不能只比条数）+ `item(i)->toolTip()`（`listrow::composeToolTip` 同源，可交叉验证下标没错位） |
| (a) proxy / `QListView` | `proxy->rowCount()`、`QListView::currentIndex().row()`、`visualRect().isValid()` | 套在 `QListWidget` 上「装上了没有」——**静默无效、零 warning**，只能靠 `model()` 指针不变来判断 | `lw->model() == 原指针`；或直接断言 `UI-L7`（唯一 `QListWidget`）→ 换模型即判据红 |
| (c1) 委托跳过 | 委托被调用次数、被跳过行数（探针里 `paint_calls` / `skipped` 可数） | 「行不见了」——`count()`、`model()->rowCount()`、`visualItemRect().height()`（仍 17）**全部不变** | 委托内计数（需要在测试里替换 delegate，等于改生产装配点）；或 `viewport()->grab()` → **不可用**（qss 背景取不到） |
| (c2) `setHidden` | ① `item->isHidden()` 逐项；② `visualItemRect(item).isValid()==false` 且 `height()==0`；③ 后继行 `y` 前移量 == 行高 | 「逻辑上被过滤掉了」——`count()`/`rowCount()`/`row()` 全不变；反向也假绿：`currentRow` 仍能落在隐藏项上（`setCurrentRow(3)=3`） | 三件一起断：`isHidden()` + `visualItemRect().isValid()` + `row()` **不变**。这三条正好把「视觉隐藏」与「逻辑仍在」分尸，是这条通道唯一诚实的判据形态 |
| (c3) 行高 0 | 无 `gridSize` 时可断 `height()==0` + 后继行前移 | 生产几何下**恒 17**，任何断言都会「看着通过、其实什么都没发生」 | 先断 `gridSize().isEmpty()`（前提断言），否则该通道的判据必然假绿 |
| (d) `sortItems` | ① 逐条文本序列 = 期望的 locale 序；② `currentRow` 追随项（改号）；③ `operator<` 返回值可直接做纯函数断言（不经视图） | 「按用户直觉排好了」——数字不会按数值排（`10<100<9`）、大小写规则与 `QString::operator<` 相反 | 对 `QListWidgetItem::operator<` 直接断言（纯函数，零视图）；这条比断行序更稳，且能覆盖自定义键 |
| (b)+(d) 对滚动 | `verticalScrollBar()->value()` 可读可断 | 「首条命中在视野里」——`value()` 与 `item(0).y()` 会**互相矛盾**（`86` vs `-1462`，QListView 惰性布局的产物），别拿一个推另一个 | 直接断 `visualItemRect(item(0)).y()` **或** 断 `value()==0`，二选一，不可互推 |

**一处对票面的更正**：票面把 `model()->rowCount()` 列为替代观测点。实测它在 `QListWidget` 上**与 `count()` 同源**（plain `10/10`、`setHidden` 后 `10/10`、过滤重建后 `2/2`），**不是**第二观测点。它是 `QListView` 通道下的有效观测点，在 `QListWidget` 上无效。

## 4. 成本实测表

条件：1000 条；文本 `"0000 - Summer Night Drive.mp3"`；每项 `setData(Qt::UserRole+2)` + 三行 `setToolTip`；`QListWidget` 308×265、已 `show()`；每变体 **7 次**取中位数；`add` = `clear()`+建项，`layout` = `doItemsLayout()`+`viewport()->update()`+`processEvents()`（让 `update()` 真落成 paint）。

| 变体 | add 中位 (min–max) | layout 中位 (min–max) | 合计 | `itemChanged` | viewport paint |
|---|---|---|---|---|---|
| `clear()` 单跑 | — | — | **0.12** (0.11–0.15) | — | — |
| A 仅文本 | 1.16 (1.07–1.46) | 5.69 (5.39–9.03) | 6.85 | 0 | 0（未 `update()`） |
| B 文本+data+tooltip，非 uniform | 1.97 (1.96–2.02) | 5.55 (5.22–6.95) | 7.52 | 14000（2000/次） | 1/次 |
| **G 同 B + `uniformItemSizes(true)`**（生产口径） | 1.91 (1.90–2.17) | **0.53** (0.52–0.54) | **2.44** | 14000 | 1/次 |
| C 同 G + `setSizeHint(0,24)` | 2.15 (2.04–2.43) | 0.40 (0.39–0.49) | 2.55 | 21000 | 1/次 |
| **D G + `setUpdatesEnabled(false)` + `QSignalBlocker`** | 1.90 (1.87–2.93) | 0.54 (0.53–0.62) | **2.44** | **0** | 1/次 |
| E G + `QSignalBlocker` | 1.83 (1.82–1.91) | 0.53 (0.51–1.23) | 2.36 | 0 | 1/次 |
| F G + `setUpdatesEnabled(false)` | 1.93 (1.91–2.00) | 0.57 (0.53–1.54) | 2.50 | 14000 | 1/次 |
| 生产几何（`gridSize(0,17)`）含 data+tooltip，带 updatesOff | — | — | **2.48–2.57**（3 次） | — | — |
| 过滤：全量 1000 → 只建 100（无 `gridSize`，其余同 G，带 updatesOff） | — | — | **1.43** vs **0.64** | — | — |
| #478 全量 false + 单项 true（1000 条） | — | — | **0.19**（1001 次 `itemChanged`） | — | — |
| 同上 + `QSignalBlocker` | — | — | **0.02**（0 次） | — | — |
| `sortItems()` 千条 | — | — | **2.20** | — | — |

**读法（三条结论）**：

1. 千条重建的**大头是布局**，不是建项：非 uniform 时 layout 5.5 ms、uniform 时 0.53 ms（差 **≈5 ms**，`QFontMetrics` 逐项 `sizeHint` 的代价）；`add` 稳定在 ≈1.9 ms。
2. **`setUpdatesEnabled(false)` 与 `QSignalBlocker` 在千条量级省不到 1 ms**，且都在噪声内——因为建项循环是同步的，事件循环根本没机会插进来，`update()` 每次重建只落成 **1 帧**。两者真正的价值是**信号面**：`itemChanged` 14000 → 0（`:1359` 的 `setUpdatesEnabled(false)` 同理只省重绘请求，不省布局）。⇒ 「禁用重绘会更快」是本轮**被证否**的直觉。
3. 过滤带来的收益是**线性**的（1000→100 命中省 0.79 ms，≈0.8 µs/条），在千条量级**不是**可感知预算项；把它当性能问题立项会高估收益。

**未实测（诚实标注，源码/文档级）**：

- **真实 `MusicItemDelegate`**（`listrow::elidedName` + 时长槽 + `CE_ItemViewItem`）的 layout 成本：探针用 `QStyledItemDelegate`。生产委托每次 `paint` 多一次 `QFontMetrics::elidedText`，`sizeHint` 另有一次，本表**偏低**。
- **含 CJK 字体**（`initCJKFont` 后 16 px Noto）的行高与 elide 代价：offscreen 字体库 **0 族**（`docs/research/app-ui-test-feasibility.md` / #500），本机走 Helvetica，行高 17 px 只在**本机 offscreen** 成立。
- **面板 `setTracks()`（无 `setUpdatesEnabled`）** 的单独成本：未取数；探针的「无 updatesOff」档（F）可作上界参考。
- **>1000 条**（1500 / 5000）的扩展性：未取数。
- **`sortItems()` 的比较器**（Qt 源码级那次调用）：未查（本机无 Qt Src），仅有行为实测。

## 5. 与既有裁决的冲突点

### 5.1 全量重建**不复位**滚动位置（与「过滤后应看到命中项」冲突）

实测（probe2 §2、probe3 §2、probe4）：

| 场景 | `scroll` 前 → 后 | `visualItemRect(item(0)).y()` |
|---|---|---|
| 1000 → 1000，同长度重建（`scrollToItem(500, Center)`） | `493 → 493` | — |
| 1000 → 1000，`setValue(0/120/986)` 三档 | `0→0` / `120→120` / `986→986` | — |
| 1000 → **100 命中** | `493 → 86`（新 max） | **-1462**（首条命中在视口上方） |
| 1000 → 10 / 3 命中 | `493 → 0` | `0` |
| 1000 → 0 命中 | `493 → 0` | — |

⇒ `mainwindow.cpp:1359-1374` 的重建**从不写滚动条**，`clear()` 也不复位（`after_clear=493` 就已如此）。过滤后列表停在**命中集中段**，用户看不到第一条命中。归一化杠杆实测可用：`scrollToTop()` → `value=0`、`item0_y=0`；或 `setCurrentRow(0)` → 同上且 `currentRow=0`。

注：`value()` 与 `item0_y` 在过滤后的不一致（`86` vs `-1462`）是 QListView **惰性布局**的产物，断言时二者**互不可推**（§3 表末行）。

### 5.2 `currentRow` 与「列表下标 == playlist 下标」这个隐含契约

- 重建帧内 `currentRow` 必为 `-1`（实测），随后由 #478 的写入序（`mainwindow.cpp:1379-1401`）按 `index` 置回。
- 该序的边界判断是 `index >= 0 && index < mListWidget->count()`（`mainwindow.cpp:1389`）、落点是 `mListWidget->setCurrentRow(index, ...)`（`:1400`）。
- **一旦过滤改变下标空间**，`index` 是**全量 playlist 下标**、`count()` 是**命中数**，这条判断会把播放标记与当前行落到**命中集里的别的行**（源码级推断，未实测——探针不跑 `MainWindow`）。
- 同型假设在面板侧：`updateCurrentIndex()` 的 `i == index`（`popuppanel.cpp:490`）与 `setTracks(names…, currentIndex)`（`:376-393`）同样假设「面板行下标 == playlist 下标」。
- ⇒ 过滤载荷若带「命中项 → playlist 下标」的映射，上述两处都要改；若只带命中文本，这两处**必然错位**。

### 5.3 #478 的写入序在「播放行不在命中集」时整表为假

- 写入序是「先全量 false、再把 index 置 true」（`mainwindow.cpp:1383,1392`）。播放行被过滤掉时，结果就是**全部 false**——播放态在界面上整条消失，而播放仍在继续（语义缺口，不是 bug）。
- 成本实测：1000 条 0.19 ms / **1001 次 `itemChanged`**（全量 false 1000 次 + 置 true 1 次）；`QSignalBlocker` 后 0 次 / 0.02 ms。
- 面板侧 `updateCurrentIndex()` 是**单趟**逐项 `setData(i == index)`（`popuppanel.cpp:485-491`，1000 条写 1000 次）；主列表是**两趟**（全量 false + 单项 true，1001 次）。两处写入次数与中间态不同，过滤后行为也会不同（同型问题已在 #479 Q0 记过一次）。

### 5.4 空态定档会把「过滤到 0 命中」说成「没配曲库根」

- `updateEmptyHint()` 的档位前提只有 `mListWidget->count() == 0`（`mainwindow.cpp:1010`），配置层条件见 `:1011-1015`。
- 于是「配了 `Open files` 加进来的 20 首、过滤 0 命中」⇒ 档 1 成立 ⇒ 显示 `NO LIBRARY FOLDER`（`mainwindow.cpp:1025`），是**假陈述**（§8.13 档 1 的原义是「未配置曲库根」，与「命中为零」无关）。
- 档 2（`LIBRARY FOLDER MISSING`，`:1028`）在「根缺失 + 过滤 0 命中」时**恰好仍然为真**，不构成假陈述——两档的受影响面不同。
- 这条与 #501 / #504 的既有定档**直接相交**：过滤接入时 `count()==0` 的含义从「列表空」变成「列表空或过滤后空」，需另立判别量（源码级，未实测）。

## 6. 对下游票的结论要点

1. **通道选择已被事实压到一条**：过滤就走既有 §3.4 重建路径（`mainwindow.cpp:1359-1374`），把「哪些项进循环」换掉即可；千条 ≈2.5 ms / 1 帧，不是预算问题。想用 proxy 就必须同时接受 `QListView` + 自建 model + `UI-L7` 与整套 `AppUiTests` API 断言的改写。
2. **「行高 0」与「委托跳过」都不能当过滤**：前者在生产 `setGridSize` 下是**无效操作**（h 恒 17），后者只留 17 px 空洞。三条里只有 `setHidden` 有真实视觉效果，但它把「逻辑仍在」暴露成 `count()`/`row()` 不变 + `currentRow` 可命中——与 `Delete` 读 `currentRow` 的链路冲突，只能当**呈现手段**，不能当**过滤语义**。
3. **过滤后必须显式归位**：重建不复位滚动（`493→493`、`100→86` + `item0_y=-1462`），`currentRow` 一律 `-1`。`scrollToTop()` / `setCurrentRow(0)` 实测均可归一到 0——这是接入过滤时**必须补的一行**，否则用户看不到第一条命中。
4. **「列表下标 == playlist 下标」是本仓库的隐含契约**（`mainwindow.cpp:1389,1400`、`popuppanel.cpp:376-393,490`）。过滤是第一个会打破它的功能；任何「命中项 → playlist 下标」的映射缺失，症状都不是报错而是**播放标记落到别的行**。
5. **排序只有一条官方钩子**：`sortItems()` 走 `QListWidgetItem::operator<`（实测子类覆写即生效），默认按 `text()` 的 locale 规则、**不看 `UserRole`**、数字不按数值排；`currentRow` 会跟随项改号（`2→4`、`500→499`），滚动像素位置保留。
6. **给可判性的最小改动面**：过滤类断言不要指望 `count()` 之外的新观测点——`model()->rowCount()` 与 `count()` 同源。能用的只有「逐条 `text()`/`toolTip()` 序列」+「`isHidden()` + `visualItemRect().isValid()` + `row()` 三件套」（仅 `setHidden` 通道）+「`operator<` 纯函数断言」（仅排序）。

## 7. 复跑

三重 `PATH`（顺序无关，缺一不可）：

```bash
export PATH="/d/Qt/5.14.2/mingw73_64/bin:/d/Qt/Tools/mingw730_64/bin:$PATH"
export PATH="/d/workspace/SoundBridge/sdk/3rdparty/dist/windows_x86_64_gcc_debug/bin:$PATH"   # 探针本身不需要，但同环境复跑 app 侧需要
g++ -std=c++11 -O2 -DQT_NO_DEBUG probe.cpp -o probe.exe \
  -I/d/Qt/5.14.2/mingw73_64/include -I/d/Qt/5.14.2/mingw73_64/include/QtWidgets \
  -I/d/Qt/5.14.2/mingw73_64/include/QtGui -I/d/Qt/5.14.2/mingw73_64/include/QtCore \
  -L/d/Qt/5.14.2/mingw73_64/lib -lQt5Widgets -lQt5Gui -lQt5Core
QT_QPA_PLATFORM=offscreen ./probe.exe
```

最小探针（自包含 ≈40 行，只量 §4 的 G / D 两档）：

```cpp
#include <QApplication>
#include <QElapsedTimer>
#include <QListWidget>
#include <QScrollBar>
#include <QSignalBlocker>
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QListWidget w; w.resize(310, 265); w.setUniformItemSizes(true); w.setSpacing(0);
    w.setGridSize(QSize(0, 17)); w.show(); app.processEvents();
    for (int k = 0; k < 2; ++k) {                       // 0 = 基线，1 = updatesOff + blocker
        QElapsedTimer t; t.start();
        if (k) w.setUpdatesEnabled(false);
        { QScopedPointer<QSignalBlocker> b; if (k) b.reset(new QSignalBlocker(&w));
        w.clear();
        for (int i = 0; i < 1000; ++i) {
            QListWidgetItem *it = new QListWidgetItem(QStringLiteral("%1 - t.mp3").arg(i), &w);
            it->setData(Qt::UserRole + 2, i); it->setToolTip(QStringLiteral("a\nb\nc")); } }
        if (k) w.setUpdatesEnabled(true);
        w.doItemsLayout(); w.viewport()->update(); app.processEvents();
        printf("k=%d ms=%.2f\n", k, t.nsecsElapsed() / 1e6);
    }
}
```

## 8. 未核实 / 留给后续

- **真实委托下的 layout 成本**（§4 未实测第 1 条）——若要量化，把探针里的 delegate 换成 `listrow::RowDelegate` 需要链 app 层，属「构建探针成本过高」档，本轮未做。
- **`sortItems()` 比较器的源码级依据**：只到「行为 = locale 规则、经 `operator<` 分派」为止。
- **filter + `UI-D*`（`Delete` 读 `currentRow`）的组合后果**：`setHidden` 通道下 `setCurrentRow` 能落到隐藏项（实测），但「`Delete` 删掉的是不是用户以为的那一行」需要跑 `MainWindow` 才能断——本轮未测。
- **`updateEmptyHint()` 在过滤态的假陈述**（§5.4）是源码级推断，未构造现场。
- 面板侧（`popuppanel.cpp`）未做任何实测，全部为源码级；面板的 `gridSize` 由 qss `padding` 决定（`:236` 注释），与主列表**不同源**，`setHidden` / 行高 0 两通道在面板上的行为**未验证**。
