# Builds the release folder and zip from built binaries:
#   tools\package-release.ps1 -Version 0.2.5 -NuiCef C:\nui-cef [-Out dist]
# Expects target\release\{vimp,vimp-server,vimp-bot}.exe, build\client\Release\vimp.dll with its
# loader (loader\xinput1_4.dll) and compat\ViceHook.dll, and libopus in third_party\opus.
# Writes <Out>\VI-MP-v<Version>-windows-x64\ and its .zip, and prints the
# SHA-256 of the zip and of every file in it (also saved as <Out>\SHA256SUMS.txt).
# The auto-updater (cli/src/update.rs) needs exactly this: one *-windows-x64.zip with vimp.exe inside one folder.
# The runtimes for JavaScript and C# (V8, Node.js, .NET: about 88 MB zipped) go into a zip of their own,
# <Out>\VI-MP-runtimes-v<Version>-x64.zip, so every update does not download them: only someone who turns JS or C#
# on takes it, once, and extracts it into the VI:MP folder (the updater adds and replaces files, it never removes
# them). Its name must not end with -windows-x64.zip: the updater takes the first asset that does.
# Chromium (CEF) for resource pages, from <NuiCef> (experiments/nui-cef installed with VIMP_NUI_CEF_GAME=ON), goes the
# same way: <Out>\VI-MP-chromium-<CEF version>-x64.zip, about 200 MB. VI:MP's own two DLLs stay in the main zip with
# nui-cef\chromium.txt, which names the Chromium zip with its SHA-256; the launcher downloads it once
# (cli/src/chromium.rs) and again only when that version changes.
# The server alone (vimp-server.exe, start.bat, an example server listening on 7788, the C# host, licences) goes into
# <Out>\VI-MP-server-v<Version>-win64.zip, for people who host without the launcher; tools/package-server.sh makes
# the Linux ones in the release workflow. It must not end with -windows-x64.zip either.
param(
  [Parameter(Mandatory)][string]$Version,
  [Parameter(Mandatory)][string]$NuiCef,
  [string]$Out = 'dist'
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
if (-not [IO.Path]::IsPathRooted($Out)) { $Out = Join-Path $root $Out }
$name = "VI-MP-v$Version-windows-x64"
$dir = Join-Path $Out $name
$zip = "$dir.zip"
$rtName = "VI-MP-runtimes-v$Version-x64"
$rt = Join-Path $Out $rtName
$rtZip = "$rt.zip"
foreach ($old in $dir, $rt) { if (Test-Path $old) { Remove-Item -Recurse -Force $old } }
foreach ($old in $zip, $rtZip) { if (Test-Path $old) { Remove-Item -Force $old } }
New-Item -ItemType Directory -Force $dir, "$dir\licenses", "$dir\loader", "$dir\server\resources" | Out-Null
New-Item -ItemType Directory -Force $rt, "$rt\licenses", "$rt\node" | Out-Null

function Copy-Need($from, $to) {
  if (-not (Test-Path $from)) { throw "missing: $from" }
  Copy-Item $from $to
}

# Programs
Copy-Need "$root\target\release\vimp.exe" $dir
Copy-Need "$root\target\release\vimp-server.exe" $dir
Copy-Need "$root\packaging\server.cfg.example" $dir
Copy-Need "$root\target\release\vimp-bot.exe" $dir
Copy-Need "$root\build\client\Release\vimp.dll" $dir
# The same file under the client's older name, for what still installs that one: VI:MP's macOS app and launchers up to
# 0.4.0-beta.1. This one's launcher does not use it. The two must stay the same file (hand_back_settings in cli/src/main.rs).
Copy-Need "$root\build\client\Release\vimp.dll" "$dir\vimp.asi"
# Not ViceHook: a small file of ours that loads vimp.asi. VI:MP's launchers up to 0.3.x (Windows and macOS) and
# others refuse a release without a ViceHook.dll; this one's launcher does not install it (client/host/compat_vicehook.cpp).
Copy-Need "$root\build\client\Release\compat\ViceHook.dll" $dir
# VI:MP's loader, in its own folder: an xinput1_4.dll beside vimp.exe would be loaded by anything started from
# there. vimp.exe copies it beside the program of a layer that loads no mods by itself (docs/RUNTIMES.md).
Copy-Need "$root\build\client\Release\loader\xinput1_4.dll" "$dir\loader"
foreach ($need in "$root\build\client\Release\v8\v8.dll", "$root\build\client\Release\cs\CitizenFX.Core.Client.dll", "$root\build\client\Release\cs\vimp-cs.exe",
                  "$root\target\release\cs\CitizenFX.Core.Server.dll", "$root\third_party\node\node.exe", "$root\third_party\dotnet\dotnet.exe") {
  if (-not (Test-Path $need)) { throw "missing: $need" }
}
# The C# API (client and server, about 2 MB) is built with this version, so it stays in the main zip.
Copy-Item "$root\build\client\Release\cs" "$dir\cs" -Recurse
Copy-Item "$root\target\release\cs\CitizenFX.Core.Server.*" "$dir\cs"
# The runtimes are pinned third-party builds: their own zip.
Copy-Item "$root\build\client\Release\v8" "$rt\v8" -Recurse
Copy-Item "$root\third_party\node\node.exe" "$rt\node"
Copy-Item "$root\third_party\dotnet" "$rt\dotnet" -Recurse

# Settings and docs (text files with Windows line endings, as people open them in Notepad)
function Write-Crlf($from, $to, [hashtable]$replace = @{}) {
  if (-not (Test-Path $from)) { throw "missing: $from" }
  $text = [IO.File]::ReadAllText($from) -replace "`r`n", "`n"
  foreach ($k in $replace.Keys) { $text = $text.Replace($k, $replace[$k]) }
  [IO.File]::WriteAllText($to, ($text -replace "`n", "`r`n"), (New-Object Text.UTF8Encoding $false))
}
Write-Crlf "$root\client\vimp.ini.example" "$dir\vimp.ini.example"
Write-Crlf "$root\packaging\README-RELEASE.txt" "$dir\README-RELEASE.txt" @{ '@VERSION@' = $Version }
Write-Crlf "$root\LICENSE" "$dir\LICENSE"
Write-Crlf "$root\THIRD_PARTY.md" "$dir\THIRD_PARTY.md"

# Licences of what is inside
Write-Crlf "$root\client\host\LICENSE-ViceHook" "$dir\licenses\LICENSE-ViceHook.txt"
Write-Crlf "$root\client\host\NOTICE.md" "$dir\licenses\NOTICE-ViceHook.md"
Write-Crlf "$root\third_party\opus\COPYING" "$dir\licenses\LICENSE-opus.txt"
Write-Crlf "$root\third_party\node\LICENSE" "$rt\licenses\LICENSE-Node.js.txt"
Write-Crlf "$root\third_party\dotnet\LICENSE.txt" "$rt\licenses\LICENSE-dotnet.txt"
Write-Crlf "$root\third_party\dotnet\ThirdPartyNotices.txt" "$rt\licenses\NOTICE-dotnet.txt"
Write-Crlf "$root\packaging\NOTICE-V8.txt" "$rt\licenses\NOTICE-V8.txt"
Write-Crlf "$root\packaging\README-RUNTIMES.txt" "$rt\README-RUNTIMES.txt" @{ '@VERSION@' = $Version }
foreach ($f in 'OFL-Barlow.txt', 'OFL-BarlowCondensed.txt', 'OFL-MrDafoe.txt') {
  Write-Crlf "$root\assets\fonts\$f" "$dir\licenses\$f"
}
# Licences of code copied into this program (THIRD_PARTY.md names them): every file of third_party\licenses
$copied = Get-ChildItem "$root\third_party\licenses" -File
if (-not $copied) { throw "no licence files in $root\third_party\licenses" }
foreach ($f in $copied) { Write-Crlf $f.FullName "$dir\licenses\$($f.Name)" }

# Example server: server.cfg, the default resources and the hello example
$cfg = [IO.File]::ReadAllText("$root\server-data\server.cfg") -replace "`r`n", "`n"
$cfg = $cfg -replace '(?m)^# Example: .*$', '# Example: vimp-server --cfg server\server.cfg --bind 0.0.0.0:7788'
[IO.File]::WriteAllText("$dir\server\server.cfg", ($cfg -replace "`n", "`r`n"), (New-Object Text.UTF8Encoding $false))
# The private server for testing the sync with bots (docs/SYNC-TESTING.md).
Write-Crlf "$root\packaging\sync-test.cfg" "$dir\server\sync-test.cfg"
# The resources an example server ships (packaging\server-resources.txt, shared with tools/package-server.sh).
$resources = @(Get-Content "$root\packaging\server-resources.txt" | ForEach-Object { $_.Trim() } | Where-Object { $_ -and -not $_.StartsWith('#') })
if (-not $resources) { throw "no resources in $root\packaging\server-resources.txt" }
foreach ($resource in $resources) {
  $from = "$root\server-data\resources\$resource"
  Get-ChildItem $from -Recurse -File | ForEach-Object {
    $rel = $_.FullName.Substring($from.Length + 1)
    $to = Join-Path "$dir\server\resources\$resource" $rel
    New-Item -ItemType Directory -Force (Split-Path $to) | Out-Null
    Write-Crlf $_.FullName $to
  }
}

# Fingerprints for the client files the launcher copies into a game (cli/src/client_digest.rs).
$digestLines = @('# VI:MP: SHA-256 of client files beside vimp.exe. Checked before Connect; do not edit.')
foreach ($rel in @('vimp.dll', 'vimp.asi', 'ViceHook.dll')) {
  $digestLines += "$((Get-FileHash (Join-Path $dir $rel) -Algorithm SHA256).Hash.ToLower())`t$rel"
}
$digestLines += "$((Get-FileHash (Join-Path $dir 'loader\xinput1_4.dll') -Algorithm SHA256).Hash.ToLower())`tloader/xinput1_4.dll"
[IO.File]::WriteAllLines((Join-Path $dir 'client.sha256'), $digestLines)

# Chromium: its own zip first, so the main one can say its SHA-256
$pin = [regex]::Match([IO.File]::ReadAllText("$root\experiments\nui-cef\cef-pinned.cmake"), 'cef_binary_(\d+\.\d+\.\d+)\+')
if (-not $pin.Success) { throw 'no CEF version in experiments\nui-cef\cef-pinned.cmake' }
$cefVersion = $pin.Groups[1].Value
$cefName = "VI-MP-chromium-$cefVersion-x64"
$cef = Join-Path $Out $cefName
$cefZip = "$cef.zip"
foreach ($old in $cef, $cefZip) { if (Test-Path $old) { Remove-Item -Recurse -Force $old } }
$ours = 'vimp_nui_game.dll', 'vimp_nui_backend.dll'
foreach ($need in $ours + 'vimp_nui_game.exe', 'libcef.dll', 'icudtl.dat', 'licenses\CEF-LICENSE.txt', 'licenses\Chromium-CREDITS.html') {
  if (-not (Test-Path "$NuiCef\$need")) { throw "missing: $NuiCef\$need" }
}
New-Item -ItemType Directory -Force $cef, "$dir\nui-cef" | Out-Null
Copy-Item $NuiCef "$cef\nui-cef" -Recurse
foreach ($f in $ours) { Move-Item "$cef\nui-cef\$f" "$dir\nui-cef" }
Remove-Item "$cef\nui-cef\vimp_nui_cef.*"  # the preview program, not the game's
Push-Location $cef
try { tar.exe -a -c -f $cefZip nui-cef; if ($LASTEXITCODE) { throw "tar failed (chromium)" } } finally { Pop-Location }
$cefSum = (Get-FileHash $cefZip -Algorithm SHA256).Hash.ToLower()
[IO.File]::WriteAllLines("$dir\nui-cef\chromium.txt", @("version=$cefVersion", "asset=$cefName.zip", "size=$((Get-Item $cefZip).Length)", "sha256=$cefSum"))

# Zip with the folder at its root (tar.exe makes standard zips with forward slashes)
Push-Location $Out
try { tar.exe -a -c -f "$name.zip" $name; if ($LASTEXITCODE) { throw "tar failed" } } finally { Pop-Location }
# The runtimes zip has its files at its root: it is extracted straight into the VI:MP folder.
Push-Location $rt
try { tar.exe -a -c -f $rtZip *; if ($LASTEXITCODE) { throw "tar failed (runtimes)" } } finally { Pop-Location }

# The server alone. Its server.cfg says the port (endpoint lines), so start.bat needs no --bind.
$srvName = "VI-MP-server-v$Version-win64"
$srv = Join-Path $Out $srvName
$srvZip = "$srv.zip"
foreach ($old in $srv, $srvZip) { if (Test-Path $old) { Remove-Item -Recurse -Force $old } }
New-Item -ItemType Directory -Force $srv, "$srv\cs" | Out-Null
Copy-Item "$dir\vimp-server.exe", "$dir\server.cfg.example", "$dir\LICENSE", "$dir\THIRD_PARTY.md" $srv
# Only the licences of code in the server (third_party\licenses); ViceHook's, opus' and the fonts' are the client's.
New-Item -ItemType Directory -Force "$srv\licenses" | Out-Null
foreach ($f in $copied) { Write-Crlf $f.FullName "$srv\licenses\$($f.Name)" }
Copy-Item "$root\target\release\cs\CitizenFX.Core.Server.*" "$srv\cs"
Copy-Item "$dir\server" "$srv\server" -Recurse
$srvCfg = [IO.File]::ReadAllText("$srv\server\server.cfg") -replace "`r`n", "`n"
$srvCfg = $srvCfg -replace '(?m)^# Example: .*$', ("# Started by start.bat: vimp-server --cfg server\server.cfg`n" +
  "# The port players join on, UDP and TCP: open it. Change both lines for another one.`n" +
  "endpoint_add_udp `"0.0.0.0:7788`"`nendpoint_add_tcp `"0.0.0.0:7788`"")
if ($srvCfg -notmatch '(?m)^endpoint_add_udp') { throw "server-data\server.cfg has no '# Example:' line" }
[IO.File]::WriteAllText("$srv\server\server.cfg", ($srvCfg -replace "`n", "`r`n"), (New-Object Text.UTF8Encoding $false))
Write-Crlf "$root\packaging\start-server.cmd" "$srv\start.bat"
Write-Crlf "$root\packaging\README-SERVER.txt" "$srv\README-SERVER.txt" @{ '@VERSION@' = $Version; '@PLATFORM@' = 'Windows x64' }
Push-Location $Out
try { tar.exe -a -c -f "$srvName.zip" $srvName; if ($LASTEXITCODE) { throw "tar failed (server)" } } finally { Pop-Location }

# Checksums
$lines = @()
$lines += "$((Get-FileHash $zip -Algorithm SHA256).Hash.ToLower())  $name.zip"
$lines += ''
$lines += "Files in the zip ($name/):"
$lines += ''
Get-ChildItem $dir -Recurse -File | Sort-Object { $_.FullName.Substring($dir.Length + 1).Replace('\', '/') } -Culture ([Globalization.CultureInfo]::InvariantCulture) | ForEach-Object {
  $rel = $_.FullName.Substring($dir.Length + 1).Replace('\', '/')
  $lines += "$((Get-FileHash $_.FullName -Algorithm SHA256).Hash.ToLower())  $rel"
}
$lines += ''
$lines += "$((Get-FileHash $rtZip -Algorithm SHA256).Hash.ToLower())  $rtName.zip"
$lines += ''
$lines += "Files in the runtimes zip (extracted into the VI:MP folder):"
$lines += ''
Get-ChildItem $rt -Recurse -File | Sort-Object { $_.FullName.Substring($rt.Length + 1).Replace('\', '/') } -Culture ([Globalization.CultureInfo]::InvariantCulture) | ForEach-Object {
  $rel = $_.FullName.Substring($rt.Length + 1).Replace('\', '/')
  $lines += "$((Get-FileHash $_.FullName -Algorithm SHA256).Hash.ToLower())  $rel"
}
$lines += ''
$lines += "$cefSum  $cefName.zip"
$lines += ''
$lines += "$((Get-FileHash $srvZip -Algorithm SHA256).Hash.ToLower())  $srvName.zip"
$sums = Join-Path $Out 'SHA256SUMS.txt'
[IO.File]::WriteAllLines($sums, $lines)
$lines | ForEach-Object { Write-Host $_ }
Write-Host "Release zip: $zip"
Write-Host "Runtimes zip: $rtZip"
Write-Host "Chromium zip: $cefZip"
Write-Host "Server zip: $srvZip"
