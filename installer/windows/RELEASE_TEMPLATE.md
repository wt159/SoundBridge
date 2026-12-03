# SoundBridge {{VERSION}}

<!--
发布正文模板（doc/distribution-spec.md §7.6）。六段固定结构，顺序不可变：
安装 / 变更 / 已知限制 / 许可与源码 / 校验 / 已知风险。
占位符由 release-windows.yml 的 build job 替换：
{{VERSION}} / {{CHANGELOG}} / {{TAG}} / {{STAGE_MB}} / {{ZIP_MB}} / {{SETUP_MB}}。
否决手写 docs/release-notes/<ver>.md：两个入口等于两个真相源。

文末「发布验收」一节**不计入六段**：它是 §8.3 要求的 M1–M8 人工勾选清单，只服务
草稿内部流转（全部勾完且 M8 通过才允许转公开），不属于面向用户的正文。
-->

## 安装

两种形态，同一份二进制自适应（包内有无 `portable.marker` 决定状态落点）：

- **便携版**（`SoundBridge-{{VERSION}}-win64-portable.zip`）：解压到任意可写目录，
  双击 `SoundBridge.exe`。设置写入 `<exe>\SoundBridge\SoundBridge.ini`，不碰注册表；
  日志写入 `<exe>\log`。把音乐放进 `<exe>\music\` 即开箱可用。
- **安装版**（`SoundBridge-{{VERSION}}-win64-setup.exe`）：per-user 安装，**免 UAC**，
  默认落点 `%LOCALAPPDATA%\Programs\SoundBridge`。设置写入注册表
  `HKCU\Software\SoundBridge\SoundBridge`；卸载默认保留设置。

## 变更

{{CHANGELOG}}

## 已知限制

- 未做代码签名：首次运行**可能**触发 SmartScreen 警告（取决于系统信誉与下载来源），需点「更多信息 → 仍要运行」。
- 无应用图标（仓库零 `.ico`），exe 与安装器使用默认图标。
- 不注册文件关联：Win10+ 请在「设置 → 默认应用」里手动选择。
- 便携态设置文件是 ini，`QStringList` 按逗号分隔存读：收藏/曲库路径里若出现
  `, ` 会被拆成两条（安装态不受影响）。
- 无自动更新、无崩溃上报。
- 卸载器的静默模式（`uninstall.exe /S`）**不返回可用退出码**：NSIS 卸载器会把自己复制到
  `%TEMP%` 再执行，调用方拿到的是 launcher 的 `0`。判断「运行中卸载被拒绝」或「清理未完成」，
  请看卸载后的实际状态（程序目录、卸载键与 `uninstall.exe` 是否还在），不要看退出码。
- 体积（未压缩）：stage {{STAGE_MB}} MB / 便携 zip {{ZIP_MB}} MB / 安装器 {{SETUP_MB}} MB；
  契约预算为 70 / 36 / 28 MB（`doc/distribution-spec.md` §3.5）。超出预算属于已知偏差，
  按 §3.5 第 4 条公开说明，不做「用户看不出但会出事」的减法。

## 许可与源码

- 本程序自身以 MIT 分发，全文随包（`LICENSE`）。
- 第三方组件通知随包：`THIRD-PARTY-NOTICES.txt`（纯文本）；逐字全文在 `licenses/`。
- 动态链接 Qt 5.14.2 与 FFmpeg 4.4.4（LGPL-3.0-or-later）。**可重链接**：用同接口的
  修改版 DLL 覆盖安装目录中的同名文件，程序下次启动即使用新库（不校验签名或哈希）。
- 对应源码：https://github.com/wt159/SoundBridge/releases/tag/src-deps-v1
  （含 `SHA256SUMS` 与 `BUILDING.txt`，写明 FFmpeg 的 configure 行且声明未修改上游）。

## 校验

下载三个文件后，在任意有 `sha256sum` 的机器上复验：

```
sha256sum -c SHA256SUMS.txt
```

`SHA256SUMS.txt` 覆盖 zip 与 setup，不含源码归档（源码在 `src-deps-v1`）。

## 已知风险

- 只保证完整性，不保证可复现构建：zip 哈希会随构建环境变化。
- Release 构建去掉了 DWARF，线上崩溃无法符号化（无符号包）。
- Qt 5.14.2 已 EOL；升级另起 effort。
- AAC / MP3 解码不受 LGPL 覆盖，公开分发存在专利风险（本项目不处置）。

---

## 发布验收（人工，转公开前逐条勾选）

> 本节不计入「六段」：它是 `doc/distribution-spec.md` §8.3 的 M 类清单，只服务草稿
> 内部流转。**全部勾完且 `PKG-M8` 通过才允许把本草稿转为公开。**

前置：一台干净机器（无 Qt / MinGW / VC++ 运行库），Win10 22H2 与 Win11 各一次。

- [ ] `PKG-M1` 干净机器双击便携版可直接运行；日志首行含 `qVersion()` 且与预期 Qt 版本一致 —— 留证：日志首行截图
- [ ] `PKG-M2` SmartScreen 首启表现如实记录（有无「更多信息 → 仍要运行」），登记不消除 —— 留证：截图
- [ ] `PKG-M3` 安装落点 `%LOCALAPPDATA%\Programs\SoundBridge`；开始菜单有项；桌面默认不建；全程无 UAC —— 留证：截图 ×2
- [ ] `PKG-M4` 形态隔离：同机先安装再解压 zip ⇒ 两形态状态互不污染（便携版不写注册表，安装版不读 ini） —— 留证：注册表导出 + ini
- [ ] `PKG-M5` 覆盖升级保留数据；运行中跑安装器 ⇒ 提示退出且不杀进程 —— 留证：截图 + 日志
- [ ] `PKG-M6` 卸载后残留审计：程序目录与卸载键消失；设置键保留是刻意的；`licenses/` 随目录删除 —— 留证：注册表导出 + 目录列表
- [ ] `PKG-M7` 安装态首次启动不扫进程工作目录：曲库为空 ⇒ 列表为空、无告警；日志无「扫描 cwd」 —— 留证：日志
- [ ] `PKG-M8` 公开前法务闸门：`#401` 已关闭（人工裁定），否则本草稿不得转公开 —— 留证：票状态
