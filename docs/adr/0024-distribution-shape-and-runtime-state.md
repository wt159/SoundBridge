# 0024 双产物 + 同一二进制自适应形态，状态落点分治

- 状态：已接受
- 日期：2026-12-02
- 来源：[地图：打包与分发（Windows 可发布全链路）](https://github.com/wt159/SoundBridge/issues/390)、裁决票 [交付形态与安装器行为](https://github.com/wt159/SoundBridge/issues/394) 与 [运行期状态落点](https://github.com/wt159/SoundBridge/issues/395)。规格落点 [`doc/distribution-spec.md`](../../doc/distribution-spec.md) §4 / §5。

## 背景

要同时交付便携版与安装版，最直接的做法是两套构建。但那会让「zip 能跑、安装版不能」这类漂移成为可能，而这类漂移只能在用户机器上暴露。

真正不可逆的部分不是产物形态，而是**运行期状态写到哪里**：

- 现状 `QSettings` 全走无参构造 ⇒ Windows 写 `HKCU\Software\SoundBridge\SoundBridge`。本机实测该键**真实存在**（`window` / `playback` / `library` 四个子键），是从构建树跑便携版把状态漏进注册表的直接证据。
- 便携版语义要求「拷走即走、不留痕」，与写注册表直接冲突。
- 一旦用户开始用，状态位置再改就是数据迁移问题。

另有一个前提在裁决过程中被推翻：票面假设「装到 `Program Files` 目录不可写，日志与曲库探测要迁移」。per-user 安装到 `%LOCALAPPDATA%\Programs\SoundBridge` 后该前提不成立——安装目录对当前用户可写。

## 决策

1. **双产物、同一 stage**：便携 `…-portable.zip` 带 `portable.marker`，安装器 `…-setup.exe` 不带。两套产物只差一个文件，**不存在第二份构建**。
2. **形态判定 = `<exe>/portable.marker` 是否存在，缺省为安装态。** fail-safe 方向刻意如此：marker 丢失时宁可把状态落到 `%APPDATA%`，也不往可能不可写的目录写。
3. **状态落点分治**：安装态保持 `HKCU\Software\SoundBridge\SoundBridge`（**零改动**）；便携态 `IniFormat` 到 `<exe>\SoundBridge\SoundBridge.ini`。六处无参 `QSettings` 一行不改，只在启动期加 `setDefaultFormat` + `setPath` 两行。
4. **安装态不改用 `%APPDATA%` 下的 ini。** 理由是硬的：`QStringList` 在 `IniFormat` 下按逗号分隔存读，而 `library/favorites` 存的是绝对路径——Windows 文件名合法含逗号，路径里出现 `, ` 就会被切成两条。便携态接受同一条限制并登记为已知代价。
5. **日志两形态都留 `<exe>/log`**，仅在不可写时兜底 `%LOCALAPPDATA%\SoundBridge\log`。不对称是刻意的：日志是诊断产物、跟二进制走；状态必须活过卸载。
6. **曲库根：安装态不做默认探测。** 便携态两级探测（`<exe>/music` → `<exe>/../../music`）不变；安装态前两级（注入 > 键）相同，但无默认探测 ⇒ 空根、不扫描、不告警。**必须同时给 `scanLibraryRoot()` 补空根守卫**——启动路径 `app/mainwindow.cpp:919→922` 没有，而 `QDir("").absolutePath()` 会落到进程工作目录且 `.exists()` 为真。
7. **安装器 = NSIS 3.10 + MUI2 + LZMA solid，per-user 免 UAC**，装到 `%LOCALAPPDATA%\Programs\SoundBridge`，卸载登记 `HKCU\…\Uninstall`；开始菜单必建、桌面默认不勾；覆盖升级保留数据；卸载默认保留设置；运行中提示退出而不杀进程；不做文件关联。
8. **便携包剔除 `music/` 回归素材**（74 MB / 28%），改放 `music/README.txt` 占位，使一级探测（`<exe>/music`）必然命中。

## 考虑过的替代方案

**两个构建变体（`SoundBridge.exe` / `SoundBridge-portable.exe`）。** 包内多一个 exe，测试矩阵翻倍，而两者 99% 代码相同；「同一二进制」让「便携版的行为」与「安装版的行为」永远在同一份产物上被验证。

**按目录可写性推断形态。** 可写性随 ACL、只读 U 盘、OneDrive 占位而变，同一二进制在不同机器走不同分支，故障无法复现。marker 是显式声明，可被测试构造。

**便携态也写注册表（只改 `setPath` 到 exe 目录）。** 注册表没有「跟着目录走」的语义：拷到另一台机器状态仍在原机器，且卸载无法清理。便携语义要求文件。

**安装态也转 `%APPDATA%` 下的 ini。** 见决策 4 的逗号切分。

**装到 `Program Files`（per-machine，需 UAC）。** 需要管理员权限，且目录不可写会连带要求日志与曲库探测重新设计；无企业分发需求，收益为零。

**用 Inno Setup / WiX。** CI 镜像三样都预装（NSIS 3.10 / Inno 6.7.1 / WiX 3.14），但 WiX 的 per-user MSI 复杂且无企业需求；Inno 的脚本抽象层对本项目无额外价值；NSIS 最贴近「一个 stage 目录 → 一个安装包」的形态。

## 后果

- 便携版状态不落注册表，卸载/拷走即无痕；安装版状态活过卸载（默认策略）。
- 安装目录可写 ⇒ 日志与 `music/` 探测在安装态天然可用，「`Program Files` 不可写」的压力不存在。
- `AppUiTests` 的默认探测用例现在依赖 marker，必须改为用例内自建/自删，并新增一条安装态用例（断言 `addMusicDirectory` 零调用）。
- 便携态有一条已知限制（逗号路径在 `QStringList` 里被拆），登记不修。
- 安装器不签名 ⇒ SmartScreen 首启警告；卸载器签名需要「编译 → 装临时目录 → 签名 → 再编译」两遍，是将来加签名的真实成本。
