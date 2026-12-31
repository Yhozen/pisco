# SPDX-License-Identifier: GPL-2.0-or-later
# packaging/install.ps1 [version]: pisco for Windows, from this repository's GitHub releases, into ~\.pisco
# (docs/images.md#installing-pisco), as packaging/install.sh does for Linux and macOS. The archive
# (pisco-windows-x86_64.tar.gz: a kit that plays apps and builds none) is checked against the release's SHA256SUMS and
# unpacked into $PISCO_HOME\kit\<version>. $PISCO_HOME\bin\pisco.cmd is made to start its pisco, and PISCO Play is put in
# the Start menu. Nothing is run from the archive before it is checked. It needs no administrator.
#   irm https://github.com/Yhozen/pisco/releases/latest/download/install.ps1 | iex
#   powershell -ExecutionPolicy Bypass -File install.ps1 0.6.0
# Environment: PISCO_HOME (default ~\.pisco), PISCO_RELEASES (as install.sh), PISCO_START_MENU (the folder of the
# shortcut; default the person's Start menu)
# (ASCII only: Windows PowerShell 5.1 reads a file without a mark as the system's code page. And no `exit`: with iex it
# would close the person's window)
param([string]$Version = '', [string]$Upgrade = '')
& {
    param([string]$Version, [string]$Current)
    $ErrorActionPreference = 'Stop'
    $cpu = if ($env:PROCESSOR_ARCHITEW6432) { $env:PROCESSOR_ARCHITEW6432 } else { $env:PROCESSOR_ARCHITECTURE }
    if ($cpu -ne 'AMD64') { throw "install.ps1: ${cpu}: pisco for Windows is built for x86-64" }
    $pisco = if ($env:PISCO_HOME) { [IO.Path]::GetFullPath($env:PISCO_HOME) } else { Join-Path $env:USERPROFILE '.pisco' }
    $releases = if ($env:PISCO_RELEASES) { $env:PISCO_RELEASES } else { 'https://github.com/Yhozen/pisco/releases' }
    $from = if ($Version) { "$releases/download/v$($Version -replace '^v', '')" } else { "$releases/latest/download" }
    $name = 'pisco-windows-x86_64.tar.gz'
    # (Windows' own, not another curl or tar of the PATH)
    $curl = Join-Path $env:SystemRoot 'System32\curl.exe'; $tar = Join-Path $env:SystemRoot 'System32\tar.exe'
    foreach ($t in $curl, $tar) { if (-not (Test-Path -LiteralPath $t)) { throw "install.ps1: no ${t}: Windows 10 1803 or later has it" } }
    # A folder just unpacked may be held for a moment by a virus scanner
    function Move-Folder($a, $b) {
        for ($i = 0; ; $i++) { try { [IO.Directory]::Move($a, $b); return } catch { if ($i -ge 20) { throw }; Start-Sleep -Milliseconds 250 } }
    }

    $tmp = Join-Path $pisco ('.install.' + [IO.Path]::GetRandomFileName())
    [void](New-Item -ItemType Directory -Force -Path $tmp)
    try {
        & $curl -fsSL --proto '=https,http,file' -o "$tmp\SHA256SUMS" "$from/SHA256SUMS"
        if ($LASTEXITCODE) { throw "install.ps1: no SHA256SUMS at $from" }
        $want = ''
        foreach ($l in [IO.File]::ReadAllLines("$tmp\SHA256SUMS")) { if ($l -match '^([0-9a-f]{64}) [ *](.+)$' -and $Matches[2] -eq $name) { $want = $Matches[1] } }
        if (-not $want) { throw "install.ps1: SHA256SUMS has no line for ${name}: that release is not for Windows" }
        $kept = "$pisco\kit\$Current\.archive-sha256"
        if ($Current -and (Test-Path -LiteralPath $kept) -and [IO.File]::ReadAllText($kept).Trim() -eq $want) { Write-Host "pisco $Current is up to date"; return }
        Write-Host "pisco: fetching $from/$name"
        & $curl -fSL --proto '=https,http,file' --progress-bar -o "$tmp\$name" "$from/$name"
        if ($LASTEXITCODE) { throw "install.ps1: no $name at $from" }
        $got = (Get-FileHash -LiteralPath "$tmp\$name" -Algorithm SHA256).Hash.ToLowerInvariant()
        if ($got -ne $want) { throw "install.ps1: $name has sha256 $got, SHA256SUMS says ${want}: not installed" }
        [void](New-Item -ItemType Directory -Path "$tmp\kit")
        & $tar -xzf "$tmp\$name" -C "$tmp\kit"
        if ($LASTEXITCODE) { throw "install.ps1: $name could not be unpacked" }
        foreach ($f in 'kit.json', 'bin\pisco.exe', 'bin\pisco-play.exe', 'bases', 'rt', 'web', 'launcher\index.html') {
            if (-not (Test-Path -LiteralPath "$tmp\kit\$f")) { throw "install.ps1: $name is not a complete kit (no $f)" }
        }
        # The version becomes a folder's name
        $new = [string]([IO.File]::ReadAllText("$tmp\kit\kit.json") | ConvertFrom-Json).pisco
        if ($new -notmatch '^[0-9]+\.[0-9]+\.[0-9]+$') { throw 'install.ps1: invalid pisco version in kit.json' }
        $cmd = "$pisco\bin\pisco.cmd"
        if ($Current) {
            # A mirror can be behind the installed release
            if ([version]$new -le [version]$Current) { Write-Host "pisco $Current is up to date (latest stable release: $new)"; return }
            # Another install may have ended while the archive was downloading
            if (-not [IO.File]::ReadAllText($cmd).Contains("\kit\$Current\bin\pisco.exe")) { throw 'install.ps1: the active pisco changed during upgrade' }
        }
        [IO.File]::WriteAllText("$tmp\kit\.archive-sha256", "$got`n")
        foreach ($d in 'kit', 'bin') { [void](New-Item -ItemType Directory -Force -Path "$pisco\$d") }
        $kit = "$pisco\kit\$new"
        # The same version again: its folder is moved away whole, or not at all when a program of it runs
        if (Test-Path -LiteralPath $kit) {
            try { Move-Folder $kit "$tmp\old" } catch { throw "install.ps1: $kit is in use: close PISCO Play and its games (or sign out), then try again" }
        }
        Move-Folder "$tmp\kit" $kit
        [IO.File]::WriteAllText("$tmp\pisco.cmd", "@`"%~dp0..\kit\$new\bin\pisco.exe`" %*`r`n")
        Move-Item -Force -LiteralPath "$tmp\pisco.cmd" -Destination $cmd
        # The Start menu's shortcut, to this version
        $menu = if ($env:PISCO_START_MENU) { [IO.Path]::GetFullPath($env:PISCO_START_MENU) } else { [Environment]::GetFolderPath('Programs') }
        try {
            [void](New-Item -ItemType Directory -Force -Path $menu)
            $s = (New-Object -ComObject WScript.Shell).CreateShortcut("$menu\PISCO Play.lnk")
            $s.TargetPath = "$kit\bin\pisco-play.exe"; $s.WorkingDirectory = $pisco; $s.IconLocation = "$kit\bin\pisco-play.ico,0"; $s.Description = 'The games PISCO has on this computer'
            $s.Save()
        } catch { Write-Host "note: no shortcut in the Start menu ($($_.Exception.Message)): run $kit\bin\pisco-play.exe" }
        if ($Current) { Write-Host "pisco: upgraded from $Current to $new. A PISCO Play that is open is still $Current until it is opened again"; return }
        Write-Host "pisco ${new}: installed in $kit. PISCO Play is in the Start menu"
        if (($env:PATH -split ';') -notcontains "$pisco\bin") { Write-Host "for the command pisco in a terminal: `$env:PATH = `"$pisco\bin;`$env:PATH`"" }
        if (-not (Get-Command node -ErrorAction SilentlyContinue)) { Write-Host 'note: no node on this machine: a game with a window of its own needs Node 24, those played in the browser do not' }
    } finally { Remove-Item -Recurse -Force -LiteralPath $tmp -ErrorAction SilentlyContinue }
} $Version $Upgrade
