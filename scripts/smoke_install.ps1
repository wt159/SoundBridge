<#
.SYNOPSIS
    安装 / 卸载结构冒烟：判据 PKG-A11（doc/distribution-spec.md §8.2）。

.DESCRIPTION
    A11 **不含启动 GUI**：CI runner 没有交互桌面会话，缺 platforms/qoffscreen.dll 时
    进程会停在致命对话框、不返回、不写日志（timeout 只见 124）。启动能力由人工判据
    PKG-M1 / M7 承担，这里只判结构：

      1. `/S /D=<临时目录>` 静默装到临时目录；
      2. 文件集合 == stage（+ uninstall.exe），且**没有 portable.marker**（安装态）；
      3. 卸载键与开始菜单项存在；
      4. 预置设置键 → 卸载 → 目录清空、卸载键消失、**设置键保留**（刻意行为）。

.PARAMETER Setup
    安装器路径（SoundBridge-<ver>-win64-setup.exe）。

.PARAMETER Stage
    同一份安装器所用的 stage 目录，用来做文件集合比较。
#>
param(
    [Parameter(Mandatory = $true)][string]$Setup,
    [Parameter(Mandatory = $true)][string]$Stage,
    [string]$WorkDir = "",
    [int]$UninstallTimeoutSeconds = 120,
    # 安装器进程退出后，等目标目录出现文件的宽限期。不改变判据（仍然是集合相等），
    # 只是不再假设「进程退出 ⇒ 文件已在目标目录可见」。
    [int]$InstallSettleSeconds = 60
)

$ErrorActionPreference = 'Stop'

$script:Failures = New-Object System.Collections.Generic.List[string]
$script:Passes = New-Object System.Collections.Generic.List[string]

function Add-Pass([string]$Message) { $script:Passes.Add("ok   : $Message") }
function Add-Fail([string]$Message) { $script:Failures.Add("FAIL : $Message") }

if (-not (Test-Path -LiteralPath $Setup)) { throw "setup not found: $Setup" }
if (-not (Test-Path -LiteralPath $Stage)) { throw "stage not found: $Stage" }
if ([string]::IsNullOrWhiteSpace($WorkDir)) {
    $WorkDir = Join-Path $env:TEMP ("sb_smoke_" + [guid]::NewGuid().ToString('N'))
}

$uninstallKey = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\SoundBridge'
$settingsKey = 'HKCU:\Software\SoundBridge\SoundBridge'
$startMenuDir = Join-Path $env:APPDATA 'Microsoft\Windows\Start Menu\Programs\SoundBridge'

function Get-RelativeSet([string]$root) {
    # 不用「字符串前缀剥离」求相对路径：`$root` 里可能含 8.3 短名（GitHub runner 的
    # `$env:TEMP` 就是 `C:\Users\RUNNER~1\AppData\Local\Temp`），而 `Get-ChildItem` 返回的
    # `FullName` 是长名（`C:\Users\runneradmin\...`），前缀永远对不上 ⇒ 集合恒为空，
    # A11 会把 36 个文件全判成「缺失」。`-Name` 由 PowerShell 自己算相对路径，短名/长名
    # 混用也正确（2026-12-03 第三次发布干跑踩到）。
    $resolved = (Resolve-Path -LiteralPath $root).Path.TrimEnd('\')
    $set = @{}
    foreach ($name in Get-ChildItem -LiteralPath $resolved -Recurse -File -Name) {
        $set[$name.Replace('\', '/')] = $true
    }
    return $set
}

# 卸载器从 %TEMP% 的副本运行，Start-Process -Wait 可能在真正的删除开始前就返回，
# 因此按「卸载键消失」轮询，再补一段时间等目录清空。
function Wait-Uninstall([int]$timeoutSeconds) {
    $deadline = (Get-Date).AddSeconds($timeoutSeconds)
    while ((Get-Date) -lt $deadline) {
        if (-not (Test-Path $uninstallKey) -and -not (Test-Path -LiteralPath $WorkDir)) { return $true }
        Start-Sleep -Milliseconds 300
    }
    return $false
}

Write-Host "== PKG-A11 smoke =="
Write-Host "setup : $Setup"
Write-Host "stage : $Stage"
Write-Host "target: $WorkDir"

# 前置：stage 不得含 marker（marker 只属于便携 zip）
if (Test-Path -LiteralPath (Join-Path $Stage 'portable.marker')) {
    Add-Fail 'stage contains portable.marker (installer must never ship portable state)'
}

if (Test-Path -LiteralPath $WorkDir) { Remove-Item -LiteralPath $WorkDir -Recurse -Force }

# 记录设置键是否本来存在，结束时只在「本来是新建的」情况下清理
$hadSettingsKey = Test-Path $settingsKey
if (-not $hadSettingsKey) { New-Item -Path $settingsKey -Force | Out-Null }
Set-ItemProperty -Path $settingsKey -Name 'SmokeProbe' -Value 'a11' -Force

# ---- 1. 静默安装 ----
# /D= 必须是最后一个参数，且不能加引号（NSIS 约定）。
$installArgs = @('/S', "/D=$WorkDir")
$proc = Start-Process -FilePath $Setup -ArgumentList $installArgs -Wait -PassThru
if ($proc.ExitCode -ne 0) {
    Add-Fail "installer exited with $($proc.ExitCode)"
} else {
    Add-Pass 'silent install returned 0'
}

if (-not (Test-Path -LiteralPath $WorkDir)) {
    Add-Fail "install dir missing after install: $WorkDir"
} else {
    # Start-Process -Wait 只保证**安装器进程**退出，不保证 76 MB 的 `File /r` 已经在目标
    # 目录里可见（首次发布干跑实测：进程以 0 退出后立刻枚举，36 个文件一个都看不到，
    # 而几秒后 uninstall.exe 就在了）。判据仍是「集合相等」，这里只给文件系统一点时间，
    # 并在超时后把两个集合的元素数一起打出来，免得下次还要靠猜。
    $deadline = (Get-Date).AddSeconds($InstallSettleSeconds)
    $actual = @{}
    do {
        $actual = Get-RelativeSet $WorkDir
        if ($actual.Count -gt 0) { break }
        Start-Sleep -Milliseconds 250
    } while ((Get-Date) -lt $deadline)

    # 先判 A11 的前提：`/D=` 真的被采纳了。这条不成立时后面的集合比较毫无意义
    # （装到默认落点去了，临时目录当然是空的）。
    $installLocation = (Get-ItemProperty -Path $uninstallKey -Name InstallLocation -ErrorAction SilentlyContinue).InstallLocation
    if ($installLocation) {
        $normalized = $installLocation.TrimEnd('\')
        if ($normalized -ieq $WorkDir.TrimEnd('\')) {
            Add-Pass 'installer honored /D= (InstallLocation == target dir)'
        } else {
            Add-Fail "installer ignored /D=: InstallLocation is '$normalized', expected '$WorkDir'"
        }
    } else {
        Add-Fail "uninstall key has no InstallLocation (cannot verify /D=)"
    }

    # ---- 2. 文件集合 == stage + uninstall.exe ----
    $expected = Get-RelativeSet $Stage
    $expected['uninstall.exe'] = $true
    $missing = @($expected.Keys | Where-Object { -not $actual.ContainsKey($_) })
    $extra = @($actual.Keys | Where-Object { -not $expected.ContainsKey($_) })
    if ($missing.Count -gt 0) {
        Add-Fail ("installed set missing $($missing.Count)/$($expected.Count) entries: " + (($missing | Sort-Object) -join ', '))
    }
    if ($extra.Count -gt 0) { Add-Fail ("installed set has unexpected entries: " + (($extra | Sort-Object) -join ', ')) }
    if ($missing.Count -eq 0 -and $extra.Count -eq 0) {
        Add-Pass "file set equals stage + uninstall.exe ($($actual.Count) entries)"
    }
    if ($actual.ContainsKey('portable.marker')) {
        Add-Fail 'installed tree contains portable.marker (would switch the app to portable state)'
    } else {
        Add-Pass 'no portable.marker in the install tree'
    }
}

# ---- 3. 卸载键与开始菜单 ----
if (Test-Path $uninstallKey) {
    $displayName = (Get-ItemProperty -Path $uninstallKey -Name DisplayName -ErrorAction SilentlyContinue).DisplayName
    if ($displayName -eq 'SoundBridge') { Add-Pass 'uninstall registry key present' }
    else { Add-Fail "uninstall key DisplayName wrong: $displayName" }
} else {
    Add-Fail 'uninstall registry key missing'
}

if (Test-Path -LiteralPath (Join-Path $startMenuDir 'SoundBridge.lnk')) {
    Add-Pass 'start menu shortcut present'
} else {
    Add-Fail "start menu shortcut missing: $startMenuDir\SoundBridge.lnk"
}

# ---- 4. 卸载 ----
$uninstaller = Join-Path $WorkDir 'uninstall.exe'
if (-not (Test-Path -LiteralPath $uninstaller)) {
    Add-Fail 'uninstall.exe missing; cannot continue'
} else {
    Start-Process -FilePath $uninstaller -ArgumentList '/S' -Wait | Out-Null
    if (Wait-Uninstall $UninstallTimeoutSeconds) {
        Add-Pass 'uninstall removed the install dir and the uninstall key'
    } else {
        if (Test-Path -LiteralPath $WorkDir) { Add-Fail "install dir still present after uninstall: $WorkDir" }
        if (Test-Path $uninstallKey) { Add-Fail 'uninstall registry key still present' }
    }

    # 设置键必须保留（§5.3：卸载默认保留设置）
    if (Test-Path $settingsKey) {
        $probe = (Get-ItemProperty -Path $settingsKey -Name SmokeProbe -ErrorAction SilentlyContinue).SmokeProbe
        if ($probe -eq 'a11') { Add-Pass 'settings key preserved across uninstall (deliberate)' }
        else { Add-Fail 'settings key survived but the probe value is gone' }
    } else {
        Add-Fail 'settings key was deleted by the uninstaller (must be preserved)'
    }

    if (Test-Path -LiteralPath $startMenuDir) {
        Add-Fail "start menu dir still present: $startMenuDir"
    } else {
        Add-Pass 'start menu dir removed'
    }
}

# ---- 清理 ----
# 只在**本次创建**了设置键时整删；键本来就在（开发者本机装过 SoundBridge）时
# 只删探针值——否则要么删掉用户的真实设置，要么把 SmokeProbe 永久留在本机。
if (Test-Path $settingsKey) {
    if ($hadSettingsKey) {
        Remove-ItemProperty -Path $settingsKey -Name 'SmokeProbe' -Force -ErrorAction SilentlyContinue
    } else {
        Remove-Item -Path $settingsKey -Recurse -Force -ErrorAction SilentlyContinue
    }
}
if (Test-Path -LiteralPath $WorkDir) {
    Remove-Item -LiteralPath $WorkDir -Recurse -Force -ErrorAction SilentlyContinue
}

foreach ($line in $script:Passes) { Write-Host $line }
foreach ($line in $script:Failures) { Write-Host $line -ForegroundColor Red }

if ($script:Failures.Count -gt 0) {
    Write-Host ""
    Write-Host "PKG-A11 failed: $($script:Failures.Count) problem(s)" -ForegroundColor Red
    exit 1
}

Write-Host ""
Write-Host "PKG-A11 passed" -ForegroundColor Green
exit 0
