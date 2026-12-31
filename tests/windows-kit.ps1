# SPDX-License-Identifier: GPL-2.0-or-later
# tests/windows-kit.ps1 <folder with pisco-windows-x86_64.tar.gz> [-Pull]: the kit for Windows on Windows itself, as a person
# gets it (release.yml's job try-windows; by hand after a change to packaging/install.ps1). packaging/install.ps1 from a
# folder that stands in for GitHub, into a PISCO_HOME of its own whose name has a space, with only Windows' own programs
# on the PATH (no git, no Node):
#   the kit installed, started by bin\pisco.cmd, the shortcut; an archive with another sha256 refused; pisco upgrade with the
#   same release, an older and a newer one; an app that has to be built refused before anything is fetched; pisco serve
#   says it builds none and has PISCO Play's pages; another version's server is told of (exit code 3), and ended with
#   --replace (with a Node on the machine); pisco-play.exe starts the server.
#   -Pull: hello32 pulled from ghcr.io too (this version's image: only once its release is published)
param([Parameter(Mandatory)][string]$Dist, [switch]$Pull)
$ErrorActionPreference = 'Stop'
$repo = Split-Path $PSScriptRoot; $archive = 'pisco-windows-x86_64.tar.gz'; $script:bad = 0
$dist = (Resolve-Path -LiteralPath $Dist).ProviderPath
$t = Join-Path ([IO.Path]::GetTempPath()) ('pisco kit ' + [IO.Path]::GetRandomFileName()); [void](New-Item -ItemType Directory $t)
$node = (Get-Command node -ErrorAction SilentlyContinue).Source
$shell = "$env:SystemRoot\System32\WindowsPowerShell\v1.0\powershell.exe"
function Check($what, $ok, $said = '') { if ($ok) { Write-Host "ok    $what" } else { $script:bad++; Write-Host "FAIL  ${what}: $said" } }
# A program's output, both streams, and its exit code in $script:code
function Run($exe, [string[]]$words) {
    $ErrorActionPreference = 'Continue'
    $out = (& $exe @words 2>&1 | ForEach-Object { "$_" }) -join "`n"; $script:code = $LASTEXITCODE; $out
}
function Install([string[]]$words) { Run $shell (@('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "$t\install.ps1") + $words) }
function Sums($dir) { [IO.File]::WriteAllText("$dir\SHA256SUMS", (Get-FileHash -LiteralPath "$dir\$archive").Hash.ToLower() + "  $archive`n") }
function Answer($port, $path) { try { (Invoke-WebRequest -UseBasicParsing -TimeoutSec 3 "http://127.0.0.1:$port$path").Content } catch { $null } }
function Wait-For($port) { for ($i = 0; $i -lt 60; $i++) { $a = Answer $port '/v1/version'; if ($a) { return $a }; Start-Sleep -Milliseconds 100 } }
$started = @()
try {
    $latest = "$t\rel\latest\download"; [void](New-Item -ItemType Directory $latest)
    Copy-Item -LiteralPath "$dist\$archive" $latest; Sums $latest
    Copy-Item -LiteralPath "$repo\packaging\install.ps1" $t
    $env:PISCO_HOME = "$t\home"; $env:PISCO_START_MENU = "$t\menu"; $env:PISCO_RELEASES = 'file:///' + ("$t\rel" -replace '\\', '/' -replace ' ', '%20')
    $env:PATH = "$env:SystemRoot\System32;$env:SystemRoot"
    foreach ($n in 'SW_ROOT', 'PISCO_LAUNCHER', 'PISCO_CATALOGUE') { Remove-Item "env:$n" -ErrorAction SilentlyContinue }

    $said = Install; Check 'install.ps1' ($code -eq 0) $said
    $v = ([IO.File]::ReadAllText((Get-Item "$t\home\kit\*\kit.json").FullName) | ConvertFrom-Json).pisco
    $cmd = "$t\home\bin\pisco.cmd"; $exe = "$t\home\kit\$v\bin\pisco.exe"
    $said = Run $cmd @('--version'); Check "bin\pisco.cmd is pisco $v in its kit" ($code -eq 0 -and $said -match "pisco $([regex]::Escape($v))" -and $said -match '\(a kit\)') $said
    [void](Run $cmd @('no-such-command')); Check 'bin\pisco.cmd gives its exit code' ($code -eq 2) $code
    $link = (New-Object -ComObject WScript.Shell).CreateShortcut("$t\menu\PISCO Play.lnk").TargetPath
    Check 'the shortcut starts pisco-play.exe' ((Test-Path -LiteralPath $link) -and $link.EndsWith("\kit\$v\bin\pisco-play.exe")) $link
    Check 'nothing is left of the install' (-not (Get-ChildItem -Force "$t\home" -Filter '.install.*')) 'a .install folder'
    # as the guide has it: the script's text given to iex, which must not end the caller
    $said = Run $shell @('-NoProfile', '-Command', "Get-Content -Raw -LiteralPath '$t\install.ps1' | iex; 'still here'"); Check 'install.ps1 through iex, over the same version' ($said -match "installed in" -and $said -match 'still here') $said

    [void](New-Item -ItemType Directory "$t\home\apps", "$t\home\saves"); 'kept' > "$t\home\apps\note"; 'kept' > "$t\home\saves\note"
    $said = Run $cmd @('upgrade'); Check 'upgrade: the same release' ($code -eq 0 -and $said -match 'up to date') $said
    [IO.File]::WriteAllText("$latest\SHA256SUMS", ('0' * 64) + "  $archive`n")
    $said = Run $cmd @('upgrade'); Check 'upgrade: another sha256 is refused' ($code -ne 0 -and ($said -replace '\s+', ' ') -match 'not installed') $said
    # stand-ins for two other releases
    $next = "$(($v -split '\.')[0..1] -join '.').$([int]($v -split '\.')[2] + 10)"
    foreach ($f in 'bin\pisco.exe', 'bin\pisco-play.exe', 'launcher\index.html', 'bases\x', 'rt\x', 'web\x') { [void](New-Item -Force -ItemType File "$t\other\$f") }
    foreach ($o in '0.0.0', $next) {
        [IO.File]::WriteAllText("$t\other\kit.json", "{ `"schema`": 1, `"pisco`": `"$o`" }")
        & "$env:SystemRoot\System32\tar.exe" -czf "$latest\$archive" -C "$t\other" .; Sums $latest
        $said = Run $cmd @('upgrade'); $now = [IO.File]::ReadAllText($cmd)
        if ($o -eq '0.0.0') { Check 'upgrade: an older release is not taken' ($code -eq 0 -and $now.Contains("\kit\$v\") -and -not (Test-Path "$t\home\kit\$o")) $said }
        else { Check 'upgrade: a newer one is, and the old kit stays' ($code -eq 0 -and $now.Contains("\kit\$o\") -and (Test-Path -LiteralPath $exe)) $said }
    }
    Check 'upgrade: apps and saves stay' ((Get-Content "$t\home\apps\note", "$t\home\saves\note") -join ' ' -eq 'kept kept')
    $said = Run $exe @('upgrade'); Check 'upgrade: a kit that is not the active one is refused' ($code -ne 0 -and $said -match 'install\.ps1') $said
    Remove-Item -Recurse "$t\home\apps"

    [IO.File]::WriteAllText("$t\catalogue.json", '{ "schema": 1, "apps": [{ "name": "mine", "needs": "yours" }] }'); $env:PISCO_CATALOGUE = "$t\catalogue.json"
    foreach ($a in 'mine', '@someone/theirs') { $said = Run $exe @('install', $a, '--yes'); Check "install ${a}: it has to be built, and is refused" ($code -ne 0 -and $said -match 'only plays apps' -and -not (Test-Path "$t\home\inputs")) $said }
    $said = Run $exe @('install', 'nothing'); Check 'install: a name nobody has' ($code -ne 0 -and $said -match 'no app of that name') $said
    Remove-Item env:PISCO_CATALOGUE
    if ($Pull) { $said = Run $exe @('install', 'hello32'); Check 'install hello32: pulled, with no git' ($code -eq 0 -and (Test-Path "$t\home\apps\hello32")) $said }

    $port = Get-Random -Minimum 20000 -Maximum 32000; $env:PISCO_PORT = "$port"
    if ($node) {
        # another version's server: what it answers, and serve.json as it would have written it
        [IO.File]::WriteAllText("$t\old.cjs", "require('http').createServer((q, r) => r.end(JSON.stringify({ pisco: '0.0.1' }))).listen($port, '127.0.0.1')")
        $old = Start-Process -PassThru -WindowStyle Hidden $node "`"$t\old.cjs`""; $started += $old; [void](Wait-For $port)
        [IO.File]::WriteAllText("$t\home\serve.json", "{ `"port`": $port, `"pid`": $($old.Id), `"pisco`": `"0.0.1`", `"token`": `"x`" }")
        $said = Run $exe @('launcher', '--no-browser'); Check 'launcher: another version is serving' ($code -eq 3 -and -not $old.HasExited) "$code $said"
        $new = Start-Process -PassThru -WindowStyle Hidden $exe 'launcher --no-browser --replace'; $started += $new
        [void]$old.WaitForExit(8000); Start-Sleep -Milliseconds 300
        $a = Wait-For $port; Check 'launcher --replace: that one is ended, this one serves' ($old.HasExited -and $a -match "`"pisco`":`"$([regex]::Escape($v))`"") $a
        Stop-Process -Id $new.Id; $new.WaitForExit()
    } else { Write-Host 'skip  another version serving: no Node on this machine' }
    $play = Start-Process -PassThru "$t\home\kit\$v\bin\pisco-play.exe" '--no-browser'; $started += $play
    $a = Wait-For $port; Check 'pisco-play.exe starts the server, which builds nothing' ($a -match '"builds":false') $a
    Check "PISCO Play's pages" ((Answer $port '/launcher/') -match '<script') 'no page'
    # (the one that waits first: it would say in a message that its server was stopped)
    $served = (Get-Content -Raw "$t\home\serve.json" | ConvertFrom-Json).pid; Stop-Process -Id $play.Id; Stop-Process -Id $served; Start-Sleep -Milliseconds 300
} finally {
    foreach ($p in $started) { if (-not $p.HasExited) { Stop-Process -Id $p.Id -ErrorAction SilentlyContinue } }
    Remove-Item -Recurse -Force -LiteralPath $t -ErrorAction SilentlyContinue
}
if ($bad) { Write-Host "$bad failed"; exit 1 }
Write-Host 'the kit for Windows: all as expected'
exit 0   # (else a caller sees the exit code of the last program that was meant to fail)
