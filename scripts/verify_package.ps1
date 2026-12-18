<#
.SYNOPSIS
    便携包判据自动执行器：PKG-A1–A10、PKG-BUDGET（`-DataOnly` 时只跑 A13；`PKG-BUDGET` 仅在 `-ExpectRelease` 时评估）。

.DESCRIPTION
    判据真源 doc/distribution-spec.md §8.2；数据真源 cmake/package_whitelist.txt。
    本脚本挂在 `package_portable` 目标的最后一条 COMMAND 上（打包与校验不可分离），
    也以 `-DataOnly` 形式进 PR CI（零依赖、约 5 s）。

    一条判据只判一件事：红了能直接从编号看出是哪半条。

.PARAMETER Stage
    待校验的包目录（stage）。

.PARAMETER AppExe
    本次构建的 exe，用于 A10 的「包内 exe == 本次产物」比对。

.PARAMETER Whitelist
    cmake/package_whitelist.txt。

.PARAMETER VersionFile
    根 VERSION（单行真源）。

.PARAMETER BuildType
    Debug / Release，决定 ${SDL2_NAME} 的解析结果。

.PARAMETER ExpectRelease
    Release 口径的 flavor 断言：出现 `-d-` 依赖或 `SDL2d.dll` 即硬失败。
#>
param(
    [string]$Stage,
    [string]$AppExe,
    [string]$Whitelist,
    [string]$VersionFile,
    [string]$BuildType = 'Debug',
    [switch]$ExpectRelease,
    [switch]$DataOnly
)

$ErrorActionPreference = 'Stop'

$script:Failures = New-Object System.Collections.Generic.List[string]
$script:Passes = New-Object System.Collections.Generic.List[string]

function Add-Pass([string]$Id, [string]$Message) { $script:Passes.Add("PKG-$Id ok   : $Message") }
function Add-Fail([string]$Id, [string]$Message) { $script:Failures.Add("PKG-$Id FAIL : $Message") }

function Get-Sdl2Name([string]$type) {
    if ($type -eq 'Release') { return 'SDL2.dll' }
    return 'SDL2d.dll'
}

function Get-WhitelistEntries([string]$path, [string]$type) {
    if (-not (Test-Path -LiteralPath $path)) {
        throw "whitelist not found: $path"
    }
    $sdl2 = Get-Sdl2Name $type
    $entries = @()
    foreach ($raw in Get-Content -LiteralPath $path -Encoding UTF8) {
        $line = $raw.Trim()
        if ($line -eq '' -or $line.StartsWith('#')) { continue }
        # 单引号：不让 PowerShell 展开 ${SDL2_NAME}
        $entries += $line.Replace('${SDL2_NAME}', $sdl2)
    }
    return $entries
}

function Get-RelativePaths([string]$root) {
    # 不用「字符串前缀剥离」求相对路径：`$root` 里可能含 8.3 短名（runner 的
    # `$env:TEMP` 就是 `C:\Users\RUNNER~1\...`），而 `Get-ChildItem` 返回的 `FullName`
    # 是长名，前缀永远对不上，集合会恒为空——`PKG-A11` 首次真跑就在这上面翻车。
    # `-Name` 由 PowerShell 自己算相对路径，短名/长名混用也正确。
    $resolved = (Resolve-Path -LiteralPath $root).Path.TrimEnd('\')
    $rel = @{}
    foreach ($name in Get-ChildItem -LiteralPath $resolved -Recurse -File -Name) {
        $rel[$name.Replace('\', '/')] = Get-Item -LiteralPath (Join-Path $resolved $name)
    }
    return $rel
}

function Format-Set([object[]]$items) {
    if ($null -eq $items -or $items.Count -eq 0) { return '(none)' }
    return ($items | Sort-Object) -join ', '
}

# SHA256 不用 Get-FileHash：它属于 Microsoft.PowerShell.Utility 模块，靠 PSModulePath
# 自动加载。本脚本由 CMake 的 COMMAND 拉起（`cmake --build --target package_portable`），
# 在 GitHub runner 上会继承 pwsh 的 PSModulePath 却启动 powershell.exe 5.1，模块自动
# 加载失败 ⇒ `Get-FileHash : The term ... is not recognized`，打包目标整条失败。
# 直接用 .NET，不依赖任何模块（2026-12-03 首次发布干跑实测踩到）。
function Get-Sha256([string]$path) {
    $sha = [System.Security.Cryptography.SHA256]::Create()
    try {
        $stream = [System.IO.File]::OpenRead($path)
        try {
            $bytes = $sha.ComputeHash($stream)
        } finally {
            $stream.Dispose()
        }
    } finally {
        $sha.Dispose()
    }
    return ([System.BitConverter]::ToString($bytes) -replace '-', '').ToLowerInvariant()
}

# 版本取证陷阱：`...VersionInfo` 的部分字段尾部会多显示一个 `X`（`0.1.0X`），
# 而原始 UTF-16LE 字节是干净的。按前缀提取再做四段归一，不直接字符串相等。
function Get-FourPart([string]$value) {
    if ([string]::IsNullOrWhiteSpace($value)) { return $null }
    $m = [regex]::Match($value, '^(\d+(?:\.\d+){2,3})')
    if (-not $m.Success) { return $null }
    $parts = $m.Groups[1].Value.Split('.')
    while ($parts.Count -lt 4) { $parts += '0' }
    return ($parts -join '.')
}

# ---------------------------------------------------------------------------
# A13：数据表交叉一致（-DataOnly，零依赖）
# ---------------------------------------------------------------------------
function Invoke-DataChecks {
    # 必须先绝对化：CI 传的是相对路径 `cmake/package_whitelist.txt`，
    # 对它再取一次 -Parent 会得到空串，后面的 Join-Path 直接抛参数校验错。
    $cmakeDir = Split-Path -Parent (Resolve-Path -LiteralPath $Whitelist).Path
    $componentsPath = Join-Path $cmakeDir 'license_components.txt'
    $checksumsPath = Join-Path $cmakeDir 'license_checksums.txt'

    if (-not (Test-Path -LiteralPath $componentsPath)) {
        Add-Fail 'A13' "license_components.txt missing: $componentsPath"
        return
    }
    if (-not (Test-Path -LiteralPath $checksumsPath)) {
        Add-Fail 'A13' "license_checksums.txt missing: $checksumsPath"
        return
    }

    $sdl2 = Get-Sdl2Name $BuildType
    $whiteEntries = Get-WhitelistEntries $Whitelist $BuildType
    $binaries = $whiteEntries | Where-Object { $_ -match '\.(exe|dll)$' }

    # §2.2「除 VERSION 与生成物外任何一处硬编码版本号即失败」在许可侧有两条落地：
    #   ① §6.1 表里本体那一行的版本列恒为「—」（不写数字就不存在第二个真源）；
    #   ② 通知 / 清单 / README / Release 模板里不得出现 VERSION 的逐字副本。
    # 不能只靠人眼：升版本时这些文件不会自动跟着改，而 A10 只看 exe 资源看不见。
    $covered = @()
    $licenseFiles = @()
    $problems = @()

    $versionPath = if ($VersionFile) { $VersionFile } else { Join-Path (Split-Path -Parent $cmakeDir) 'VERSION' }
    $expectedVersion = $null
    if (Test-Path -LiteralPath $versionPath) {
        $expectedVersion = (Get-Content -LiteralPath $versionPath -Raw).Trim()
    } else {
        $problems += "VERSION missing: $versionPath"
    }
    $dataRows = Get-Content -LiteralPath $componentsPath -Encoding UTF8 |
        Where-Object { $_.Trim() -ne '' -and -not $_.Trim().StartsWith('#') }
    foreach ($row in $dataRows) {
        $cols = $row.Split('|') | ForEach-Object { $_.Trim() }
        if ($cols.Count -lt 8) {
            $problems += "row has $($cols.Count) columns (expected 8): $row"
            continue
        }
        # 列序（1 基，见 license_components.txt 表头）：4 许可文件列表 / 5 包内文件模式
        # / 7 证据 / 8 通知必须出现的字符串。
        if ($cols[0] -eq 'SoundBridge 本体' -and $cols[1] -ne '—') {
            $problems += "§6.1 pins the app row version to '—', found '$($cols[1])'"
        }
        foreach ($pattern in $cols[4].Split(' ')) {
            if ($pattern -ne '') { $covered += $pattern.Replace('${SDL2_NAME}', $sdl2) }
        }
        foreach ($text in $cols[3].Split(' ')) {
            if ($text -ne '') { $licenseFiles += $text }
        }
    }

    if ($null -ne $expectedVersion) {
        $rootDir = Split-Path -Parent $cmakeDir
        $noLiteral = @(
            'THIRD-PARTY-NOTICES.txt',
            'cmake/license_components.txt',
            'README.md',
            'installer/windows/RELEASE_TEMPLATE.md'
        )
        foreach ($rel in $noLiteral) {
            $p = Join-Path $rootDir $rel
            if (-not (Test-Path -LiteralPath $p)) {
                if ($rel -eq 'THIRD-PARTY-NOTICES.txt') { $problems += "THIRD-PARTY-NOTICES.txt missing: $p" }
                continue
            }
            $body = Get-Content -LiteralPath $p -Raw -Encoding UTF8
            if ($body.Contains($expectedVersion)) {
                $problems += "$rel hardcodes the app version '$expectedVersion' (§2.2 forbids a second literal)"
            }
        }
    }

    foreach ($bin in $binaries) {
        if ($covered -notcontains $bin) {
            $problems += "binary has no license attribution: $bin"
        }
    }
    foreach ($bin in $covered) {
        if ($bin -ne '' -and $bin -ne 'qt.conf' -and ($whiteEntries -notcontains $bin)) {
            $problems += "license table references a file not in whitelist: $bin"
        }
    }

    $hashes = @{}
    foreach ($line in Get-Content -LiteralPath $checksumsPath -Encoding UTF8) {
        $t = $line.Trim()
        if ($t -eq '' -or $t.StartsWith('#')) { continue }
        $m = [regex]::Match($t, '^([0-9a-fA-F]{64})\s+\*?(.+)$')
        if (-not $m.Success) {
            $problems += "checksum row malformed: $t"
            continue
        }
        $hashes[$m.Groups[2].Value.Trim()] = $m.Groups[1].Value.ToLowerInvariant()
    }
    $licenseFiles = @($licenseFiles | Sort-Object -Unique)
    foreach ($text in $licenseFiles) {
        # 只有 licenses/ 下的全文进哈希表；LICENSE 与 THIRD-PARTY-NOTICES.txt 是根文件，
        # 由 A6 的集合比较覆盖（§6.2：LICENSE 逐字复制，不参与 licenses/ 哈希）。
        if (-not $text.StartsWith('licenses/')) { continue }
        if (-not $hashes.ContainsKey($text)) {
            $problems += "license text has no checksum: $text"
        }
    }

    if ($problems.Count -gt 0) {
        Add-Fail 'A13' ("data tables inconsistent:`n    " + ($problems -join "`n    "))
    } else {
        Add-Pass 'A13' ("$($binaries.Count) binaries attributed, $($licenseFiles.Count) license texts, $($hashes.Count) checksums")
    }
}

# ---------------------------------------------------------------------------
# A1–A5 / A9 / A10（需要 stage）
# ---------------------------------------------------------------------------
function Invoke-StageChecks {
    if (-not (Test-Path -LiteralPath $Stage)) {
        throw "stage not found: $Stage"
    }

    $whiteEntries = Get-WhitelistEntries $Whitelist $BuildType
    $files = Get-RelativePaths $Stage
    $all = @($files.Keys | Sort-Object)

    # ---- A1 白名单双向集合 ----
    $shipped = @($all | Where-Object { $_ -match '\.(exe|dll)$' -or $_ -eq 'qt.conf' })
    $missing = @($whiteEntries | Where-Object { $shipped -notcontains $_ })
    $extra = @($shipped | Where-Object { $whiteEntries -notcontains $_ })
    if ($missing.Count -gt 0 -or $extra.Count -gt 0) {
        Add-Fail 'A1' ("whitelist mismatch; missing: " + (Format-Set $missing) + "; unexpected: " + (Format-Set $extra))
    } else {
        Add-Pass 'A1' ("$($whiteEntries.Count) entries, exact match")
    }

    # ---- A2 flavor ----
    $sdl2 = Get-Sdl2Name $BuildType
    $isRelease = $ExpectRelease -or ($BuildType -eq 'Release')
    if ($isRelease) {
        $debugish = @($all | Where-Object { $_ -match '-d-' -or $_ -eq 'SDL2d.dll' })
        if ($debugish.Count -gt 0) {
            Add-Fail 'A2' ("release package contains debug artifacts (build/packaging config mismatch): " + (Format-Set $debugish))
        } elseif ($all -notcontains 'SDL2.dll') {
            Add-Fail 'A2' "release package is missing SDL2.dll"
        } else {
            Add-Pass 'A2' 'no debug artifacts, SDL2.dll present'
        }
    } else {
        if ($all -notcontains 'SDL2d.dll') {
            Add-Fail 'A2' 'debug package is missing SDL2d.dll'
        } else {
            Add-Pass 'A2' 'SDL2d.dll present (debug flavor)'
        }
    }

    # ---- A3 包内导入闭包自洽 ----
    # 「系统依赖」的判据不用枚举名单（Win7..Win11 的系统 DLL 只会越来越多，硬编码
    # 迟早漏掉 MFPlat / d3d11 / dxgi 这类），改为两条可判定的事实：
    #   ① API set（api-ms-win-* / ext-ms-*）由 loader 虚拟解析；
    #   ② 该名字存在于 %SystemRoot%\System32 —— 即回落到系统目录仍然能加载。
    # 剩下的才必须能在**包内**解析；这类依赖如果能在 Qt 或 MinGW 安装目录找到，
    # 说明包缺件、只是恰好被开发机的 PATH 掩盖了，同样算失败。
    $objdump = Get-Command objdump -ErrorAction SilentlyContinue
    if ($null -eq $objdump) {
        Add-Fail 'A3' 'objdump not on PATH (MinGW bin missing); cannot verify import closure'
    } else {
        $stageNames = @{}
        foreach ($key in $all) { $stageNames[[System.IO.Path]::GetFileName($key).ToLowerInvariant()] = $key }
        $system32 = Join-Path $env:SystemRoot 'System32'
        $unresolved = @()
        foreach ($key in $all) {
            if ($key -notmatch '\.(exe|dll)$') { continue }
            $full = $files[$key].FullName
            $imports = & $objdump.Source -p $full | ForEach-Object {
                $m = [regex]::Match($_, 'DLL Name:\s*(\S+)')
                if ($m.Success) { $m.Groups[1].Value }
            }
            foreach ($dep in $imports) {
                $lower = $dep.ToLowerInvariant()
                if ($stageNames.ContainsKey($lower)) { continue }
                if ($lower -match '^(api-ms-win-|ext-ms-)') { continue }
                if (Test-Path -LiteralPath (Join-Path $system32 $dep)) { continue }
                $unresolved += "$key -> $dep"
            }
        }
        if ($unresolved.Count -gt 0) {
            Add-Fail 'A3' ("imports not resolvable inside the package:`n    " + ($unresolved -join "`n    "))
        } else {
            Add-Pass 'A3' 'every non-system import resolves inside the package'
        }
    }

    # ---- A4 qt.conf ----
    $qtConf = Join-Path $Stage 'qt.conf'
    if (-not (Test-Path -LiteralPath $qtConf)) {
        Add-Fail 'A4' 'qt.conf missing'
    } else {
        $text = Get-Content -LiteralPath $qtConf -Raw
        if ($text -match '(?m)^\[Paths\]' -and $text -match '(?m)^Plugins=\.\s*$') {
            Add-Pass 'A4' 'qt.conf has [Paths] and Plugins=.'
        } else {
            Add-Fail 'A4' "qt.conf content wrong: $($text -replace "`r?`n", ' | ')"
        }
    }

    # ---- A5 无音频素材 ----
    $musicProblems = @()
    if (-not $files.ContainsKey('music/README.txt')) {
        $musicProblems += 'music/README.txt missing'
    }
    $musicFiles = @($all | Where-Object { $_.StartsWith('music/') -and $_ -ne 'music/README.txt' })
    if ($musicFiles.Count -gt 0) { $musicProblems += ('music/ has extra entries: ' + (Format-Set $musicFiles)) }
    $audio = @($all | Where-Object { $_ -match '\.(mp3|flac|ogg|wav|m4a|ape)$' })
    if ($audio.Count -gt 0) { $musicProblems += ('audio files shipped: ' + (Format-Set $audio)) }
    if ($musicProblems.Count -gt 0) {
        Add-Fail 'A5' ($musicProblems -join '; ')
    } else {
        Add-Pass 'A5' 'no audio assets, music/ holds only README.txt'
    }

    # ---- A6 许可文件集合（双向）----
    # 期望集来自 license_components.txt 第 4 列的并集；实际集是包内 LICENSE +
    # THIRD-PARTY-NOTICES.txt + licenses/*。
    $componentsPath = Join-Path (Split-Path -Parent $Whitelist) 'license_components.txt'
    # THIRD-PARTY-NOTICES.txt 是「唯一人类可读入口」，它是派生文档而不是某个组件的
    # 许可全文，因此不出现在任何一行的「许可文件列表」里；集合比较时显式补上。
    $expectedLicenses = @('THIRD-PARTY-NOTICES.txt')
    $noticeStrings = @()
    $dataRows = @()
    if (Test-Path -LiteralPath $componentsPath) {
        $dataRows = @(Get-Content -LiteralPath $componentsPath -Encoding UTF8 |
            Where-Object { $_.Trim() -ne '' -and -not $_.Trim().StartsWith('#') })
        foreach ($row in $dataRows) {
            $cols = $row.Split('|') | ForEach-Object { $_.Trim() }
            if ($cols.Count -lt 8) { continue }
            foreach ($text in $cols[3].Split(' ')) {
                if ($text -ne '') { $expectedLicenses += $text }
            }
            if ($cols[7] -ne '') { $noticeStrings += $cols[7] }
        }
    }

    # 同一个文本可能被多个组件引用（LGPL 被 Qt 与 FFmpeg 共用），集合比较前先去重，
    # 否则「15 个许可文件」这类计数会把引用次数当成文件数。
    $expectedLicenses = @($expectedLicenses | Sort-Object -Unique)
    $actualLicenses = @($all | Where-Object { $_ -eq 'LICENSE' -or $_ -eq 'THIRD-PARTY-NOTICES.txt' -or $_.StartsWith('licenses/') })
    if ($dataRows.Count -eq 0) {
        Add-Fail 'A6' "license_components.txt missing or empty: $componentsPath"
    } else {
        $missingLicense = @($expectedLicenses | Where-Object { $actualLicenses -notcontains $_ } | Sort-Object -Unique)
        $extraLicense = @($actualLicenses | Where-Object { $expectedLicenses -notcontains $_ })
        if ($missingLicense.Count -gt 0 -or $extraLicense.Count -gt 0) {
            Add-Fail 'A6' ("license set mismatch; missing: " + (Format-Set $missingLicense) + "; unexpected: " + (Format-Set $extraLicense))
        } else {
            Add-Pass 'A6' ("$($expectedLicenses.Count) license files, exact match with license_components.txt")
        }
    }

    # ---- A7 licenses/* 逐文件哈希 ----
    $checksumsPath = Join-Path (Split-Path -Parent $Whitelist) 'license_checksums.txt'
    if (-not (Test-Path -LiteralPath $checksumsPath)) {
        Add-Fail 'A7' "license_checksums.txt missing: $checksumsPath"
    } else {
        $expectedHashes = @{}
        foreach ($line in Get-Content -LiteralPath $checksumsPath -Encoding UTF8) {
            $t = $line.Trim()
            if ($t -eq '' -or $t.StartsWith('#')) { continue }
            $m = [regex]::Match($t, '^([0-9a-fA-F]{64})\s+\*?(.+)$')
            if ($m.Success) { $expectedHashes[$m.Groups[2].Value.Trim()] = $m.Groups[1].Value.ToLowerInvariant() }
        }
        $hashProblems = @()
        foreach ($key in @($actualLicenses | Where-Object { $_.StartsWith('licenses/') })) {
            if (-not $expectedHashes.ContainsKey($key)) {
                $hashProblems += "no checksum recorded: $key"
                continue
            }
            $actualHash = Get-Sha256 $files[$key].FullName
            if ($actualHash -ne $expectedHashes[$key]) {
                $hashProblems += "$key sha256 mismatch (packaged $actualHash, recorded $($expectedHashes[$key]))"
            }
        }
        foreach ($key in $expectedHashes.Keys) {
            if ($actualLicenses -notcontains $key) { $hashProblems += "checksum recorded for a file not in the package: $key" }
        }
        if ($hashProblems.Count -gt 0) {
            Add-Fail 'A7' ($hashProblems -join '; ')
        } else {
            Add-Pass 'A7' ("$($expectedHashes.Count) license texts, all hashes match")
        }
    }

    # ---- A8 通知覆盖 12 主体且是可信纯文本 ----
    $noticePath = Join-Path $Stage 'THIRD-PARTY-NOTICES.txt'
    if (-not (Test-Path -LiteralPath $noticePath)) {
        Add-Fail 'A8' 'THIRD-PARTY-NOTICES.txt missing'
    } else {
        $noticeBytes = [System.IO.File]::ReadAllBytes($noticePath)
        $hasBom = ($noticeBytes.Length -ge 3 -and $noticeBytes[0] -eq 0xEF -and $noticeBytes[1] -eq 0xBB -and $noticeBytes[2] -eq 0xBF)
        $notice = [System.Text.Encoding]::UTF8.GetString($noticeBytes)
        $noticeProblems = @()
        if ($hasBom) { $noticeProblems += 'file has a UTF-8 BOM (must be BOM-less)' }
        foreach ($needle in $noticeStrings) {
            if (-not $notice.Contains($needle)) { $noticeProblems += "subject not covered: $needle" }
        }
        foreach ($marker in @('TODO', 'TBD', 'XXX')) {
            if ($notice.Contains($marker)) { $noticeProblems += "placeholder marker present: $marker" }
        }
        # Markdown 表格：分隔行（---|---）与以 | 开头的表格行都不允许（安装器用 ShellExec
        # 打开本文件，渲染器不存在，表格语法只会变成噪声）。
        $lines = $notice -split "`r?`n"
        $markdownTable = @($lines | Where-Object { $_ -match '^\s*\|' -or $_ -match '^\s*[-:]{3,}\s*\|' })
        if ($markdownTable.Count -gt 0) { $noticeProblems += "markdown table syntax on $($markdownTable.Count) line(s)" }
        if ($noticeStrings.Count -ne 12) { $noticeProblems += "license_components.txt declares $($noticeStrings.Count) subjects, expected 12" }
        if ($noticeProblems.Count -gt 0) {
            Add-Fail 'A8' ($noticeProblems -join '; ')
        } else {
            Add-Pass 'A8' "$($noticeStrings.Count) subjects covered, no placeholders, plain text"
        }
    }

    # ---- A9 无未认领文件 ----
    $allowed = New-Object System.Collections.Generic.List[string]
    foreach ($entry in $whiteEntries) { $allowed.Add($entry) }
    $allowed.Add('music/README.txt')
    if ($files.ContainsKey('LICENSE')) { $allowed.Add('LICENSE') }
    if ($files.ContainsKey('THIRD-PARTY-NOTICES.txt')) { $allowed.Add('THIRD-PARTY-NOTICES.txt') }
    foreach ($key in $all) {
        if ($key.StartsWith('licenses/')) { $allowed.Add($key) }
    }
    if ($files.ContainsKey('portable.marker')) { $allowed.Add('portable.marker') }
    $unclaimed = @($all | Where-Object { $allowed -notcontains $_ })
    if ($unclaimed.Count -gt 0) {
        Add-Fail 'A9' ("unclaimed files in package: " + (Format-Set $unclaimed))
    } else {
        Add-Pass 'A9' "$($all.Count) files, all claimed"
    }

    # ---- A10 版本一致 ----
    $versionProblems = @()
    $stageExe = Join-Path $Stage 'SoundBridge.exe'
    if (-not (Test-Path -LiteralPath $stageExe)) {
        Add-Fail 'A10' 'stage exe missing'
    } else {
        $raw = ''
        if (Test-Path -LiteralPath $VersionFile) {
            $raw = (Get-Content -LiteralPath $VersionFile -Raw).Trim()
        }
        $expected = Get-FourPart $raw
        if ($null -eq $expected) {
            $versionProblems += "VERSION file unreadable or not four-part: '$raw'"
        } else {
            $info = [System.Diagnostics.FileVersionInfo]::GetVersionInfo((Resolve-Path -LiteralPath $stageExe).Path)
            foreach ($field in @('FileVersion', 'ProductVersion')) {
                $got = Get-FourPart $info.$field
                if ($got -ne $expected) {
                    $versionProblems += "$field = '$($info.$field)' (normalized '$got'), VERSION = '$raw' (normalized '$expected')"
                }
            }
        }
        if (Test-Path -LiteralPath $AppExe) {
            $a = Get-Sha256 $AppExe
            $b = Get-Sha256 $stageExe
            if ($a -ne $b) {
                $versionProblems += "stage exe SHA256 != build output ($b != $a)"
            }
        } else {
            $versionProblems += "build output not found: $AppExe"
        }
        if ($versionProblems.Count -gt 0) {
            Add-Fail 'A10' ($versionProblems -join '; ')
        } else {
            Add-Pass 'A10' "FileVersion/ProductVersion == $raw, stage exe == build output"
        }
    }

    # ---- 体积预算（§3.5）----
    # 这不是 §8 的 A 类判据（§8.1 的编号表里没有它），因此独立成 PKG-BUDGET 行。
    # 口径刻意与 §3.5 第 4 条一致：超限要**报备**而不是硬砍——该条明确「宁可超限并
    # 公开说明，不做用户看不出但会出事的减法」，所以超预算只报不红。硬门禁放在 2 倍
    # 预算上，防的是「悄悄退回 256 MB」那类回退，而不是正常的小幅超限。
    # Debug 不评：§3.5 的三个数字是 Release 口径（Debug dist 本身大 60%）。
    if ($ExpectRelease) {
        # 不用 Measure-Object：同类模块自动加载的坑（见 Get-Sha256 上方注释），
        # 这里用最简单的累加，行为一样且零依赖。
        $bytes = 0
        foreach ($f in Get-ChildItem -LiteralPath $Stage -Recurse -File) { $bytes += $f.Length }
        $mb = [math]::Round($bytes / 1e6, 2)
        $limitMb = 70
        if ($mb -gt ($limitMb * 2)) {
            Add-Fail 'BUDGET' "stage is $mb MB, more than 2x the $limitMb MB budget (regression)"
        } elseif ($mb -gt $limitMb) {
            Write-Host ("PKG-BUDGET over: stage {0} MB > {1} MB budget (spec 3.5 step 4: report, do not hard-cut)" -f $mb, $limitMb)
        } else {
            Add-Pass 'BUDGET' ("stage $mb MB <= $limitMb MB")
        }
    }
}

# ---------------------------------------------------------------------------
# main
# ---------------------------------------------------------------------------
if ([string]::IsNullOrWhiteSpace($Whitelist)) { throw '-Whitelist is required' }

# 一行宿主自检：这个脚本会被三种宿主拉起（开发者手动、CMake COMMAND、CI 里 pwsh 下的
# 子 powershell.exe），历史上正是在第三种宿主上踩到模块不可用。出问题先看这行的版本。
Write-Host ("verify_package: PowerShell {0} / {1}" -f $PSVersionTable.PSVersion, $env:PROCESSOR_ARCHITECTURE)

Invoke-DataChecks

if (-not $DataOnly) {
    if ([string]::IsNullOrWhiteSpace($Stage)) { throw '-Stage is required unless -DataOnly' }
    if ([string]::IsNullOrWhiteSpace($VersionFile)) { throw '-VersionFile is required unless -DataOnly' }
    Invoke-StageChecks
}

foreach ($line in $script:Passes) { Write-Host $line }
foreach ($line in $script:Failures) { Write-Host $line -ForegroundColor Red }

if ($script:Failures.Count -gt 0) {
    Write-Host ""
    Write-Host "$($script:Failures.Count) package criterion/criteria failed" -ForegroundColor Red
    exit 1
}

Write-Host ""
Write-Host "package verification passed ($($script:Passes.Count) criteria)" -ForegroundColor Green
exit 0
