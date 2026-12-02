# SoundBridge {{VERSION}}

<!--
发布正文模板（doc/distribution-spec.md §7.6）。六段固定结构，顺序不可变：
安装 / 变更 / 已知限制 / 许可与源码 / 校验 / 已知风险。
占位符由 release-windows.yml 的 build job 替换：{{VERSION}} / {{CHANGELOG}} / {{TAG}}。
否决手写 docs/release-notes/<ver>.md：两个入口等于两个真相源。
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

- 未做代码签名：首次运行会出现 SmartScreen 警告，需点「更多信息 → 仍要运行」。
- 无应用图标（仓库零 `.ico`），exe 与安装器使用默认图标。
- 不注册文件关联：Win10+ 请在「设置 → 默认应用」里手动选择。
- 便携态设置文件是 ini，`QStringList` 按逗号分隔存读：收藏/曲库路径里若出现
  `, ` 会被拆成两条（安装态不受影响）。
- 无自动更新、无崩溃上报。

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
