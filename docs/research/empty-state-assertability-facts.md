# 空态占位在 Qt5/offscreen 下的可判性事实（时点快照）

> 研究票 [#500](https://github.com/wt159/SoundBridge/issues/500)，地图 [#498](https://github.com/wt159/SoundBridge/issues/498)。
> **时点快照**：2026-12-12，分支 `research/empty-state-assertability`（基线 master `9482117b2`），
> Windows 10/11 x64，Qt 5.14.2 MinGW730 动态库，`QT_QPA_PLATFORM=offscreen`（全部主量测）
> 与 `QT_QPA_PLATFORM=windows`（仅用于取生产字体度量，见 §7）。
> **行号为时点值，与源码冲突以源码为准。** 本文只记事实与指针，不含产品裁决（载体选型归 [#501](https://github.com/wt159/SoundBridge/issues/501)）。

## 0. 摘要：六项结论

| # | 问题 | 结论（一句话） |
|---|---|---|
| 1 | 空视口的绘制路径 | `QListWidget` 无任何默认占位；`count()==0` 时视口**纯空白**（grab 全图唯一色、0 个非背景像素）。`paintEvent` **不跳过**（可见时每次 `update()` 触发 1 次 paint），只有窗口隐藏时才不派发（`grab()` 仍强制绘制）。 |
| 2 | 伪首行的副作用 | **必然改 `count()`：0 → 1**（`rowCount()` 同步）。该载体**应判死**：真行下标被顶到 1（首个真行 `row()==1`，点击派发 `selectTrack(1)`），`setCurrentRow(0)` 会落到伪行（`currentRow()==0`），而 `Delete` 正是读 `currentRow()`；伪行即使 `flags==Qt::NoItemFlags` 仍**会被画出来**（1209 个非背景像素）。 |
| 3 | 叠层 `QLabel` 的可判性 | 可判：`text()`/`geometry()`/`sizeHint()`/`font()` 都可断，`isVisible()` 只在**窗口 show 之后**且**label 自己 show 过**时为真。运行期新建的 label 默认 `isHidden()==true`（不会自动随已可见父控件显示）。parent 取 `viewport()` 才与视口坐标一致（取列表自身要再扣 1 px 边框）。手工 `setGeometry` **不随 resize 重定位**；放进 viewport 的布局则会（默认 9 px 边距）。 |
| 4 | qss 作用域与构造顺序 | **有父构造本身不失效**；唯一失效形态是**子控件在祖先 `objectName` 就位前完成 polish**（实测 C 例：`color` 规则不生效）。列表自身早 polish、label 后建（E 例）正常。`StyleSheetScope` 式运行期重装样式表**会把 C 例整平**（5 例全变 `#010203`），所以判据必须让样式表包住构造。真实主列表上运行期新建的 label **能**吃到 `QListWidget#mListWidget QLabel` 规则。 |
| 5 | 现役判据能接住什么 | `UI-S8` 对列表区域**零断言**，且**不 show 窗口、不装 qss**；相邻空列表用例（`UI-L6`/`UI-T3`/`UI-D7`）也没有「列表区域内有可见文案」的断言。`UI-S8` 可等量扩写，但必须先补 `show()+qWait` 与 `StyleSheetScope`，且新增叠层控件的 `objectName` 会动 §1.3 锚点集（34 → 35）。 |
| 6 | 960×540 与面板 300 px 的几何 | 主列表**视口宽 308 px**（常数：窗口从 960 到 1200 宽都不变；空列表无滚动条）；面板**视口宽 288 px**（空态无滚动条；有滚动条时 282，滚动条 6 px）。视口内居中叠层可用宽度 = 308 / 288（放进默认布局再减 18 → 290 / 270）。生产字体 16 px 下 `"No music in library"`=143 px、`"No music yet — add music to get started"`=314 px、`"Your library is empty. Use Add music to get started."`=392 px ⇒ 后两条在 308 px 内必然放不下。 |

## 1. 量测方法与可复现性

探针为一次性程序，放在 `build/research_probe/Probe.cpp`（`build/` 已被 `.gitignore` 忽略，**不入库**），
与生产同序装配：`QApplication` → 日志初始化 → `initCJKFont()`（复制 `app/main.cpp:124-162` 的方案 B/C）
→ `qApp->setStyleSheet(app/style.qss)` → `MainWindow(AppUiPorts{player=DummyPort, playerSignals=nullptr,
musicDirectory="Z:/sb_probe_missing_dir"})`。命令注入替身只实现 `PlayerCommandPort` 纯虚面，不构造 `PlayerController`。

链接口令与 `AppUiTests` 完全相同（`build/app/CMakeFiles/AppUiTests.dir/{includes_CXX,linkLibs}.rsp`），
因此量的是**同一份 `libapp_core.a`**，不是复制品。

```bash
# 编译（在 build/app 下，复用测试宿主的 include / link 响应文件）
g++ -std=gnu++11 -DQT_CORE_LIB ... @CMakeFiles/AppUiTests.dir/includes_CXX.rsp -c Probe.cpp
g++ Probe.o -o build/research_probe/probe.exe @CMakeFiles/AppUiTests.dir/linkLibs.rsp

# 运行（PATH 三重：dist/bin + Qt bin + mingw730_64/bin；stdout 重定向到文件）
PATH=... QT_QPA_PLATFORM=offscreen QT_PLUGIN_PATH=D:/Qt/5.14.2/mingw73_64/plugins ./probe.exe > run.log
# 探针把结果写 build/research_probe/out.txt（QTextStream, UTF-8），stdout 不作为证据来源
```

原始输出两份留档于 `build/research_probe/out_offscreen.txt` / `out_windows.txt`（不入库，数值已抄进本文）。

## 2. 事实 1：空视口的绘制路径

**源码**：`QListView::paintEvent`（Qt 5.14 `src/widgets/itemviews/qlistview.cpp`，函数约 L701）的
**唯一提前返回**是 `if (!d->itemDelegate) return;`；函数体没有任何 placeholder / 空模型分支。
空模型时 `intersectingSet()` 返回空向量，循环体不执行，只剩拖放/橡皮筋装饰。
换言之：**QListView 没有 `placeholderText` 这一层任何等价物**（Qt 的 `QLineEdit` 才有）。

**实测**（960×540，count==0，窗口已 show）：

```
FACT1 paintsAfterUpdate=1
FACT1 emptyViewport size=308x226 uniqColors=1 nonBgPixels=0 bg=#000000
FACT1 paintsWhileHiddenAfterUpdate=0
```

- 可见时 `viewport()->update()` → 1 次 `QEvent::Paint`（探针 eventFilter 安装到 `list->viewport()` 计数）。
- 隐藏时 `update()` 不派发 paint；但 **`QWidget::grab()` 会强制走 `paintEvent`**（见事实 1b）。
- 空白判定：整张图唯一颜色、非背景像素 0 ⇒ 没有默认占位、没有「No items」之类的内置文案。

### 1b. 自绘 vs 叠层在「未 show」时的差别（与判据写法直接相关）

```
FACT1b selfpaint visible paints=2 ... red=298
FACT1b selfpaint hidden afterUpdate paints=1 ... red=298        # grab 强制绘制
FACT1b hidden grab with overlay ... red=232                      # label 已 show 过
FACT1b hidden grab shownLabel red=76  neverShownLabel blue=0     # 从未 show 的 label 一个像素都没有
```

结论：`grab()` 在窗口隐藏时**仍会**调用 `paintEvent`，自绘手法在 grab 里稳定可见；
叠层 `QLabel` 只有在**曾经 `show()` 过**时才进入 grab（从未 show 的 label 在 grab 里 0 像素）。
⇒「叠层能否被断到」取决于代码有没有调 `label->show()`，与窗口是否可见无关；而 `isVisible()` 在窗口隐藏时恒 false。

## 3. 事实 2：伪首行的致命副作用（判死）

```cpp
QListWidgetItem *ph = new QListWidgetItem("No music in library", list);
ph->setFlags(Qt::NoItemFlags);
```

```
FACT2 countAfterPseudo=1 rowCount=1 flags=0 currentRow=-1 selected=0
FACT2 pseudo selectable=0 enabled=0 visualRect=0,0 308x33
FACT2 afterKeyDown currentRow=-1 selected=0
FACT2 afterClickPseudo currentRow=-1 selected=0
FACT2 pseudoPainted size=308x226 uniqColors=205 nonBgPixels=1209 bg=#000000
FACT2 afterClear count=0 ... uniqColors=1 nonBgPixels=0
FACT2 realRow=1 indexOfReal=0 count=2 clickedRow=1 currentRow=1
FACT2 setCurrentRow(0)-on-pseudo => currentRow=0
```

逐条：

1. **`count()` 必变**：0 → 1，`rowCount()` 同步。没有任何 flags 组合能让 `count()` 保持 0。
2. 取消 `ItemIsSelectable` / `ItemIsEnabled` 后：鼠标点它 `currentRow` 仍为 -1、`selectedItems()` 仍空、方向键 `Down` 也不会落到它 —— 这三条「看着还行」。
3. 但 **`setCurrentRow(0)` 不校验可选中性**：程序性调用把 `currentRow` 设到伪行（实测 0）。而
   `MainWindow::keyPressEvent` 的 Delete 分支读的就是 `mListWidget->currentRow()`
   （`app/mainwindow.cpp:903`）⇒ 焦点在列表时按 Delete 会 `requestRemoveTrack(0)`，删掉**第一条真曲目**。
4. **真行下标整体 +1**：首个真行 `list->row(real)==1`，而点击走 `mListWidget->row(item)`
   （`app/mainwindow.cpp:915`）⇒ 点第一条真曲目派发 `selectTrack(1)`（实测 `clickedRow=1`）。
   `renderPlayerViewState` 里 `index >= 0 && index < mListWidget->count()`（`app/mainwindow.cpp:1318`）
   与 `mListWidget->item(index)`、`mListWidget->setCurrentRow(index)` 同样全部错位：`currentTrackIndex==0`
   时播放标记会打在伪行上。
5. **伪行不是「看不见的模型物件」**：`Qt::NoItemFlags` 的项照样被委托画出来（1209 个非背景像素、205 种颜色），
   且 `::item` 的 `border-bottom` 分隔线也在 —— 视觉上就是一条多出来的空行。
6. 现役断言受影响清单（源码行号）：`AppUiTests.cpp:721/755/779`（`count()==1000`）、`:904`（`count()==0`）、
   `:2040`/`:2220`（面板条数 == 主列表条数）、`MainWindow` 自己的 `count()==expected`（`app/mainwindow.cpp:1343`，
   删除落点判定）与 `pendingRow < count()`（`:1345`）。

⇒ **伪首行载体应判死。** 它不是「多加一条数据」，而是改写了 `count()` 这个多批判据与生产逻辑共用的输入。

## 4. 事实 3：叠层 QLabel 的可判性

```
FACT3 beforeShow isVisible=0 isHidden=1        # 在已可见的列表上 new 出来的 label
FACT3 afterShow  isVisible=1 isHidden=0        # 调 show() 之后
FACT3 geom=0,0 308x226 textWidth=140 sizeHint=141x24 fontPx=16
FACT3 textColor=#000000 vs listPalette=#ffffff bgPix=#000000
FACT3 visibleInGrab ... uniqColors=76 nonBgPixels=829 bg=#25242a
FACT3 wrap sizeHint200=141x24 heightForWidth(200)=24
FACT3 afterResize viewport=308x406 labelGeom=0,0 308x226        # 手工 setGeometry 不跟随
FACT3 layout labelGeom=9,9 290x208 viewport=308x226             # 布局跟随（默认 9 px 边距）
FACT3 layout afterResize labelGeom=9,9 290x388 viewport=308x406
FACT3 overlay(parent=list) isVisible=1 pos=0,0 mapToViewport=-1,-1
FACT3 preShow overlay isVisible=0 isHidden=0 parentVisible=0    # 窗口 show 前
FACT3 postShow(no show on label) isVisible=1 isHidden=0         # 窗口 show 后自动可见
```

要点：

- **能断到的量**：`text()`、`geometry()`、`sizeHint()`、`font()`、`palette()`、`isVisible()`、`isHidden()`。
- **`isVisible()` 的三态语义**（实测）：
  1. 窗口未 show：任何子控件 `isVisible()==false`（即使 `isHidden()==false`）。
  2. 窗口已 show、label 在窗口 show **之前**创建：窗口 show 时 label 自动可见（`isVisible()==true`，无需 `label->show()`）。
  3. 窗口已 show、label 在**之后**创建：默认 `isHidden()==true`，必须显式 `label->show()` 才可见。**这是最容易踩的一条**：
     `new QLabel(viewport())` 之后直接断言 `isVisible()` 会恒 false。
- **parent 选择**：取 `viewport()` 时 `setGeometry(viewport()->rect())` 正好铺满；取列表自身时同一矩形的左上角落到 `(-1,-1)`
  （`QAbstractScrollArea` 1 px 边框/内容偏移），会压到边框上。
- **重定位**：手工 `setGeometry` 后窗口 resize 不跟随（308x226 尺寸不变、视口变成 308x406）；
  在 `viewport()` 上装布局则自动跟随（默认 9 px 边距，可用宽 290）。
  ⇒ 选「视口内子控件」这条载体时，必须在列表的 `resizeEvent`（或 viewport 的 eventFilter）里重设 geometry，或改走布局。
- **颜色陷阱（重要）**：列表的 qss 写了 `QListWidget#mListWidget { color: white }`（`app/style.qss:15`），
  但**该颜色不向下继承给叠层 QLabel**：实测 label 的 `WindowText` 是 `#000000`（列表自身 palette 是 `#ffffff`）。
  在 `#25242a` 的深色底上，黑字几乎不可见（grab 里仍有 829 个非背景像素 ⇒ 像素断言会「假绿」）。
  在真实主窗口上追加 `QListWidget#mListWidget QLabel { color: #00ff00; }` 后实测 label 变 `#00ff00`，删掉规则又回 `#000000`
  ⇒ 「前景色 = qss 声明值」是一个**可红可绿**的判据。
- **溢出语义**：QLabel 不做省略号（`QLabel` 无 elide）。`wordWrap=false` 时超宽文本被直接裁掉；`wordWrap=true` 时换行
  （实测 `heightForWidth(200)==24`，因为样本在 200 px 内放得下）。若产品要省略号，必须在代码里 `QFontMetrics::elidedText`
  后 `setText`，或改用自绘。

## 5. 事实 4：qss 作用域 × 构造顺序

规则：`QListWidget#probeList QLabel { color: #010203; }`，探针四/五种构造形态，全部在 `qss` 之下：

```
FACT4 A(parented, name-after, label-after)          color=#010203
FACT4 B(label-before-name)                          color=#010203
FACT4 C(label-polished-before-name)                 color=#000000   # 失效
FACT4 D(no-parent)                                  color=#010203
FACT4 E(list-polished-before-name, label-after)     color=#010203
FACT4 afterReinstall A=#010203 B=#010203 C=#010203 D=#010203 E=#010203
FACT4 realWindow labelColor=#00ff00 visible=1
FACT4 realWindow afterRestore color=#000000
```

结论（与 #493 的形态同源但落点不同）：

1. **有父构造不会**让祖先选择器失效（A、B 两例均命中）。
2. 唯一失效条件：**该子控件自身的 `ensurePolished()` 早于祖先的 `objectName` 就位**（C 例）。此时
   `QStyleSheetStyle` 已按「无匹配」缓存了 label 的样式；之后改名字不 re-polish。
3. 列表**自身**早 polish 不影响后建的 label（E 例命中）。
4. `StyleSheetScope` 式运行期**重装**样式表会 re-polish 全部控件，把 C 例的缺陷**整平**（五例全命中）
   —— 与 #493（`UI-L11`）的教训一致：**判据若只把样式表包在断言处，缺陷态会恒绿**。
5. 真实主列表上，运行期新建的 label **能**吃到 `#mListWidget QLabel`（`#00ff00`），移出规则立即回黑（`#000000`）。

### 「判据必须怎么写才不恒绿」（具体写法）

- **夹具**：用真实 `MainWindow`（不是自建的 `#probeList` 容器），`StyleSheetScope(style.qss)` **包住窗口构造**，
  并在构造前 `QVERIFY(!qApp->styleSheet().isEmpty())`（`UI-L11` 既有写法，`AppUiTests.cpp:1123-1133`）。
- **断言三件套**，缺一即假绿：
  1. `label->isVisible()`（要求用例先 `w->show()` 且实现里 `label->show()` 过）；
  2. `label->palette().color(QPalette::WindowText)` **等于 qss 声明的值**（例如 `color: white` ⇒ `#ffffff`），
     或至少 `!=` 列表背景色 —— 只查 `findChild<QLabel*>() != nullptr` 会在 label 隐藏、黑字黑底时全绿；
  3. `label->text()` 逐字等于 §1.4 锁定的英文文案（全大写档 / 无标点）。
- **不要用像素采样**：offscreen 下 `viewport()->grab()` 的背景不可靠（本探针空视口 grab 得到 `#000000`，
  而 `§9.7.2` #466 注记也记过「取不到 QSS 背景、基色为白」）。像素只能作辅助证据，不能作通过条件。
- **不要断言 `sizeHint()` 与视口等宽**：叠层 label 铺满视口是 `setGeometry` 的结果，不是 `sizeHint` 的结果。

## 6. 事实 5：现役判据能接住什么

| 用例 | 位置 | 断言 | 对「列表区域有可见文案」缺什么 |
|---|---|---|---|
| `UI-S8` `s8_empty_list_defaults` | `AppUiTests.cpp:601-616` | `addMusicDirectory==1`；标题 `—`；subtitle `IDLE`；`mDurationLabel`/`mPositionLabel` `00:00`；`btn_play->isChecked()==false` | 列表区域**零断言**；且**不 `show()` 窗口、不装 qss、无 `qWait`** |
| `UI-L6` `l6_missing_music_dir_no_scan_no_modal` | `:895-911` | `addMusicDirectory==0`、`count()==0`、无弹窗、`dir not exist` 日志 | 只断条数，不断「空态有文案」；窗口不 show |
| `UI-T3` `t3_empty_list_transport_clicks_no_change` | `:1210-1231` | 三个传输按钮点击的命令次数、标题 `—`、顶层窗口数不变 | 同上 |
| `UI-D7` `d7_empty_playlist_closes_panel` | `:2576-2599` | 清空后 `btn_menu` 禁用、面板 `!isVisible()` | 面板空态**不可达**（见 §7），无文案断言 |
| `UI-L1`/`UI-S11`/`UI-S12` | `:721/755/779` 等 | `count()==1000`、首项实例、角色标记 | 全部依赖 `count()`，伪行即红 |
| `UI-M8`/`UI-LIB4`/`UI-D8` | `:2352/2750/2623` 等 | `currentRow()` 的精确值（0/1/2/3） | 依赖下标，伪行即红 |

- `kAnchors`（`AppUiTests.cpp:73-80`）**没有**任何空态叠层控件；`§1.3` 现役 34 个锚点。
- **`UI-S8` 能否等量扩写**：夹具已是「空列表 + 注入一帧」，可以就地扩写（#490 先例是改写 `UI-L8`），
  但需要三处改动：① `w->show()` + `QTest::qWait`；② `StyleSheetScope` 包住构造（否则样式表缺席，
  label 颜色/可见性都测不到生产态）；③ 新增叠层控件的 `objectName` 进入 `kAnchors` ⇒ §1.3 由 34 变 35。
  这是**规格改动**，不是纯实现改动；若不新增锚点，只能新增一条独立用例并复用已有锚点（例如用 `mListWidget` 下
  `findChild<QLabel*>()` 而不用 objectName 定位——但那会让判据依赖「第几个 QLabel」，不推荐）。

## 7. 事实 6：几何（960×540 与面板 300 px）

| 场景 | 控件 | 视口 | 说明 |
|---|---|---|---|
| 主窗口 960×540（最小尺寸） | 主列表 `310×228` | **`308×226`**（windows 平台 `308×227`，行高差 1 px） | 空列表无滚动条；宽度 = 310 − 2×1 px 边框 |
| 主窗口 1200×720（默认尺寸） | 主列表 `310×408` | `308×406` | **宽度恒定 308**：左栏固定 310，高度才是弹性的 |
| 面板 300×260（空态） | `mPanelList` `288×227` | **`288×227`** | 300 − 2×6 px `contentsMargins`；空态无滚动条 |
| 面板（有滚动条） | `288×227` | `282×227` | 滚动条实测 **6 px**（#493 的 qss 生效） |

视口内居中叠层的可用宽度（左右各 0 边距）：主列表 **308 px**，面板 **288 px**；
若叠层放进 `viewport()` 上的默认布局（`QVBoxLayout` 默认 contentsMargins 9）：**290 / 270 px**。

生产字体（`Microsoft YaHei UI`，主列表 16 px Medium / 面板 13 px）下的文本宽度：

| 文案 | 16 px | 13 px |
|---|---|---|
| `No music in library` | 143 | 116 |
| `No music yet — add music to get started` | 314 | 255 |
| `Your library is empty. Use Add music to get started.` | 392 | 317 |
| `Add music to start listening` | 209 | 169 |

判读：**308 px 下第一条放得下，第二、三条必然放不下**（超出 6 px / 84 px）；面板 288 px 下 13 px 的三条都放得下，
第四条（317）不放。QLabel 不省略 ⇒ 超宽即裁切（`wordWrap=false`）或换行（`wordWrap=true`，行高增加，需自己撑高度）。

## 8. 过程中发现、会影响 #501 的意外事实

1. **offscreen 下 `QFontDatabase().families() == 0`**（Windows 的 offscreen 插件不枚举系统字体）。
   后果：① 生产 `initCJKFont()` 会退化到**捆绑 ttc**（`Noto Sans CJK JP`，实测 `id=0`，families 10 个），
   而 `windows` 平台下同一函数命中 `Microsoft YaHei UI` —— 两套字体的度量不同（例：`"No music yet — …"`
   在 16 px 下 YaHei 314 / Noto 320，长句 392 / 416）。② `AppUiTests` 的 `main()` **根本不调用 `initCJKFont()`**，
   所以测试宿主的列表字体既不是 YaHei 也不是 Noto，而是 Qt 默认回退（探针未装载 ttc 时测得 `Helvetica`，
   同一句 16 px 宽 304）。⇒ 任何「文本像素宽度」判据在 offscreen 与生产之间不可迁移，只能断言
   `viewport()->width()` 与 `list->font()` 这两个**同源**量（`UI-L8` 的既有口径）。
2. **`grab()` 在 offscreen 下不能当像素判据**：空视口 grab 基色 `#000000`（窗口 QSS 背景 `#25242a` 没被画进去），
   与 `§9.7.2` #466 注记的「取不到 QSS 背景、基色为白」同型。只有控件自己画了不透明背景（如设置了 qss 的 label）
   时 grab 才带上 `#25242a`。⇒ 像素采样的「通过与失败」都不可信。
3. **qss 的 `color` 不继承给子控件**：`QListWidget#mListWidget { color: white }` 只作用于列表自身
   （委托用 `option.palette` 取到白），运行期新建的 `QLabel` 仍是 `#000000`。空态叠层若不加自己的 `color` 规则，
   在 `#25242a` 底上就是黑字黑底（对比度约 1.1）——而 `isVisible()` 与「非背景像素数」都会为真。
4. **面板空态在用户路径上不可达**：`d7_empty_playlist_closes_panel`（`:2576`）已锁「列表清空 ⇒ 面板关闭」，
   且空列表时 `btn_menu` 禁用。⇒ 若 #501 讨论面板的空态载体，先确认它有没有可达的呈现时刻（主列表是每个安装用户的
   首屏，面板不是）。
5. **`UI-S8` 的运行环境比看上去更「裸」**：整个 `s8` 不 `show()`、不装 `style.qss`、无 `qWait`；
   套件的 `StyleSheetScope` 只在 `AppUiTests.cpp:1123/1594/1657` 三处使用。任何向 `UI-S8` 追加的视觉断言，
   都必须同时补 `show()` 与样式表作用域，否则测的是「Qt 默认白底黑字」而不是生产外观。
6. **叠层 label 不 show 就不存在**：`new QLabel(viewport())` 在已可见窗口上默认 `isHidden()==true`。
   如果 #501 选叠层载体，实现里漏掉 `show()`（或改用布局后忘了 `addWidget` 会隐式 show）会让判据恒 false，
   而 UI 上空态永远不出现——这是「实现缺陷」与「判据缺陷」叠加的双向风险。

## 9. 复现与留档

- 探针源码与输出（本地、不入库）：`build/research_probe/{Probe.cpp,out_offscreen.txt,out_windows.txt}`。
- 关键生产源码：`app/mainwindow.cpp:340-360`（构造：无父 `new QListWidget()`、`objectName`、字体）、`:422-436`（最小尺寸 / 布局）、
  `:595-596`（窗口最小 960×540 / 默认 1200×720）、`:903`（Delete 读 `currentRow()`）、`:915`（点击读 `row(item)`）、
  `:1309/1318/1343`（`count()` 参与重建与落点）；`app/popuppanel.cpp:199-235`（面板列表无父构造）；`app/style.qss:13-18`（`color: white`）。
- Qt 源码依据：`qtbase 5.14 src/widgets/itemviews/qlistview.cpp` 的 `QListView::paintEvent`（唯一提前返回 `!d->itemDelegate`，
  无任何 placeholder 分支）。
