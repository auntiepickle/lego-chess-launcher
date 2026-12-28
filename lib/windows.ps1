# LEGO Chess on Windows 10 and 11. Works in Windows PowerShell 5.1, needs no
# administrator rights, and writes only inside this folder, plus the game's
# screen settings in HKCU\Software\LEGO Chess (reset removes them) and a desktop
# shortcut, if you ask for one. Started by play.cmd and install.cmd.
param([string]$Do = 'play')
$ErrorActionPreference = 'Stop'
$Here  = Split-Path -Parent $PSScriptRoot
$Data  = Join-Path $Here 'data\win'
$Game  = Join-Path $Data 'game'
$Iso   = Join-Path $Data 'disc.iso'
$Saves = Join-Path $Here 'saves'
$Exe   = Join-Path $Game 'Lego Chess.exe'
$Link  = Join-Path $Game 'profiles'
$Setup = '2'     # raise when the game folder must be rebuilt
$Choice = Join-Path $Here 'data\graphics.txt'     # hd, original or window; Linux reads the same file
$Hd     = Join-Path $Here 'data\hd'               # sharper pictures and films; reset keeps them
$HdExe  = Join-Path $Here 'bin\hdmake.exe'
$Up     = Join-Path $Hd 'upscaler-windows'
$UpUrl  = 'https://github.com/xinntao/Real-ESRGAN/releases/download/v0.2.5.0/realesrgan-ncnn-vulkan-20220424-windows.zip'
$UpSha  = 'ABC02804E17982A3BE33675E4D471E91EA374E65B70167ABC09E31ACB412802D'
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

# Our helpers go beside the game; checked at every start, so an update needs no new setup.
function Copy-Helpers {
    foreach ($f in 'dplayx.dll', 'KLIB_OpenGL_PlugIn.dll', 'hdmode.exe') {
        $from = Join-Path $Here "bin\$f"; $to = Join-Path $Game $f
        if (-not (Test-Path -LiteralPath $to) -or (Get-FileHash -LiteralPath $to).Hash -ne (Get-FileHash -LiteralPath $from).Hash) { Copy-Item -LiteralPath $from -Destination $to }
    }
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
    Copy-Helpers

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

function Test-GameRuns { [bool](Get-Process -Name 'Lego Chess' -ErrorAction SilentlyContinue) }
# The game and the maker of the sharper films both read the disc. Whoever stops last takes it out.
function Mount-Disc { if (-not (Get-DiskImage -ImagePath $Iso).Attached) { Mount-DiskImage -ImagePath $Iso -Access ReadOnly | Out-Null } }
function Dismount-Disc { if (-not (Test-GameRuns) -and -not (Test-HdRuns)) { Dismount-DiskImage -ImagePath $Iso -ErrorAction SilentlyContinue | Out-Null } }

function Get-Graphics { $c = Get-Content -LiteralPath $Choice -TotalCount 1 -ErrorAction SilentlyContinue; if ($c -in 'original', 'window') { $c } else { 'hd' } }
# Remembers the graphics choice and drops one made in the game's video settings.
function Start-With([string]$What) {
    Invoke-Setup
    Set-Content -LiteralPath $Choice -Value $What -Encoding ASCII
    & (Join-Path $Game 'hdmode.exe') off | Out-Null
    Start-Game
}

function Start-Game([string]$Arg) {
    Invoke-Setup
    if (Test-GameRuns) { throw 'LEGO Chess is already running.' }
    Copy-Helpers
    # The link holds a full path, so it is made again on every start.
    if (Test-IsLink $Link) { [IO.Directory]::Delete($Link) }
    New-Item -ItemType Junction -Path $Link -Target $Saves | Out-Null
    $floppy = $false; $old = $env:__COMPAT_LAYER, $env:LEGOCHESS_HD, $env:LEGOCHESS_HD_WINDOW, $env:LEGOCHESS_HD_DIR
    try {
        # The game wants its CD: Windows shows the image as a CD drive.
        Mount-Disc
        # It looks for the CD only on a PC that has a drive A:.
        if (-not (Test-Path 'A:\')) { & "$env:SystemRoot\System32\subst.exe" A: (Join-Path $Data 'floppy'); $floppy = ($LASTEXITCODE -eq 0) }
        # It switches network play off on anything newer than Windows 98.
        # HighDpiAware: Windows must not enlarge the picture on top of the game's own full size.
        $env:__COMPAT_LAYER = 'WIN98 HighDpiAware'
        $env:LEGOCHESS_HD_DIR = $Hd
        switch (Get-Graphics) {
            'original' { $env:LEGOCHESS_HD = '0' }
            'window'   { if (-not $env:LEGOCHESS_HD_WINDOW) { $env:LEGOCHESS_HD_WINDOW = '1280x720' } }
        }
        # Picks the screen mode for this start; the game runs without it too.
        $p = Start-Process -FilePath (Join-Path $Game 'hdmode.exe') -WorkingDirectory $Game -WindowStyle Hidden -PassThru
        if (-not $p.WaitForExit(20000)) { $p.Kill() }
        $p = @{ FilePath = $Exe; WorkingDirectory = $Game; PassThru = $true }
        if ($Arg) { $p.ArgumentList = $Arg }
        (Start-Process @p).WaitForExit()
    } finally {
        $env:__COMPAT_LAYER, $env:LEGOCHESS_HD, $env:LEGOCHESS_HD_WINDOW, $env:LEGOCHESS_HD_DIR = $old
        if ($floppy) { & "$env:SystemRoot\System32\subst.exe" A: /D }
        Dismount-Disc
    }
}

# --- sharper pictures and films (optional): made on this PC, from the player's own disc ---
function Test-HdPossible { & $HdExe check | Out-Null; $LASTEXITCODE -eq 0 }
function Get-HdState([string]$What) { (& $HdExe status $Hd | Where-Object { $_ -like "$What *" }) -replace '^\w+ ' }     # done, part, no
function Test-HdRuns { (& $HdExe status $Hd) -contains 'running' }
function Get-Upscaler {
    if (Test-Path -LiteralPath (Join-Path $Up '.ok')) { return }
    New-Item -ItemType Directory -Force $Hd | Out-Null; $zip = Join-Path $Hd 'upscaler.zip'
    Write-Host '* Downloading the picture enlarger Real-ESRGAN (45 MB, once)'
    [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12; $ProgressPreference = 'SilentlyContinue'
    Invoke-WebRequest -UseBasicParsing -Uri $UpUrl -OutFile $zip
    if ((Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash -ne $UpSha) { Remove-Item -LiteralPath $zip; throw 'The download is damaged. Please try again.' }
    if (Test-Path -LiteralPath $Up) { Remove-Item -LiteralPath $Up -Recurse -Force }
    & $HdExe unzip $zip $Up | Out-Null; if ($LASTEXITCODE) { throw 'Could not unpack the enlarger.' }
    Set-Content -LiteralPath (Join-Path $Up '.ok') -Value 'ok' -Encoding ASCII; Remove-Item -LiteralPath $zip
}
function Invoke-Sharper([string]$What) {     # pictures, films; the game can be played meanwhile
    if (-not (Test-HdPossible)) { throw 'This PC cannot make sharper pictures: it has no suitable graphics card.' }
    Invoke-Setup; Get-Upscaler
    try {
        Mount-Disc; $cd = "$((Get-DiskImage -ImagePath $Iso | Get-Volume).DriveLetter):"
        if ($What -eq 'pictures') { & $HdExe pictures $Game $Up $Hd --disc $cd | Out-Host }
        else { & $HdExe films $cd $Up $Hd (Join-Path $Here 'bin\filmdec.exe') '{}' (Join-Path $Game 'IR50_32.DLL') | Out-Host }
        if ($LASTEXITCODE -notin 0, 6) { throw "Making the sharper $What did not finish." }
    } finally { Dismount-Disc }
}

function Show-Check {
    $bad = Test-PC; $img = Find-Image
    Write-Host "Disc image: $(if ($img) { Split-Path -Leaf $img } else { 'none (only needed for setup)' })"
    Write-Host "Game: $(if (Test-Ready) { 'installed' } else { 'not installed yet' })"
    $n = @(Get-ChildItem -LiteralPath $Saves -Recurse -File -ErrorAction SilentlyContinue | Where-Object { $_.Extension -in '.lcs', '.lcp' }).Count
    Write-Host "Saves: $n files in saves\"
    Write-Host "Graphics: $(Get-Graphics); sharper pictures: $(Get-HdState pictures), films: $(Get-HdState films)"
    if ($bad.Count) { $bad | ForEach-Object { Write-Host "  $_" }; return 1 }
    Write-Host 'All good.'; return 0
}
function Invoke-Reset {
    if (Test-GameRuns) { throw 'Close the game first.' }
    if (Test-HdRuns) { & $HdExe stop $Hd | Out-Null }
    if (Test-Path -LiteralPath $Iso) { Dismount-DiskImage -ImagePath $Iso -ErrorAction SilentlyContinue | Out-Null }
    # The game, hdmode.exe and the renderer keep their screen settings in the registry.
    $mode = Join-Path $Here 'bin\hdmode.exe'; & $mode off | Out-Null
    $key = Get-Item -LiteralPath 'HKCU:\Software\LEGO Chess' -ErrorAction SilentlyContinue
    if ($key -and -not $key.ValueCount -and -not $key.SubKeyCount) { Remove-Item -LiteralPath 'HKCU:\Software\LEGO Chess' }
    Remove-Data; Write-Host 'Removed the installed game. Your saves are still in saves\.'
    if (Test-Path -LiteralPath $Hd) { Write-Host 'The sharper pictures are still in data\hd\.' }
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
function Get-MainMenu {
    if (Test-Ready) { ,@('Play LEGO Chess', { Start-Game }) } else { ,@('Set up LEGO Chess', { Invoke-Setup }) }
    if (Test-Path -LiteralPath (Get-Shortcut)) { ,@('Remove the desktop shortcut', { Remove-Item -LiteralPath (Get-Shortcut) }) }
    else { ,@('Add a desktop shortcut', { Add-Shortcut }) }
    if (Test-Ready) { ,@('Graphics', { Show-Menu 'Graphics' 'b) Back' ${function:Get-GraphicsMenu} }) }
    if (Test-CanUpdate) { ,@('Update the scripts', { Invoke-Update }) }
    ,@('Check for problems', { Show-Check | Out-Null })
    if (Test-Path -LiteralPath $Data) { ,@('Reset (keeps your saves)', { if ((Read-Host 'Remove the installed game from this folder? Saves stay. [y/N]') -match '^[yY]') { Invoke-Reset } }) }
}
function Get-GraphicsMenu {
    $now = @{ (Get-Graphics) = ' (now)' }
    ,@("Play full screen and sharp$($now['hd'])", { Start-With 'hd' })
    ,@("Play sharp in a window$($now['window'])", { Start-With 'window' })
    ,@("Play with the original 1998 graphics$($now['original'])", { Start-With 'original' })
    ,@("The game's own video settings", { Start-Game '/video' })
    if (Test-HdRuns) { ,@('Stop making sharper pictures (goes on later)', { & $HdExe stop $Hd | Out-Host }) }
    elseif (Test-HdPossible) {
        switch (Get-HdState pictures) {
            'done'  { ,@('Remove the sharper pictures', { & $HdExe remove $Hd pictures | Out-Host }) }
            'part'  { ,@('Go on making sharper pictures', { Invoke-Sharper pictures }); ,@('Remove the unfinished sharper pictures', { & $HdExe remove $Hd pictures | Out-Host }) }
            default { ,@('Make sharper pictures on this PC (up to half an hour)', { Invoke-Sharper pictures }) }
        }
        switch (Get-HdState films) {
            'done'  { ,@('Remove the sharper films', { & $HdExe remove $Hd films | Out-Host }) }
            'part'  { ,@('Go on making sharper films', { Invoke-Sharper films }); ,@('Remove the unfinished sharper films', { & $HdExe remove $Hd films | Out-Host }) }
            default { ,@('Make sharper films on this PC (takes much longer)', { Invoke-Sharper films }) }
        }
    }
}
function Show-Menu([string]$Title, [string]$Last, $List) {
    while ($true) {
        $m = @(& $List)
        Write-Host "`n  $Title`n  $('-' * $Title.Length)"
        for ($i = 0; $i -lt $m.Count; $i++) { Write-Host "  $($i + 1)) $($m[$i][0])" }
        Write-Host "  $Last`n"
        $a = Read-Host '  Choose'
        if ($a -match '^[qQbB]') { return }
        if ($a -match '^[1-9][0-9]?$' -and [int]$a -le $m.Count) { try { & $m[[int]$a - 1][1] } catch { Write-Host $_.Exception.Message -ForegroundColor Yellow } }
    }
}

try {
    switch ($Do.TrimStart('-').ToLower()) {
        'play'  { Start-Game }
        'setup' { Invoke-Setup }
        'video' { Start-Game '/video' }
        'hd'       { Start-With 'hd' }
        'original' { Start-With 'original' }
        'window'   { Start-With 'window' }
        'sharper'  { Invoke-Sharper pictures }
        'sharper-films' { Invoke-Sharper films }
        'check' { exit (Show-Check) }
        'update' { Invoke-Update }
        'reset' { Invoke-Reset }
        'menu'  { Show-Menu 'LEGO Chess' 'q) Quit' ${function:Get-MainMenu} }
        default { Write-Host "play.cmd [--setup | --hd | --original | --window | --sharper | --sharper-films | --video | --check | --update | --reset]`ninstall.cmd   the menu"; exit 2 }
    }
} catch {
    Write-Host $_.Exception.Message -ForegroundColor Yellow
    if ($Do -eq 'play' -and [Environment]::UserInteractive -and -not $env:LEGOCHESS_NOPAUSE) { Read-Host 'Press Enter to close' | Out-Null }
    exit 1
}
