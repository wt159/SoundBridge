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
      4. **运行中卸载必须被拒绝**（#412）：用同名 shim 进程提供「程序在运行」这一个
         条件，断言安装树、卸载键、开始菜单、uninstall.exe 一个都不变；
      5. **清理不完整时不得半卸载**（#412）：独占一个包内文件让 `RMDir /r` 失败，
         断言卸载键与 uninstall.exe 仍在（用户还能重试）；
      6. 卸载 → 目录清空、卸载键消失、**设置键保留**（刻意行为）。

    第 4、5 段都是**行为判据**，不看退出码：NSIS 卸载器会把自己复制到 %TEMP% 再执行，
    `SetErrorLevel` 只作用于那份副本，外部调用方拿到的永远是 launcher 的 0
    （2026-12-03 在本机用 v0.1.0 的卸载器实测）。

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

# ---- 4. 运行中卸载必须被拒绝（#412）----
# A11 原本只覆盖「应用未运行」的卸载，这正是它发现不了半卸载的原因：2026-12-03 在
# v0.1.0 产物上实测，运行中卸载会把卸载键、开始菜单、uninstall.exe 全删掉，目录残留
# 22 个文件 / 约 68 MB，用户既没有入口也没有卸载器。
#
# CI 没有交互桌面，不能启 GUI；这里用**同名 shim 进程**提供「程序在运行」这一个条件：
# 把 ping.exe 复制成 SoundBridge.exe 再启动。卸载器的判据只依赖 `tasklist` 看到的
# 进程名，与真 GUI 路径等价，也不引入「GUI 起不来就算红」的假红源。
function Test-SoundBridgeRunning {
    $lines = @(& tasklist.exe /FI 'IMAGENAME eq SoundBridge.exe' /FO CSV /NH)
    return ($lines.Count -gt 0 -and $lines[0].StartsWith('"'))
}

$uninstaller = Join-Path $WorkDir 'uninstall.exe'
$shimDir = $WorkDir + '_shim'
if (-not (Test-Path -LiteralPath $uninstaller)) {
    Add-Fail 'uninstall.exe missing; cannot test the running-uninstall guard'
} else {
    $shim = $null
    try {
        New-Item -ItemType Directory -Path $shimDir -Force | Out-Null
        Copy-Item -LiteralPath (Join-Path $env:SystemRoot 'System32\ping.exe') `
            -Destination (Join-Path $shimDir 'SoundBridge.exe') -Force
        $shim = Start-Process -FilePath (Join-Path $shimDir 'SoundBridge.exe') `
            -ArgumentList '-n', '120', '127.0.0.1' -PassThru -WindowStyle Hidden

        $deadline = (Get-Date).AddSeconds(15)
        while (-not (Test-SoundBridgeRunning) -and (Get-Date) -lt $deadline) { Start-Sleep -Milliseconds 200 }
        if (-not (Test-SoundBridgeRunning)) {
            Add-Fail "shim SoundBridge.exe (pid $($shim.Id)) never became visible to tasklist"
        } else {
            Add-Pass 'shim SoundBridge.exe is visible to tasklist (stands in for a running app)'
            $beforeSet = Get-RelativeSet $WorkDir
            # 静默路径：不弹框，直接以失败退出并保持安装完整。
            Start-Process -FilePath $uninstaller -ArgumentList '/S' -Wait | Out-Null

            # 观察窗口：真卸载几秒内就会把目录、卸载键与开始菜单清掉，因此「窗口内
            # 一点没变」足以判定被拒绝；窗口结束时状态仍完整同样算通过。
            $observeSeconds = 12
            $violations = @()
            $deadline = (Get-Date).AddSeconds($observeSeconds)
            while ((Get-Date) -lt $deadline) {
                if (-not (Test-Path $uninstallKey)) { $violations += 'uninstall key was deleted'; break }
                if (-not (Test-Path -LiteralPath $uninstaller)) { $violations += 'uninstall.exe was deleted'; break }
                if (-not (Test-Path -LiteralPath $startMenuDir)) { $violations += 'start menu dir was deleted'; break }
                $nowSet = Get-RelativeSet $WorkDir
                if ($nowSet.Count -ne $beforeSet.Count) {
                    $violations += "install tree changed ($($beforeSet.Count) -> $($nowSet.Count) entries)"
                    break
                }
                Start-Sleep -Milliseconds 300
            }
            if ($violations.Count -eq 0) {
                Add-Pass "running uninstall refused; install tree intact after ${observeSeconds}s ($($beforeSet.Count) entries)"
            } else {
                Add-Fail ('running uninstall was not refused: ' + ($violations -join '; '))
            }
        }
    } finally {
        if ($shim) {
            Stop-Process -Id $shim.Id -Force -ErrorAction SilentlyContinue
            $deadline = (Get-Date).AddSeconds(10)
            while ((Test-SoundBridgeRunning) -and (Get-Date) -lt $deadline) { Start-Sleep -Milliseconds 200 }
            if (Test-SoundBridgeRunning) {
                Add-Fail 'shim SoundBridge.exe still visible to tasklist; the following uninstall would be refused too'
            }
        }
        if (Test-Path -LiteralPath $shimDir) {
            Remove-Item -LiteralPath $shimDir -Recurse -Force -ErrorAction SilentlyContinue
        }
    }
}

# ---- 5. 清理不完整时不得半卸载（#412）----
# 场景：程序没在跑，但目录里有文件被别的进程独占（杀软扫描、外部工具加载了 DLL）。
# `RMDir /r` 对这类文件静默跳过；若此时卸载键与 uninstall.exe 已消失，就又回到
# 「入口没了、文件还在」。判据只看一件事：卸载键与卸载器是否都还在（用户还能重试）。
$lockPath = Join-Path $WorkDir 'SoundBridge.exe'
if (-not (Test-Path -LiteralPath $uninstaller)) {
    Add-Fail 'uninstall.exe missing; cannot test the partial-cleanup path'
} elseif (-not (Test-Path -LiteralPath $lockPath)) {
    Add-Fail "install tree has no SoundBridge.exe to lock: $lockPath"
} else {
    $lock = $null
    try {
        # FileShare::None 让 DeleteFile 返回共享冲突，稳定复现「有文件删不掉」。
        $lock = [System.IO.File]::Open($lockPath, [System.IO.FileMode]::Open,
            [System.IO.FileAccess]::Read, [System.IO.FileShare]::None)
        Start-Process -FilePath $uninstaller -ArgumentList '/S' -Wait | Out-Null

        $deadline = (Get-Date).AddSeconds(20)
        $restored = $false
        while ((Get-Date) -lt $deadline) {
            if (-not (Test-Path $uninstallKey)) { break }
            if (Test-Path -LiteralPath $uninstaller) { $restored = $true; break }
            Start-Sleep -Milliseconds 300
        }
        if (-not (Test-Path $uninstallKey)) {
            Add-Fail 'partial cleanup deleted the uninstall key (half-uninstall: no entry, no uninstaller)'
        } elseif ($restored) {
            Add-Pass 'partial cleanup keeps the uninstall key and leaves uninstall.exe in place'
        } else {
            Add-Fail 'partial cleanup left the uninstall key but uninstall.exe is gone'
        }
    } finally {
        if ($lock) { $lock.Dispose() }
    }
}

# ---- 6. 卸载 ----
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
# shim 目录与卸载器的 %TEMP% 备份都可能在断言失败的中途退出时留下，一并清掉，
# 免得下一次运行把陈旧文件当成现场（$shimDir 只有第 4 段走完才存在）。
if ($shimDir -and (Test-Path -LiteralPath $shimDir)) {
    Remove-Item -LiteralPath $shimDir -Recurse -Force -ErrorAction SilentlyContinue
}
$tempUninstaller = Join-Path $env:TEMP 'SoundBridge-uninstall.exe'
if (Test-Path -LiteralPath $tempUninstaller) {
    Remove-Item -LiteralPath $tempUninstaller -Force -ErrorAction SilentlyContinue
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
