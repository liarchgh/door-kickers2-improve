#Requires -Version 5.1
<#
.SYNOPSIS
  Door Kickers 2 - Tactical Planning Suite One-Click Prerequisite Setup (dk2ml Online Installer)
  《破门而入2》战术规划增强套件 — 图形化一键前置安装器（在线拉取官方 dk2ml）
#>
[CmdletBinding()]
param(
    [switch]$SelfTest,
    [string]$GameDirOverride = ""
)

$ErrorActionPreference = "Stop"
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12

$script:RepoReleasesLatestUrl = "https://github.com/gabrweu/doorkickers-modloader/releases/latest"
$script:ShortcutName = "破门而入2 (Mod沙盒).lnk"

function Find-DoorKickers2Dir {
    param([string]$Hint = "")
    if (-not [string]::IsNullOrWhiteSpace($Hint) -and (Test-Path (Join-Path $Hint "DoorKickers2.exe"))) {
        return $Hint
    }

    $steamPaths = New-Object System.Collections.Generic.List[string]
    foreach ($regPath in @(
        "HKCU:\Software\Valve\Steam",
        "HKLM:\SOFTWARE\WOW6432Node\Valve\Steam",
        "HKLM:\SOFTWARE\Valve\Steam"
    )) {
        try {
            $props = Get-ItemProperty -Path $regPath -ErrorAction SilentlyContinue
            if ($props) {
                foreach ($propName in @("SteamPath", "InstallPath")) {
                    $val = $props.$propName
                    if (-not [string]::IsNullOrWhiteSpace($val)) {
                        $norm = $val.Replace("/", "\").TrimEnd("\")
                        if (-not $steamPaths.Contains($norm)) { $steamPaths.Add($norm) }
                    }
                }
            }
        } catch {}
    }

    $libraryRoots = New-Object System.Collections.Generic.List[string]
    foreach ($sp in $steamPaths) {
        if (-not $libraryRoots.Contains($sp)) { $libraryRoots.Add($sp) }
        $vdf = Join-Path $sp "steamapps\libraryfolders.vdf"
        if (Test-Path $vdf) {
            try {
                $content = Get-Content -Path $vdf -Raw -Encoding UTF8
                $matches = [regex]::Matches($content, '"path"\s+"([^"]+)"')
                foreach ($m in $matches) {
                    $p = $m.Groups[1].Value.Replace("\\", "\").Replace("/", "\").TrimEnd("\")
                    if (-not [string]::IsNullOrWhiteSpace($p) -and -not $libraryRoots.Contains($p)) {
                        $libraryRoots.Add($p)
                    }
                }
            } catch {}
        }
    }

    foreach ($lib in $libraryRoots) {
        $candidate = Join-Path $lib "steamapps\common\DoorKickers2"
        if (Test-Path (Join-Path $candidate "DoorKickers2.exe")) {
            return $candidate
        }
    }

    # Fallback check on common library paths across logical drives
    foreach ($drv in (Get-PSDrive -PSProvider FileSystem -ErrorAction SilentlyContinue)) {
        foreach ($sub in @(
            "SteamLibrary\steamapps\common\DoorKickers2",
            "Program Files (x86)\Steam\steamapps\common\DoorKickers2",
            "Games\Steam\steamapps\common\DoorKickers2",
            "Game\Steam\steamapps\common\DoorKickers2"
        )) {
            $cand = Join-Path $drv.Root $sub
            if (Test-Path (Join-Path $cand "DoorKickers2.exe")) {
                return $cand
            }
        }
    }

    return ""
}

function Resolve-LatestDk2mlAsset {
    $req = [System.Net.HttpWebRequest]::Create($script:RepoReleasesLatestUrl)
    $req.AllowAutoRedirect = $false
    $req.UserAgent = "Mozilla/5.0 (Windows NT 10.0; Win64; x64)"
    $req.Timeout = 15000
    $resp = $req.GetResponse()
    try {
        $loc = $resp.Headers["Location"]
    } finally {
        $resp.Close()
    }

    if ([string]::IsNullOrWhiteSpace($loc)) {
        throw "未能解析官方最新版跳转地址 / Failed to resolve latest release redirect."
    }

    $tag = ($loc.TrimEnd("/") -split "/")[-1]
    if ([string]::IsNullOrWhiteSpace($tag)) {
        throw "无法提取版本号 / Failed to parse release tag from: $loc"
    }

    $assetUrl = ""
    $assetName = "dk2ml-loader-$tag.zip"
    try {
        $expandedUrl = "https://github.com/gabrweu/doorkickers-modloader/releases/expanded_assets/$tag"
        $html = (Invoke-WebRequest -Uri $expandedUrl -UseBasicParsing -UserAgent "Mozilla/5.0" -TimeoutSec 15).Content
        $matches = [regex]::Matches($html, 'href="(/gabrweu/doorkickers-modloader/releases/download/[^"]*dk2ml-loader[^"]*\.zip)"')
        if ($matches.Count -gt 0) {
            $relPath = $matches[0].Groups[1].Value
            $assetUrl = "https://github.com$relPath"
            $assetName = ($relPath -split "/")[-1]
        }
    } catch {}

    if ([string]::IsNullOrWhiteSpace($assetUrl)) {
        $assetUrl = "https://github.com/gabrweu/doorkickers-modloader/releases/download/$tag/$assetName"
    }

    return [pscustomobject]@{
        Tag       = $tag
        AssetName = $assetName
        Url       = $assetUrl
    }
}

function Test-Dk2mlInstalled {
    param([string]$GameDir)
    if ([string]::IsNullOrWhiteSpace($GameDir)) { return $false }
    return (Test-Path (Join-Path $GameDir "dk2ml.dll")) -and (Test-Path (Join-Path $GameDir "dbghelp.dll"))
}

function Install-Dk2mlToDir {
    param(
        [string]$GameDir,
        [scriptblock]$LogFn = { param($m) Write-Host $m },
        [scriptblock]$ProgressFn = { param($p) }
    )

    if ([string]::IsNullOrWhiteSpace($GameDir) -or -not (Test-Path $GameDir)) {
        throw "无效的游戏目录 / Invalid game directory."
    }

    & $ProgressFn 10
    & $LogFn "正在查询 GitHub 官方最新版 dk2ml... / Checking latest official dk2ml release..."
    $release = Resolve-LatestDk2mlAsset
    & $LogFn ("发现最新版本 / Latest release: {0} ({1})" -f $release.Tag, $release.AssetName)

    $tempRoot = Join-Path $env:TEMP ("dk2ml_tps_setup_" + [guid]::NewGuid().ToString("N").Substring(0, 8))
    $zipPath = Join-Path $tempRoot $release.AssetName
    $extractDir = Join-Path $tempRoot "extracted"
    New-Item -ItemType Directory -Force -Path $tempRoot, $extractDir | Out-Null

    try {
        & $ProgressFn 30
        & $LogFn ("正在从 GitHub 下载官方安装包... / Downloading from GitHub: {0}" -f $release.Url)
        Invoke-WebRequest -Uri $release.Url -OutFile $zipPath -UseBasicParsing -UserAgent "Mozilla/5.0" -TimeoutSec 60

        & $ProgressFn 65
        & $LogFn "正在解压并校验文件... / Extracting and verifying files..."
        Expand-Archive -Path $zipPath -DestinationPath $extractDir -Force

        $dk2mlDll = Get-ChildItem -Path $extractDir -Filter "dk2ml.dll" -Recurse | Select-Object -First 1
        $dbghelpDll = Get-ChildItem -Path $extractDir -Filter "dbghelp.dll" -Recurse | Select-Object -First 1
        if (-not $dk2mlDll -or -not $dbghelpDll) {
            throw "官方压缩包缺少 dk2ml.dll 或 dbghelp.dll / Archive missing required DLLs."
        }

        & $ProgressFn 82
        & $LogFn ("正在写入游戏目录 / Installing to: {0}" -f $GameDir)
        Copy-Item -Path $dk2mlDll.FullName -Destination (Join-Path $GameDir "dk2ml.dll") -Force
        Copy-Item -Path $dbghelpDll.FullName -Destination (Join-Path $GameDir "dbghelp.dll") -Force

        $symFiles = Get-ChildItem -Path $extractDir -Filter "*.dk2sym" -Recurse -ErrorAction SilentlyContinue
        foreach ($sf in $symFiles) {
            Copy-Item -Path $sf.FullName -Destination (Join-Path $GameDir $sf.Name) -Force
            & $LogFn ("已同步符号包 / Installed symbol pack: {0}" -f $sf.Name)
        }

        & $ProgressFn 95
        return $release.Tag
    } finally {
        Remove-Item -Path $tempRoot -Recurse -Force -ErrorAction SilentlyContinue
    }
}

function Uninstall-Dk2mlFromDir {
    param(
        [string]$GameDir,
        [scriptblock]$LogFn = { param($m) Write-Host $m }
    )
    if ([string]::IsNullOrWhiteSpace($GameDir) -or -not (Test-Path $GameDir)) {
        throw "无效的游戏目录 / Invalid game directory."
    }

    $removed = 0
    foreach ($name in @("dk2ml.dll", "dbghelp.dll")) {
        $p = Join-Path $GameDir $name
        if (Test-Path $p) {
            Remove-Item -Path $p -Force
            & $LogFn ("已移除 / Removed: {0}" -f $name)
            $removed++
        }
    }
    foreach ($sf in (Get-ChildItem -Path $GameDir -Filter "dk2ml-symbols-*.dk2sym" -ErrorAction SilentlyContinue)) {
        Remove-Item -Path $sf.FullName -Force
        & $LogFn ("已移除 / Removed: {0}" -f $sf.Name)
        $removed++
    }
    return $removed
}

function New-SandboxDesktopShortcut {
    param([string]$GameDir)
    $sandboxExe = Join-Path $GameDir "DoorKickers2_sandbox.exe"
    $mainExe = Join-Path $GameDir "DoorKickers2.exe"
    if (-not (Test-Path $sandboxExe)) { return $false }

    $desktop = [Environment]::GetFolderPath("Desktop")
    $lnkPath = Join-Path $desktop $script:ShortcutName
    $wsh = New-Object -ComObject WScript.Shell
    $sc = $wsh.CreateShortcut($lnkPath)
    $sc.TargetPath = $sandboxExe
    $sc.WorkingDirectory = $GameDir
    if (Test-Path $mainExe) { $sc.IconLocation = "$mainExe,0" }
    $sc.Description = "Launch Door Kickers 2 in Sandbox Mode (dk2ml)"
    $sc.Save()
    return $true
}

function Remove-SandboxDesktopShortcut {
    $desktop = [Environment]::GetFolderPath("Desktop")
    $lnkPath = Join-Path $desktop $script:ShortcutName
    if (Test-Path $lnkPath) {
        Remove-Item -Path $lnkPath -Force -ErrorAction SilentlyContinue
        return $true
    }
    return $false
}

if ($SelfTest) {
    Write-Host "[SelfTest] Detecting Door Kickers 2 directory..."
    $detected = Find-DoorKickers2Dir -Hint $GameDirOverride
    if ([string]::IsNullOrWhiteSpace($detected)) {
        throw "[SelfTest] Failed to auto-detect DoorKickers2 directory."
    }
    Write-Host "[SelfTest] Auto-detected game dir: $detected"

    $sandboxTestDir = Join-Path $env:TEMP ("dk2_selftest_" + [guid]::NewGuid().ToString("N").Substring(0, 8))
    New-Item -ItemType Directory -Force -Path $sandboxTestDir | Out-Null
    try {
        $tag = Install-Dk2mlToDir -GameDir $sandboxTestDir
        if (-not (Test-Dk2mlInstalled -GameDir $sandboxTestDir)) {
            throw "[SelfTest] dk2ml.dll or dbghelp.dll missing after install."
        }
        Write-Host "[SelfTest] Online install verified ($tag)."
        $removed = Uninstall-Dk2mlFromDir -GameDir $sandboxTestDir
        if ($removed -lt 2 -or (Test-Dk2mlInstalled -GameDir $sandboxTestDir)) {
            throw "[SelfTest] Uninstall verification failed."
        }
        Write-Host "[SelfTest] Uninstall verified ($removed files removed)."
        Write-Host "[SelfTest] ALL PASSED."
        exit 0
    } finally {
        Remove-Item -Path $sandboxTestDir -Recurse -Force -ErrorAction SilentlyContinue
    }
}

# ============================================================================
# WinForms Bilingual GUI (Zero external dependencies, DPI-aware)
# ============================================================================
Add-Type -AssemblyName System.Windows.Forms
Add-Type -AssemblyName System.Drawing

try {
    Add-Type -TypeDefinition @"
using System.Runtime.InteropServices;
public static class NativeDpi {
    [DllImport("user32.dll")]
    public static extern bool SetProcessDPIAware();
}
"@ -ErrorAction SilentlyContinue
    [NativeDpi]::SetProcessDPIAware() | Out-Null
} catch {}

[System.Windows.Forms.Application]::EnableVisualStyles()

# Query current display DPI scale so fixed layout scales cleanly at 100%..200%+ DPI
$dpiScale = 1.0
try {
    $tmpBmp = New-Object System.Drawing.Bitmap(1, 1)
    $tmpG = [System.Drawing.Graphics]::FromImage($tmpBmp)
    $dpiScale = [Math]::Max(1.0, $tmpG.DpiX / 96.0)
    $tmpG.Dispose()
    $tmpBmp.Dispose()
} catch {}

function Sx([int]$v) { return [int][Math]::Round($v * $dpiScale) }

$form = New-Object System.Windows.Forms.Form
$form.Text = "战术规划增强套件 — 一键安装前置 / One-Click Setup"
$form.ClientSize = New-Object System.Drawing.Size((Sx 760), (Sx 520))
$form.StartPosition = "CenterScreen"
$form.FormBorderStyle = "FixedDialog"
$form.MaximizeBox = $false
$form.BackColor = [System.Drawing.Color]::FromArgb(24, 28, 36)
$form.ForeColor = [System.Drawing.Color]::FromArgb(236, 240, 246)
$form.Font = New-Object System.Drawing.Font("Microsoft YaHei UI", 9.5)

$titleLbl = New-Object System.Windows.Forms.Label
$titleLbl.Text = "《破门而入2》战术规划增强套件 — 一键前置安装器"
$titleLbl.UseMnemonic = $false
$titleLbl.Font = New-Object System.Drawing.Font("Microsoft YaHei UI", 13, [System.Drawing.FontStyle]::Bold)
$titleLbl.ForeColor = [System.Drawing.Color]::FromArgb(255, 206, 86)
$titleLbl.Location = New-Object System.Drawing.Point((Sx 22), (Sx 16))
$titleLbl.Size = New-Object System.Drawing.Size((Sx 716), (Sx 32))
$form.Controls.Add($titleLbl)

$subLbl = New-Object System.Windows.Forms.Label
$subLbl.Text = "Tactical Planning Suite — Official dk2ml Online One-Click Installer (GitHub)"
$subLbl.UseMnemonic = $false
$subLbl.ForeColor = [System.Drawing.Color]::FromArgb(156, 174, 198)
$subLbl.Location = New-Object System.Drawing.Point((Sx 24), (Sx 50))
$subLbl.Size = New-Object System.Drawing.Size((Sx 712), (Sx 24))
$form.Controls.Add($subLbl)

$dirLbl = New-Object System.Windows.Forms.Label
$dirLbl.Text = "游戏安装目录 / Door Kickers 2 Directory:"
$dirLbl.UseMnemonic = $false
$dirLbl.Location = New-Object System.Drawing.Point((Sx 24), (Sx 84))
$dirLbl.Size = New-Object System.Drawing.Size((Sx 712), (Sx 22))
$form.Controls.Add($dirLbl)

$txtDir = New-Object System.Windows.Forms.TextBox
$txtDir.Location = New-Object System.Drawing.Point((Sx 24), (Sx 110))
$txtDir.Size = New-Object System.Drawing.Size((Sx 574), (Sx 28))
$txtDir.BackColor = [System.Drawing.Color]::FromArgb(36, 42, 54)
$txtDir.ForeColor = [System.Drawing.Color]::White
$txtDir.BorderStyle = "FixedSingle"
$txtDir.Text = Find-DoorKickers2Dir -Hint $GameDirOverride
$form.Controls.Add($txtDir)

$btnBrowse = New-Object System.Windows.Forms.Button
$btnBrowse.Text = "浏览 / Browse"
$btnBrowse.UseMnemonic = $false
$btnBrowse.Location = New-Object System.Drawing.Point((Sx 606), (Sx 109))
$btnBrowse.Size = New-Object System.Drawing.Size((Sx 130), (Sx 30))
$btnBrowse.FlatStyle = "Flat"
$btnBrowse.BackColor = [System.Drawing.Color]::FromArgb(54, 64, 82)
$btnBrowse.ForeColor = [System.Drawing.Color]::White
$form.Controls.Add($btnBrowse)

$lblStatus = New-Object System.Windows.Forms.Label
$lblStatus.UseMnemonic = $false
$lblStatus.Location = New-Object System.Drawing.Point((Sx 24), (Sx 148))
$lblStatus.Size = New-Object System.Drawing.Size((Sx 712), (Sx 24))
$form.Controls.Add($lblStatus)

$chkShortcut = New-Object System.Windows.Forms.CheckBox
$chkShortcut.Text = "创建桌面「破门而入2 (Mod沙盒)」快捷方式 / Create Desktop Sandbox Shortcut"
$chkShortcut.UseMnemonic = $false
$chkShortcut.Location = New-Object System.Drawing.Point((Sx 24), (Sx 180))
$chkShortcut.Size = New-Object System.Drawing.Size((Sx 712), (Sx 26))
$chkShortcut.Checked = $true
$form.Controls.Add($chkShortcut)

$chkLaunch = New-Object System.Windows.Forms.CheckBox
$chkLaunch.Text = "安装完成后立即以沙盒模式启动游戏 / Launch DoorKickers2_sandbox.exe After Install"
$chkLaunch.UseMnemonic = $false
$chkLaunch.Location = New-Object System.Drawing.Point((Sx 24), (Sx 210))
$chkLaunch.Size = New-Object System.Drawing.Size((Sx 712), (Sx 26))
$chkLaunch.Checked = $true
$form.Controls.Add($chkLaunch)

$btnInstall = New-Object System.Windows.Forms.Button
$btnInstall.Text = "一键安装 dk2ml 前置并启动 / One-Click Install & Launch"
$btnInstall.UseMnemonic = $false
$btnInstall.Font = New-Object System.Drawing.Font("Microsoft YaHei UI", 10.5, [System.Drawing.FontStyle]::Bold)
$btnInstall.Location = New-Object System.Drawing.Point((Sx 24), (Sx 248))
$btnInstall.Size = New-Object System.Drawing.Size((Sx 712), (Sx 46))
$btnInstall.FlatStyle = "Flat"
$btnInstall.BackColor = [System.Drawing.Color]::FromArgb(46, 134, 222)
$btnInstall.ForeColor = [System.Drawing.Color]::White
$form.Controls.Add($btnInstall)

$btnUninstall = New-Object System.Windows.Forms.Button
$btnUninstall.Text = "一键卸载前置（恢复原版）/ Uninstall & Restore Vanilla"
$btnUninstall.UseMnemonic = $false
$btnUninstall.Location = New-Object System.Drawing.Point((Sx 24), (Sx 304))
$btnUninstall.Size = New-Object System.Drawing.Size((Sx 442), (Sx 34))
$btnUninstall.FlatStyle = "Flat"
$btnUninstall.BackColor = [System.Drawing.Color]::FromArgb(72, 52, 56)
$btnUninstall.ForeColor = [System.Drawing.Color]::White
$form.Controls.Add($btnUninstall)

$btnOpenUrl = New-Object System.Windows.Forms.Button
$btnOpenUrl.Text = "打开官方 GitHub / Open Releases"
$btnOpenUrl.UseMnemonic = $false
$btnOpenUrl.Location = New-Object System.Drawing.Point((Sx 476), (Sx 304))
$btnOpenUrl.Size = New-Object System.Drawing.Size((Sx 260), (Sx 34))
$btnOpenUrl.FlatStyle = "Flat"
$btnOpenUrl.BackColor = [System.Drawing.Color]::FromArgb(52, 62, 78)
$btnOpenUrl.ForeColor = [System.Drawing.Color]::White
$form.Controls.Add($btnOpenUrl)

$progress = New-Object System.Windows.Forms.ProgressBar
$progress.Location = New-Object System.Drawing.Point((Sx 24), (Sx 348))
$progress.Size = New-Object System.Drawing.Size((Sx 712), (Sx 14))
$progress.Style = "Continuous"
$form.Controls.Add($progress)

$txtLog = New-Object System.Windows.Forms.TextBox
$txtLog.Location = New-Object System.Drawing.Point((Sx 24), (Sx 370))
$txtLog.Size = New-Object System.Drawing.Size((Sx 712), (Sx 132))
$txtLog.Multiline = $true
$txtLog.ReadOnly = $true
$txtLog.WordWrap = $true
$txtLog.ScrollBars = "Vertical"
$txtLog.BackColor = [System.Drawing.Color]::FromArgb(16, 20, 26)
$txtLog.ForeColor = [System.Drawing.Color]::FromArgb(196, 212, 230)
$txtLog.BorderStyle = "FixedSingle"
$form.Controls.Add($txtLog)

$appendLog = {
    param([string]$msg)
    $ts = (Get-Date).ToString("HH:mm:ss")
    $txtLog.AppendText("[$ts] $msg`r`n")
    [System.Windows.Forms.Application]::DoEvents()
}

$setProgress = {
    param([int]$val)
    $progress.Value = [Math]::Max(0, [Math]::Min(100, $val))
    [System.Windows.Forms.Application]::DoEvents()
}

$refreshStatus = {
    $d = $txtDir.Text.Trim()
    if ([string]::IsNullOrWhiteSpace($d) -or -not (Test-Path (Join-Path $d "DoorKickers2.exe"))) {
        $lblStatus.Text = "状态 / Status: 未检测到 DoorKickers2.exe，请点击右侧「浏览」手动指定游戏目录。"
        $lblStatus.ForeColor = [System.Drawing.Color]::FromArgb(255, 168, 76)
    } elseif (Test-Dk2mlInstalled -GameDir $d) {
        $lblStatus.Text = "状态 / Status: 已检测到游戏目录，dk2ml 前置已安装（可再次点击更新至官方最新版）。"
        $lblStatus.ForeColor = [System.Drawing.Color]::FromArgb(106, 224, 146)
    } else {
        $lblStatus.Text = "状态 / Status: 已自动定位游戏目录，尚未安装 dk2ml 前置，点击下方按钮一键完成。"
        $lblStatus.ForeColor = [System.Drawing.Color]::FromArgb(112, 204, 255)
    }
}

$setBusy = {
    param([bool]$busy)
    $btnInstall.Enabled = -not $busy
    $btnUninstall.Enabled = -not $busy
    $btnBrowse.Enabled = -not $busy
    $txtDir.Enabled = -not $busy
    [System.Windows.Forms.Application]::DoEvents()
}

$txtDir.Add_TextChanged({ & $refreshStatus })

$btnBrowse.Add_Click({
    $dlg = New-Object System.Windows.Forms.FolderBrowserDialog
    $dlg.Description = "请选择《破门而入2》游戏根目录（包含 DoorKickers2.exe） / Select DoorKickers2 folder"
    if (-not [string]::IsNullOrWhiteSpace($txtDir.Text) -and (Test-Path $txtDir.Text)) {
        $dlg.SelectedPath = $txtDir.Text
    }
    if ($dlg.ShowDialog() -eq [System.Windows.Forms.DialogResult]::OK) {
        $txtDir.Text = $dlg.SelectedPath
        & $refreshStatus
    }
})

$btnOpenUrl.Add_Click({
    Start-Process $script:RepoReleasesLatestUrl
})

$btnInstall.Add_Click({
    $gameDir = $txtDir.Text.Trim()
    if ([string]::IsNullOrWhiteSpace($gameDir) -or -not (Test-Path (Join-Path $gameDir "DoorKickers2.exe"))) {
        [System.Windows.Forms.MessageBox]::Show(
            "未在所选目录找到 DoorKickers2.exe，请先选择正确的游戏根目录。`nDoorKickers2.exe not found in selected folder.",
            "目录无效 / Invalid Directory",
            [System.Windows.Forms.MessageBoxButtons]::OK,
            [System.Windows.Forms.MessageBoxIcon]::Warning
        ) | Out-Null
        return
    }

    $running = Get-Process -Name "DoorKickers2", "DoorKickers2_sandbox" -ErrorAction SilentlyContinue
    if ($running) {
        $ans = [System.Windows.Forms.MessageBox]::Show(
            "检测到《破门而入2》正在运行，安装前置需要先关闭游戏。是否立即自动关闭？`nDoor Kickers 2 is currently running. Close it now to continue?",
            "关闭游戏 / Close Game",
            [System.Windows.Forms.MessageBoxButtons]::YesNo,
            [System.Windows.Forms.MessageBoxIcon]::Question
        )
        if ($ans -ne [System.Windows.Forms.DialogResult]::Yes) { return }
        $running | Stop-Process -Force -ErrorAction SilentlyContinue
        Start-Sleep -Milliseconds 800
    }

    & $setBusy $true
    & $setProgress 5
    try {
        $tag = Install-Dk2mlToDir -GameDir $gameDir -LogFn $appendLog -ProgressFn $setProgress
        if ($chkShortcut.Checked) {
            if (New-SandboxDesktopShortcut -GameDir $gameDir) {
                & $appendLog ("已创建桌面快捷方式 / Desktop shortcut created: {0}" -f $script:ShortcutName)
            }
        }
        & $setProgress 100
        & $refreshStatus
        & $appendLog ("安装成功！官方 dk2ml {0} 已就绪。/ Installation complete!" -f $tag)

        $sandboxExe = Join-Path $gameDir "DoorKickers2_sandbox.exe"
        if ($chkLaunch.Checked -and (Test-Path $sandboxExe)) {
            & $appendLog "正在启动沙盒模式游戏... / Launching DoorKickers2_sandbox.exe..."
            Start-Process -FilePath $sandboxExe -WorkingDirectory $gameDir
        }

        [System.Windows.Forms.MessageBox]::Show(
            "官方 dk2ml ($tag) 安装成功！`n请在游戏内「模组 (Mods)」启用本 Mod，之后每次通过桌面「破门而入2 (Mod沙盒)」启动即可。`n`nOfficial dk2ml ($tag) installed successfully! Enable the mod in-game and launch via DoorKickers2_sandbox.exe.",
            "安装完成 / Setup Complete",
            [System.Windows.Forms.MessageBoxButtons]::OK,
            [System.Windows.Forms.MessageBoxIcon]::Information
        ) | Out-Null
    } catch {
        & $setProgress 0
        & $appendLog ("安装失败 / Error: {0}" -f $_.Exception.Message)
        [System.Windows.Forms.MessageBox]::Show(
            "在线下载或安装失败：`n$($_.Exception.Message)`n`n如因网络无法访问 GitHub，可点击「打开官方 GitHub」手动下载并解压到游戏根目录。`n`nOnline install failed. Check network access to GitHub or use Open Releases.",
            "安装失败 / Setup Failed",
            [System.Windows.Forms.MessageBoxButtons]::OK,
            [System.Windows.Forms.MessageBoxIcon]::Error
        ) | Out-Null
    } finally {
        & $setBusy $false
    }
})

$btnUninstall.Add_Click({
    $gameDir = $txtDir.Text.Trim()
    if ([string]::IsNullOrWhiteSpace($gameDir) -or -not (Test-Path $gameDir)) {
        [System.Windows.Forms.MessageBox]::Show(
            "请先选择有效的游戏目录。/ Please select a valid game directory first.",
            "提示 / Notice",
            [System.Windows.Forms.MessageBoxButtons]::OK,
            [System.Windows.Forms.MessageBoxIcon]::Warning
        ) | Out-Null
        return
    }

    $running = Get-Process -Name "DoorKickers2", "DoorKickers2_sandbox" -ErrorAction SilentlyContinue
    if ($running) {
        [System.Windows.Forms.MessageBox]::Show(
            "请先关闭正在运行的《破门而入2》再卸载。/ Please close Door Kickers 2 before uninstalling.",
            "提示 / Notice",
            [System.Windows.Forms.MessageBoxButtons]::OK,
            [System.Windows.Forms.MessageBoxIcon]::Warning
        ) | Out-Null
        return
    }

    & $setBusy $true
    try {
        $removed = Uninstall-Dk2mlFromDir -GameDir $gameDir -LogFn $appendLog
        if (Remove-SandboxDesktopShortcut) {
            & $appendLog "已移除桌面快捷方式 / Desktop shortcut removed."
        }
        & $refreshStatus
        [System.Windows.Forms.MessageBox]::Show(
            "已清理前置文件（共移除 $removed 项），游戏已恢复纯净原版。`nRemoved $removed prerequisite file(s). Vanilla game restored.",
            "卸载完成 / Uninstall Complete",
            [System.Windows.Forms.MessageBoxButtons]::OK,
            [System.Windows.Forms.MessageBoxIcon]::Information
        ) | Out-Null
    } catch {
        & $appendLog ("卸载失败 / Error: {0}" -f $_.Exception.Message)
    } finally {
        & $setBusy $false
    }
})

& $refreshStatus
& $appendLog "就绪。纯在线拉取官方 GitHub Release（gabrweu/doorkickers-modloader），零第三方捆绑。"
& $appendLog "Ready. Fetches official dk2ml directly from GitHub Releases."
[void]$form.ShowDialog()
