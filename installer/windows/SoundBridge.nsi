; SoundBridge Windows 安装器（doc/distribution-spec.md §5，裁决 #394）
;
; 选型与落点：NSIS 3.10 + MUI2 + LZMA solid + Unicode；per-user 安装、免 UAC，
; 装到 %LOCALAPPDATA%\Programs\SoundBridge。不做文件关联（Win10+ 由用户在
; 「默认应用」显式选择，安装器写入只会污染「打开方式」）。
;
; 构建（CI 与本地一致）：
;   makensis /INPUTCHARSET UTF8 /DAPP_VERSION=0.1.0 ^
;            /DSTAGE_DIR=<repo>\package\SoundBridge_portable ^
;            /DOUT_FILE=<repo>\package\SoundBridge-0.1.0-win64-setup.exe ^
;            installer\windows\SoundBridge.nsi
;
; `/INPUTCHARSET UTF8` 不可省：本文件是 UTF-8（含中文快捷方式名与界面文案），而
; makensis 默认按**系统 ANSI 代码页**读脚本；CI runner 是 en-US，去掉这个开关后
; 所有中文字段静默乱码（不报错，装出来的快捷方式名是问号）。加 BOM 不是替代方案：
; BOM 检测依赖 makensis 版本，显式开关才确定。
;
; 目录约定：cmake/ 只放模块、package/ 被 .gitignore 忽略，因此脚本源文件落在
; installer/windows/。

Unicode true
SetCompressor /SOLID lzma
SetCompressorDictSize 64

!include "MUI2.nsh"
!include "LogicLib.nsh"
!include "FileFunc.nsh"

; APP_VERSION 必须显式传入：给默认值（曾经是 "0.0.0"）会让漏传时**静默产出**一个
; 属性页写着 0.0.0 的安装器，比编译失败危险得多。
!ifndef APP_VERSION
  !error "APP_VERSION 未定义；用 /DAPP_VERSION=<VERSION 全文> 传入（真源是仓库根 VERSION）"
!endif
!ifndef STAGE_DIR
  !define STAGE_DIR "..\..\package\SoundBridge_portable"
!endif
!ifndef OUT_FILE
  !define OUT_FILE "..\..\package\SoundBridge-${APP_VERSION}-win64-setup.exe"
!endif

Name "SoundBridge"
OutFile "${OUT_FILE}"
InstallDir "$LOCALAPPDATA\Programs\SoundBridge"
RequestExecutionLevel user
BrandingText "SoundBridge ${APP_VERSION}"
ShowInstDetails show
ShowUninstDetails show

; ---- 界面（SimpChinese；不做「必须接受」的许可页，理由见 §5.4）----
!define MUI_ABORTWARNING
!define MUI_WELCOMEPAGE_TITLE "安装 SoundBridge ${APP_VERSION}"
!define MUI_WELCOMEPAGE_TEXT "将把 SoundBridge 安装到当前用户的程序目录，无需管理员权限。$\r$\n$\r$\n第三方许可会随包安装，可在完成页勾选查看。"

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES

; 完成页默认勾选「查看第三方许可」：满足 LGPLv3 §4a 的「显著通知」。
; 用 ShellExec 打开纯文本，因此 THIRD-PARTY-NOTICES.txt 禁 Markdown 表格与链接语法。
!define MUI_FINISHPAGE_SHOWREADME "$INSTDIR\THIRD-PARTY-NOTICES.txt"
!define MUI_FINISHPAGE_SHOWREADME_TEXT "查看第三方许可（THIRD-PARTY-NOTICES.txt）"
!insertmacro MUI_PAGE_FINISH

!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES

!insertmacro MUI_LANGUAGE "SimpChinese"

; ---------------------------------------------------------------------------
; 安装前：检测已在运行的 SoundBridge。提示退出，**不杀进程**——杀进程会丢未落盘
; 的设置（§5.3）。
; 判定用 tasklist 的 CSV 输出首字符是否为引号：比匹配本地化文本健壮（中文系统
; 的「没有运行的任务」提示是翻译过的）。
; ---------------------------------------------------------------------------
Function .onInit
  ClearErrors
  nsExec::ExecToStack 'cmd /c tasklist /FI "IMAGENAME eq SoundBridge.exe" /FO CSV /NH'
  Pop $0          ; 退出码
  Pop $1          ; 输出
  StrCpy $2 $1 1
  ${If} $2 == '"'
    ${If} ${Silent}
      ; 静默安装无法询问：直接失败，避免覆盖正在运行的程序文件。
      SetErrorLevel 2
      Abort
    ${EndIf}
    MessageBox MB_OKCANCEL|MB_ICONEXCLAMATION \
      "SoundBridge 正在运行。$\r$\n$\r$\n请先退出程序再继续安装（安装器不会替你结束进程，以免丢失尚未保存的设置）。" \
      IDOK retry
    Abort
    retry:
    ; 用户点了确定：重新检测一次
    nsExec::ExecToStack 'cmd /c tasklist /FI "IMAGENAME eq SoundBridge.exe" /FO CSV /NH'
    Pop $0
    Pop $1
    StrCpy $2 $1 1
    ${If} $2 == '"'
      MessageBox MB_ICONSTOP "SoundBridge 仍在运行，安装已取消。"
      Abort
    ${EndIf}
  ${EndIf}
FunctionEnd

; ---------------------------------------------------------------------------
; 卸载前：与 .onInit **同源**的运行中检测（#412）。
;
; 缺了这一步，后果不是「删不掉几个文件」而是**半卸载**：`RMDir /r` 对被占用的
; 文件静默跳过，而 Section 里后续几行已经把卸载键与开始菜单删掉、`uninstall.exe`
; 也随目录一起消失，于是用户既没有「应用和功能」入口、也没有卸载器可重跑，
; 只能手工删目录（v0.1.0 实测残留 22 个文件 / 约 68 MB）。
;
; 与安装侧口径一致：**不杀进程**（会丢未落盘的设置），只提示退出。
; 判定手法也一致：tasklist 的 CSV 输出首字符是 `"` 表示有匹配行，比匹配本地化
; 文本健壮（中文系统的「没有运行的任务」提示是翻译过的）。
; ---------------------------------------------------------------------------
Function un.onInit
  nsExec::ExecToStack 'cmd /c tasklist /FI "IMAGENAME eq SoundBridge.exe" /FO CSV /NH'
  Pop $0          ; 退出码
  Pop $1          ; 输出
  StrCpy $2 $1 1
  ${If} $2 == '"'
    ${If} ${Silent}
      ; 静默卸载无法询问：直接失败并保持安装完整。
      ; 注意 `SetErrorLevel` 只作用于内层进程——卸载器会把自己复制到 %TEMP% 再执行，
      ; 外部调用方拿到的是 launcher 的 0（2026-12-03 本机实测）。因此脚本化场景
      ; **不能用退出码判断被拒绝**，只能判「卸载后安装树与卸载键是否原样」。
      SetErrorLevel 2
      Abort
    ${EndIf}
    MessageBox MB_OKCANCEL|MB_ICONEXCLAMATION \
      "SoundBridge 正在运行。$\r$\n$\r$\n请先退出程序再卸载（卸载器不会替你结束进程，以免丢失尚未保存的设置）。" \
      IDOK un_retry
    Abort
    un_retry:
    ; 用户点了确定：重新检测一次，仍在运行就明确取消
    nsExec::ExecToStack 'cmd /c tasklist /FI "IMAGENAME eq SoundBridge.exe" /FO CSV /NH'
    Pop $0
    Pop $1
    StrCpy $2 $1 1
    ${If} $2 == '"'
      MessageBox MB_ICONSTOP "SoundBridge 仍在运行，卸载已取消。"
      Abort
    ${EndIf}
  ${EndIf}
FunctionEnd

Section "SoundBridge（必需）" SecMain
  SectionIn RO
  SetOutPath "$INSTDIR"

  ; 整份 stage 拷进来。stage 本身不含 portable.marker（只有便携 zip 才有），
  ; 因此安装态永远不会被误判成便携态（§4.1 的 fail-safe 方向）。
  File /r "${STAGE_DIR}\*.*"

  WriteUninstaller "$INSTDIR\uninstall.exe"

  ; 开始菜单：必建（含「第三方许可」入口，§5.4）
  CreateDirectory "$SMPROGRAMS\SoundBridge"
  CreateShortcut "$SMPROGRAMS\SoundBridge\SoundBridge.lnk" "$INSTDIR\SoundBridge.exe"
  CreateShortcut "$SMPROGRAMS\SoundBridge\第三方许可.lnk" "$INSTDIR\THIRD-PARTY-NOTICES.txt"
  CreateShortcut "$SMPROGRAMS\SoundBridge\卸载 SoundBridge.lnk" "$INSTDIR\uninstall.exe"

  ; 卸载登记（HKCU，无需管理员）
  !define UNINST_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\SoundBridge"
  WriteRegStr HKCU "${UNINST_KEY}" "DisplayName" "SoundBridge"
  WriteRegStr HKCU "${UNINST_KEY}" "DisplayVersion" "${APP_VERSION}"
  WriteRegStr HKCU "${UNINST_KEY}" "DisplayIcon" "$INSTDIR\SoundBridge.exe"
  WriteRegStr HKCU "${UNINST_KEY}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKCU "${UNINST_KEY}" "UninstallString" '"$INSTDIR\uninstall.exe"'
  WriteRegStr HKCU "${UNINST_KEY}" "QuietUninstallString" '"$INSTDIR\uninstall.exe" /S'
  WriteRegDWORD HKCU "${UNINST_KEY}" "NoModify" 1
  WriteRegDWORD HKCU "${UNINST_KEY}" "NoRepair" 1

  ; 体积（GetSize 返回 KB；EstimatedSize 的惯例单位也是 KB）
  ${GetSize} "$INSTDIR" "/S=0K" $0 $1 $2
  WriteRegDWORD HKCU "${UNINST_KEY}" "EstimatedSize" "$0"
SectionEnd

; 桌面快捷方式：默认不勾（§5.3）
Section /o "桌面快捷方式" SecDesktop
  CreateShortcut "$DESKTOP\SoundBridge.lnk" "$INSTDIR\SoundBridge.exe"
SectionEnd

; ---------------------------------------------------------------------------
; 卸载：程序目录与卸载键删除，**设置保留是刻意的**（HKCU\Software\SoundBridge
; 不删，§5.3）。因此重装/升级后窗口尺寸、曲库根、收藏都还在。
;
; 顺序本身是判据的一部分（#412）：`uninstall.exe` *先备份*到 %TEMP%，再清目录。
; `RMDir /r` 对占用中的文件**不报错、静默跳过**，若清理不完整而卸载键与
; `uninstall.exe` 已经消失，就又回到「入口没了、文件还在」的半卸载。因此清理后
; 必须校验一次；失败时把卸载入口放回去、保留快捷方式与注册表键，让「应用和功能」
; 仍可重试。（`WriteUninstaller` 只对安装器有效，卸载器上下文恢复只能靠拷贝。）
; ---------------------------------------------------------------------------
Section "Uninstall"
  ; 固定文件名是为了让失败路径能找回入口；同一用户同一时刻只会有一次卸载，
  ; 串行语义下不会互相覆盖。先删旧残留，避免把上一次的陈旧副本当成这次的回滚源。
  Delete "$TEMP\SoundBridge-uninstall.exe"
  CopyFiles /SILENT "$INSTDIR\uninstall.exe" "$TEMP\SoundBridge-uninstall.exe"

  ; 卸载器进程镜像是 %TEMP% 的副本，因此 $INSTDIR 整个目录（含 licenses/ 与 log/）
  ; 连同 uninstall.exe 本身都可以删。
  RMDir /r "$INSTDIR"

  ; 校验：目录里还有文件 ⇒ 有文件被占用（杀软扫描、其他进程加载了 DLL 等）。
  ; 此时**不能**继续删快捷方式与注册表，否则用户既没有入口也没有卸载器。
  ${If} ${FileExists} "$INSTDIR\*.*"
    CreateDirectory "$INSTDIR"
    ${If} ${FileExists} "$TEMP\SoundBridge-uninstall.exe"
      CopyFiles /SILENT "$TEMP\SoundBridge-uninstall.exe" "$INSTDIR\uninstall.exe"
      Delete "$TEMP\SoundBridge-uninstall.exe"
    ${EndIf}
    ; 同 un.onInit：`SetErrorLevel` 只在内层进程可见（外部拿到 launcher 的 0），
    ; 所以「这次卸载失败」的可判性靠**卸载键与 uninstall.exe 是否还在**，不靠退出码。
    SetErrorLevel 3
    ${IfNot} ${Silent}
      MessageBox MB_ICONSTOP "程序目录中有文件无法删除（可能被其他程序占用）。$\r$\n$\r$\n卸载未完成：程序目录与卸载入口已保留，请关闭占用这些文件的程序后重试。"
    ${EndIf}
    Goto un_done
  ${EndIf}
  Delete "$TEMP\SoundBridge-uninstall.exe"

  ; 开始菜单目录与桌面快捷方式（如果当初勾了）
  Delete "$SMPROGRAMS\SoundBridge\SoundBridge.lnk"
  Delete "$SMPROGRAMS\SoundBridge\第三方许可.lnk"
  Delete "$SMPROGRAMS\SoundBridge\卸载 SoundBridge.lnk"
  RMDir "$SMPROGRAMS\SoundBridge"
  Delete "$DESKTOP\SoundBridge.lnk"

  DeleteRegKey HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\SoundBridge"
  ; 刻意不删 HKCU\Software\SoundBridge：设置必须活过卸载。

  un_done:
SectionEnd
