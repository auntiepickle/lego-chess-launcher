# LEGO Chess on Windows 10 and 11. Works in Windows PowerShell 5.1, needs no
# administrator rights, and writes only inside this folder (plus a desktop
# shortcut, if you ask for one). Started by play.cmd and install.cmd.
param([string]$Do = 'play')
$ErrorActionPreference = 'Stop'
$Here  = Split-Path -Parent $PSScriptRoot
$Data  = Join-Path $Here 'data\win'
$Game  = Join-Path $Data 'game'
$Iso   = Join-Path $Data 'disc.iso'
$Saves = Join-Path $Here 'saves'
$Exe   = Join-Path $Game 'Lego Chess.exe'
$Link  = Join-Path $Game 'profiles'
$Setup = '1'     # raise when the game folder must be rebuilt
$CodecSha = '56760E0EA8C8709F4A0C34BEE7289A87188AEDD8BDDFD05F8F62BEE2F3F91238'

function Find-Image {
    foreach ($d in (Join-Path $Here 'disc'), $Here) {
        if (Test-Path -LiteralPath $d) {
            $f = Get-ChildItem -LiteralPath $d -File | Where-Object { $_.Extension -in '.zip', '.img', '.iso', '.bin' -and $_.Length -gt 100MB } | Select-Object -First 1
            if ($f) { return $f.FullName }
        }
    }
}
function Test-Ready { (Test-Path -LiteralPath (Join-Path $Data 'ok')) -and ((Get-Content -LiteralPath (Join-Path $Data 'ok') -TotalCount 1) -eq $Setup) -and (Test-Path -LiteralPath $Exe) -and (Test-Path -LiteralPath $Iso) }
function Test-IsLink($p) { $i = Get-Item -LiteralPath $p -Force -ErrorAction SilentlyContinue; $i -and ($i.Attributes -band [IO.FileAttributes]::ReparsePoint) }
# The link goes first and on its own, so that nothing behind it is ever deleted.
function Remove-Data {
    if (Test-IsLink $Link) { [IO.Directory]::Delete($Link) }
    if (Test-Path -LiteralPath $Data) { Remove-Item -LiteralPath $Data -Recurse -Force }
}

function Test-PC {
    $bad = @()
    if (-not [Environment]::Is64BitOperatingSystem) { $bad += 'This needs 64-bit Windows.' }
    if ($Here.StartsWith('\\')) { $bad += 'This is a network folder. Copy it to a drive of this PC first.' }
    else {
        $drive = New-Object IO.DriveInfo ([IO.Path]::GetPathRoot($Here))
        if ($drive.DriveFormat -ne 'NTFS' -and $drive.DriveFormat -ne 'ReFS') { $bad += "This drive is $($drive.DriveFormat). Copy the folder to your own (NTFS) disk first." }
        if (-not (Test-Ready) -and $drive.AvailableFreeSpace -lt 1500MB) { $bad += 'Needs 1.5 GB free on this drive.' }
    }
    if (-not (Test-Ready) -and -not (Find-Image)) { $bad += "Put your LEGO Chess disc image (.zip, .img or .iso) in: $(Join-Path $Here 'disc')" }
    return ,$bad
}

function Invoke-Setup {
    if (Test-Ready) { return }
    $bad = Test-PC
    if ($bad.Count) { throw ($bad -join "`n") }
    $img = Find-Image; $tool = Join-Path $Here 'bin\legodisc.exe'
    Remove-Data; New-Item -ItemType Directory -Force $Data, $Saves, (Join-Path $Saves 'saves'), (Join-Path $Data 'floppy') | Out-Null
    Write-Host "* Reading the disc image: $(Split-Path -Leaf $img)"
    & $tool iso $img $Iso | Out-Null;  if ($LASTEXITCODE) { throw 'Could not read the disc image.' }
    Write-Host '* Installing the game'
    & $tool game $Iso $Game | Out-Null; if ($LASTEXITCODE) { throw 'Could not unpack the game.' }

    if (-not (Get-ChildItem -LiteralPath $Saves -File)) { Get-ChildItem -LiteralPath $Link -File | Copy-Item -Destination $Saves }
    Remove-Item -LiteralPath $Link -Recurse -Force
    Copy-Item -LiteralPath (Join-Path $Here 'bin\dplayx.dll') -Destination $Game

    # The films need the codec that is on the disc; only the game uses it.
    & "$env:SystemRoot\System32\expand.exe" (Join-Path $Game 'indeo5.cab') '-F:IR50_32.DLL' $Game | Out-Null
    $codec = Join-Path $Game 'IR50_32.DLL'
    if (-not (Test-Path -LiteralPath $codec) -or (Get-FileHash -LiteralPath $codec -Algorithm SHA256).Hash -ne $CodecSha) { throw 'Could not unpack the video codec.' }
    Remove-Item -LiteralPath (Join-Path $Game 'indeo5.cab')

    # Network play finds the other computer by itself, so no address is asked.
    $txt = Join-Path $Game 'Text.txt'; $enc = [Text.Encoding]::GetEncoding(28591)
    $s = [IO.File]::ReadAllText($txt, $enc)
    $s = $s -creplace '(?m)^(TCP/IP|IPX|Modem)(?=\r?$)', 'Home network' -creplace '(?m)^Enter name or IP address of other computer(?=\r?$)', ' '
    [IO.File]::WriteAllText($txt, $s, $enc)
    Set-Content -LiteralPath (Join-Path $Data 'ok') -Value $Setup -Encoding ASCII
    Write-Host '* Ready'
}

function Start-Game([string]$Arg) {
    Invoke-Setup
    if (Get-Process -Name 'Lego Chess' -ErrorAction SilentlyContinue) { throw 'LEGO Chess is already running.' }
    # The link holds a full path, so it is made again on every start.
    if (Test-IsLink $Link) { [IO.Directory]::Delete($Link) }
    New-Item -ItemType Junction -Path $Link -Target $Saves | Out-Null
    $mounted = $false; $floppy = $false; $old = $env:__COMPAT_LAYER
    try {
        # The game wants its CD: Windows shows the image as a CD drive.
        Mount-DiskImage -ImagePath $Iso -Access ReadOnly | Out-Null; $mounted = $true
        # It looks for the CD only on a PC that has a drive A:.
        if (-not (Test-Path 'A:\')) { & "$env:SystemRoot\System32\subst.exe" A: (Join-Path $Data 'floppy'); $floppy = ($LASTEXITCODE -eq 0) }
        # It switches network play off on anything newer than Windows 98.
        $env:__COMPAT_LAYER = 'WIN98'
        $p = @{ FilePath = $Exe; WorkingDirectory = $Game; PassThru = $true }
        if ($Arg) { $p.ArgumentList = $Arg }
        (Start-Process @p).WaitForExit()
    } finally {
        $env:__COMPAT_LAYER = $old
        if ($floppy) { & "$env:SystemRoot\System32\subst.exe" A: /D }
        if ($mounted) { Dismount-DiskImage -ImagePath $Iso | Out-Null }
    }
}

function Show-Check {
    $bad = Test-PC; $img = Find-Image
    Write-Host "Disc image: $(if ($img) { Split-Path -Leaf $img } else { 'none (only needed for setup)' })"
    Write-Host "Game: $(if (Test-Ready) { 'installed' } else { 'not installed yet' })"
    $n = @(Get-ChildItem -LiteralPath $Saves -Recurse -File -ErrorAction SilentlyContinue | Where-Object { $_.Extension -in '.lcs', '.lcp' }).Count
    Write-Host "Saves: $n files in saves\"
    if ($bad.Count) { $bad | ForEach-Object { Write-Host "  $_" }; return 1 }
    Write-Host 'All good.'; return 0
}
function Invoke-Reset {
    if (Get-Process -Name 'Lego Chess' -ErrorAction SilentlyContinue) { throw 'Close the game first.' }
    if (Test-Path -LiteralPath $Iso) { Dismount-DiskImage -ImagePath $Iso -ErrorAction SilentlyContinue | Out-Null }
    Remove-Data; Write-Host 'Removed the installed game. Your saves are still in saves\.'
}

# Updating works in a git clone, and only when nobody edited the scripts.
function Test-CanUpdate { (Get-Command git -ErrorAction SilentlyContinue) -and (Test-Path -LiteralPath (Join-Path $Here '.git')) }
function Invoke-Update {
    if (-not (Test-CanUpdate)) { throw 'This folder was not made with git clone. Download the newest version instead; your saves and disc folders can be copied over.' }
    & git -C $Here pull --ff-only | Out-Host
    if ($LASTEXITCODE) { throw 'Could not update. Nothing was changed.' }
    Write-Host 'Up to date. If the game needs setting up again, the next start does that and keeps your saves.'
}

function Get-Shortcut { Join-Path ([Environment]::GetFolderPath('Desktop')) 'LEGO Chess.lnk' }
function Add-Shortcut {
    $s = (New-Object -ComObject WScript.Shell).CreateShortcut((Get-Shortcut))
    $s.TargetPath = Join-Path $Here 'play.cmd'; $s.WorkingDirectory = $Here; $s.WindowStyle = 7
    if (Test-Path -LiteralPath $Exe) { $s.IconLocation = "$Exe,0" }
    $s.Save(); Write-Host 'Added LEGO Chess to your desktop.'
}
function Show-Menu {
    while ($true) {
        $m = @()
        if (Test-Ready) { $m += ,@('Play LEGO Chess', { Start-Game }) } else { $m += ,@('Set up LEGO Chess', { Invoke-Setup }) }
        if (Test-Path -LiteralPath (Get-Shortcut)) { $m += ,@('Remove the desktop shortcut', { Remove-Item -LiteralPath (Get-Shortcut) }) }
        else { $m += ,@('Add a desktop shortcut', { Add-Shortcut }) }
        if (Test-Ready) { $m += ,@('Video settings', { Start-Game '/video' }) }
        if (Test-CanUpdate) { $m += ,@('Update the scripts', { Invoke-Update }) }
        $m += ,@('Check for problems', { Show-Check | Out-Null })
        if (Test-Path -LiteralPath $Data) { $m += ,@('Reset (keeps your saves)', { if ((Read-Host 'Remove the installed game from this folder? Saves stay. [y/N]') -match '^[yY]') { Invoke-Reset } }) }
        Write-Host "`n  LEGO Chess`n  ----------"
        for ($i = 0; $i -lt $m.Count; $i++) { Write-Host "  $($i + 1)) $($m[$i][0])" }
        Write-Host "  q) Quit`n"
        $a = Read-Host '  Choose'
        if ($a -match '^[qQ]') { return }
        if ($a -match '^[1-9]$' -and [int]$a -le $m.Count) { try { & $m[[int]$a - 1][1] } catch { Write-Host $_.Exception.Message -ForegroundColor Yellow } }
    }
}

try {
    switch ($Do.TrimStart('-').ToLower()) {
        'play'  { Start-Game }
        'setup' { Invoke-Setup }
        'video' { Start-Game '/video' }
        'check' { exit (Show-Check) }
        'update' { Invoke-Update }
        'reset' { Invoke-Reset }
        'menu'  { Show-Menu }
        default { Write-Host "play.cmd [--setup | --video | --check | --update | --reset]`ninstall.cmd   the menu"; exit 2 }
    }
} catch {
    Write-Host $_.Exception.Message -ForegroundColor Yellow
    if ($Do -eq 'play' -and [Environment]::UserInteractive -and -not $env:LEGOCHESS_NOPAUSE) { Read-Host 'Press Enter to close' | Out-Null }
    exit 1
}
