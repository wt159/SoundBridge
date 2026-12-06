# URL 入口 UI 事实（2026-12-06 时点快照）

> 来源：地图 [#417](https://github.com/wt159/SoundBridge/issues/417) / 研究票 [#418](https://github.com/wt159/SoundBridge/issues/418)。分支 `research/url-entry-ui-facts`。
> **行号会漂移，冲突一律以源码为准。** 每条结论标注「实证」（源码可指认 / 用例已跑）或「推断」（Qt 语义或代码路径推导，未实测）。

## 0. 结论摘要

1. SDK 侧 URL 能力已完整（P0/P2/P3），app 侧唯一缺口 = 拖放谓词 + 一个输入控件；`PlayerCommandPort` 与 `soundbridge::Player` 均零改动。
2. **失败面在 UI 层不可分**：`HttpSource` 只有 `OK` / `NO_INIT` 两个初始化状态，`https://` 无 TLS、DNS 失败、`404`、服务端不支持 `Range` 全部塌缩成同一 `detail`。要给出准确提示，UI 预检是唯一路径。
3. 既有拖放拒绝判据的样本是 `https://`，因此**只放行 `http://`、继续拒绝 `https://`** 时该判据与用例零改动。
4. LIVE 的 `durationMs == 0` 呈现已自洽，UI 不需要任何新行为。

## 1. 注入缝形状

- **实证**：`AppUiPorts` 为 4 字段（`player` / `playerSignals` / `musicDirectory` / `selector`），`app/playerport.h:93-102`；`UiSelectionProvider` 是双 `std::function` 结构体（`selectFiles` / `selectDirectory`），空函数 ⇒ 生产路径弹 `QFileDialog`（`app/playerport.h:85-90`）。
- **实证**：`PlayerCommandPort` 共 20 个方法，`addTrack(const std::string &)` 已在列（`app/playerport.h:59`），`PlayerController` 直通 `m_player->addTrack(path)`（`app/playercontroller.cpp:86-89`）。
- **实证**：测试注入方式是直接赋值 `ports.selector.selectFiles = ...`，再点浮层按钮（`app/tests/AppUiTests.cpp:1865-1875`）。
- **结论**：URL 输入可沿用同一形状（一个 `std::function<QString()>`），**不新增构造参数**；空函数 ⇒ 生产路径显示输入 UI，注入空串表示取消，与 `selectFiles` 返回空列表同构。

## 2. 浮层承载文本输入

- **实证**：`PopupPanel` 构造即 `QWidget(anchor->window(), Qt::Popup)` + `setFocusPolicy(Qt::StrongFocus)`，`popup()` 末尾 `setFocus(Qt::PopupFocusReason)`（`app/popuppanel.cpp:28-37 / 62-73`）。
- **实证**：`PopupPanel::keyPressEvent` 只拦 `Key_Escape`（`hide()` + `accept()`），其余交 `QWidget::keyPressEvent`（`app/popuppanel.cpp:110-118`）。
- **推断**：`QLineEdit` 获得焦点后不消费 Esc（`QLineEdit::keyPressEvent` 对 Esc 走默认拒绝），事件冒泡到面板仍会关闭浮层。**未实测**，执行票第一项应做最小探针确认；若不成立，需在面板内装事件过滤器，而不是放弃 `PopupPanel`。
- **实证**：offscreen 下 `QTest::keyClick(popup, Qt::Key_Escape)` 已在 3 处既有判据中成立（`app/tests/AppUiTests.cpp:1253 / 1281 / 1545`）。
- **实证**：既有浮层判据**不依赖真实键入**：`findChild` 取控件 + 直接点按钮 / `QMetaObject::invokeMethod`（`app/tests/AppUiTests.cpp:1831-1851`）。
- **结论**：文本输入判据可用 `setText()` + 点确认驱动，无需键盘焦点；只有 Esc 用例需要面板自身持焦点。

## 3. 拖放现状

- **实证**：单一谓词 `hasOnlyLocalFileUrls`，被 `dragEnterEvent`（`app/mainwindow.cpp:1048-1056`）与 `dropEvent`（`:1058-1062`）共用；任一非本地 URL ⇒ `false`（`:121-133`）。
- **推断**：`QUrl::toLocalFile()` 对非本地 URL 返回空串，`QFileInfo("")` 既非文件也非目录 ⇒ 现有循环会把它计入 `ignored`（`:1067-1082`）。**若只放宽谓词而不加 URL 分支，`http://` 会被显示成 `N FILES IGNORED - UNSUPPORTED FORMAT`**，语义错误。
- **实证**：谓词第一分支要求 `mimeData->hasUrls()`，只带 `text/plain` 的拖入今日直接拒绝。
- **推断**：`text/uri-list` 会被 `hasUrls()` / `urls()` 认到（Qt 文档语义），浏览器拖链接属于此类；纯文本选区拖入不属于。
- **实证**：既有 LIB9 用例的拒绝样本是 `https://example.com/a.mp3`（`app/tests/AppUiTests.cpp:2077-2081`）⇒ 只放行 `http://` 时该断言不需要改动。
- **实证**：`dropEvent` 顺序固定「先文件后目录」（`app/mainwindow.cpp:1084-1090`），URL 若放行必须决定插在这条序列的哪一段。

## 4. SDK 侧 URL 行为

- **实证**：`deriveMusicId` 对 `http(s)://` 原样返回，不做任何归一化（`sdk/MusicPlayList.cpp:253-262`）。
- **实证**：`parseFileName` 仅当 `http://` / `https://` 前缀时先剥 `?#` 再取最后一点；本地文件名中的 `#` 不剥（`sdk/MusicPlayList.h:43-75`；用例 `sdk/test/unit/test_http_source.cpp:545-560`）。
- **实证**：曲目名链路 = `MusicIndex.name = fileProperties.fileName`（`sdk/MusicPlayer.cpp:1115-1117`）→ `TrackInfo.name`（`sdk/player_impl.cpp:70-90`）→ `PlayerController::m_viewState.playlist` → `title = playlist.at(currentIndex)`（`app/playercontroller.cpp:290`）。**URL 在列表与正在播放区显示的就是尾段文件名（已剥 query/fragment），不是完整 URL。**
- **实证**：`artist` / `album` 在 `app/` 与 `sdk/player_impl.cpp` 中**无任何赋值点**（grep 零命中）⇒ 恒为空串；这是全局现状，不是 URL 特有缺陷。
- **实证**：`.m3u8` / `.mpd` 在 `HttpSource::probe` 第一步被拒且**不联网**（`sdk/extractor/HttpSource.cpp:276-290 / 619-622`）；`.mpd` 在分派层走 `HttpSource`（`sdk/MusicPlayList.cpp:924 / 965`），`.m3u8` 走 `UrlSource` 头部嗅探。

## 5. 失败面可区分性

- **实证**：`HttpSource::m_initCheck` 初始 `NO_INIT`、探测成功才置 `OK`，`initCheck()` 只返回该字段（`sdk/extractor/HttpSource.cpp:600 / 635 / 647-650`）。**所有网络失败同一状态。**
- **实证**：`openFailureDetailForStatus` 把 `NO_INIT` 映成 `"open failed: not found"`，并由 `MusicPlayList` 同时填 `detail` 与 `cause`（`sdk/MusicPlayList.cpp:43-55 / 976-982`）。
- **结论**：`https://` 无 TLS、DNS 失败、`404`、服务端忽略 `Range`、`Accept-Ranges: none` 在 UI 侧**不可分**，只能落到 `FILE CANNOT BE OPENED`。
- **实证**：伪清单 / 坏清单有专有 `detail`（`"playlist content has neither VOD nor LIVE features"`，`sdk/MusicPlayList.cpp:937`），但 §5.2 后缀规则 1（`path` 非空 ⇒ 显式命令失败）只显示基础文案，**该 detail 不外显**。
- **实证**：显式失败判别键 = `trackIndex < 0` 且 `path` 非空（`app/playercontroller.cpp:41-66` 注释 + `lib11` 用例）。
- **影响**：要给出「当前构建不支持 https」这类准确提示，**只能 UI 预检**；否则一律 `FILE CANNOT BE OPENED`（对用户是「打不开」，不是「不支持」）。

## 6. LIVE 零改动假设

- **实证**：`mDurationSlider->setRange(0, durationMs / 1000)`（`app/mainwindow.cpp:1287`），`formattedDuration = formatTime(durationMs)`（`app/playercontroller.cpp:287-288`）⇒ `durationMs == 0` 时时长为 `00:00`、滑杆 `maximum == 0` 不可拖。
- **实证**：`UI-S*` / `UI-T*` 判据全部由注入的 `PlayerViewState` 驱动，不依赖真实时长。
- **结论**：LIVE 不需要任何新增 UI 行为就能「不显示错东西」。LIVE 徽标 / 走马灯属视觉新增，按 #417 界外处理。

## 7. 底座容量

- **实证**：`sdk_app_ui_tests` 为第 15 个目标、`TIMEOUT 120`、`QT_QPA_PLATFORM=offscreen`（`doc/app-ui-spec.md` §9.7.1）。
- **实证**：`kAnchors` 是测试内常量集合，`v6_qss_selectors_stay_within_anchors` 做集合比对（`app/tests/AppUiTests.cpp:54-62 / 1188-1191`）⇒ **新增锚点必须同步追加该常量，否则 v6 直接红**。这是实现期必改项，不是规格项。
- **实证**：`FakeCommandPort` 记录 `name` + `args`（`app/tests/FakeCommandPort.hpp`），足以断言「URL 字符串原样下发 `addTrack`」。
- **结论**：不新增 ctest 目标即可承载全部判据；无 `TIMEOUT` 变更需求。

## 8. 对裁决的直接影响

| 待裁项 | 事实约束 |
|---|---|
| 入口机制 | `PopupPanel` 可挂子控件；文本判据可 `setText` 驱动；Esc 冒泡是唯一未实测项 |
| 校验分层 | 失败面不可分 ⇒ `https://` / `.mpd` 必须 UI 预检才能给准确提示；其余统一基础文案 |
| 拖放放行 | 只放行 `http://` 时 `UI-LIB9` 零改动；放宽后必须为 URL 单开分支，否则被计入 `IGNORED` |
| 文案档 | 现成 `FILE CANNOT BE OPENED` 可复用；要区分「不支持 https」必须新增档 |
| LIVE | 零改动自洽，不需要新判据 |

## 9. 未验证项（留给执行票首轮）

1. `QLineEdit` 在 `Qt::Popup` 内持焦点时，Esc 是否冒泡到 `PopupPanel`（若不成立 → 事件过滤器，不换底座）。
2. `QMimeData::setUrls({QUrl("http://...")})` 走 `dropEvent` 的实际分支（推断会被谓词拦下）。
3. 真实 `404` / DNS 失败时 `onError` 的 `detail` 与 `path` 逐字值（决定 §5.2 判别键是否稳定）。
