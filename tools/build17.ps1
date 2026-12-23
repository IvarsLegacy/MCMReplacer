# Builds the Skyrim 1.7 beta of MCM Replacer: the same sources against alandtse's CommonLibSSE-NG (22.x, knows 1.7.104
# and the format-5 Address Library), in its own build copy so the normal SE/AE build stays untouched, then packs
# dist\<name>-<version>-Skyrim-1.7-beta.zip (the normal archive with the 1.7 DLL and a note). Run tools\package.ps1 first.
#   COMMONLIB17_PATH   CommonLibSSE-NG checkout (default C:/SkyrimMods/lib/commonlibsse-ng-alandtse)
$ErrorActionPreference = 'Stop'
$proj = Split-Path $PSScriptRoot -Parent
$lib = if ($env:COMMONLIB17_PATH) { $env:COMMONLIB17_PATH } else { 'C:/SkyrimMods/lib/commonlibsse-ng-alandtse' }
if (-not (Test-Path "$lib\xmake.lua")) { throw "CommonLibSSE-NG for 1.7 not found: $lib" }
$work = "$proj\build17"
New-Item -ItemType Directory -Force $work | Out-Null
if (Test-Path "$work\src") { Remove-Item -Recurse -Force "$work\src" }
Copy-Item -Recurse "$proj\src" "$work\src"
# the SKSE Menu Framework Edition too (SKSE Menu Framework runs on 1.7 since its 3.1x versions)
if (Test-Path "$work\smf") { Remove-Item -Recurse -Force "$work\smf" }
Copy-Item -Recurse "$proj\smf" "$work\smf"
(Get-Content "$proj\xmake.lua" -Raw) -replace "set_policy\('package.requires_lock', true\)", '' | Set-Content "$work\xmake.lua" -NoNewline
$env:PATH = "C:\SkyrimMods\tools\xmake;$env:PATH"
$env:COMMONLIB_PATH = $lib
$env:XSE_TES5_MODS_PATH = "$work\install"   # the library's rule installs after every build: keep it out of the shared mods folder
Push-Location $work
try {
    xmake f -P . -p windows -a x64 -m release --skyrim_vr=n -y *> "$work\build.log"
    xmake -P . -y *>> "$work\build.log"
    # the library's install step of both targets can collide ("busy"): one more run finishes it
    for ($try = 0; $LASTEXITCODE -ne 0 -and $try -lt 3; $try++) { Start-Sleep 5; xmake -P . -y *>> "$work\build.log" }
    if ($LASTEXITCODE -ne 0) { Get-Content "$work\build.log" | Where-Object { $_ -match 'error' } | Select-Object -First 30; throw 'BUILD FAILED' }
} finally { Pop-Location }
$dll = "$work\build\windows\x64\release\MCMReplacer.dll"
$smfDll = "$work\build\windows\x64\release\MCMReplacerSMF.dll"

$zip = Get-ChildItem "$proj\dist\*.zip" | Where-Object { $_.Name -notmatch '1\.7|Framework' } | Select-Object -First 1
if (-not $zip) { throw 'run tools\package.ps1 first' }
$out = $zip.FullName -replace '\.zip$', '-Skyrim-1.7-beta.zip'
Copy-Item $zip.FullName $out -Force
Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
$z = [IO.Compression.ZipFile]::Open($out, 'Update')
try {
    foreach ($e in @($z.Entries | Where-Object { $_.FullName -match 'MCMReplacer\.dll$' })) { $e.Delete() }
    [IO.Compression.ZipFileExtensions]::CreateEntryFromFile($z, $dll, 'SKSE\Plugins\MCMReplacer.dll') | Out-Null
    [IO.Compression.ZipFileExtensions]::CreateEntryFromFile($z, "$proj\docs\SKYRIM-1.7-BETA.txt", 'SKSE\Plugins\MCMReplacer-SKYRIM-1.7-BETA.txt') | Out-Null
} finally { $z.Dispose() }
Get-Item $out | Select-Object Name, Length

# SKSE Menu Framework Edition: the same archive with both DLLs built for 1.7 and a note
$ezip = Get-ChildItem "$proj\dist\*Framework*.zip" | Where-Object { $_.Name -notmatch '1\.7' } | Select-Object -First 1
if ($ezip) {
    $eout = $ezip.FullName -replace '\.zip$', '-Skyrim-1.7-beta.zip'
    Copy-Item $ezip.FullName $eout -Force
    $z = [IO.Compression.ZipFile]::Open($eout, 'Update')
    try {
        foreach ($e in @($z.Entries | Where-Object { $_.FullName -match 'MCMReplacer(SMF)?\.dll$' })) { $e.Delete() }
        [IO.Compression.ZipFileExtensions]::CreateEntryFromFile($z, $dll, 'SKSE\Plugins\MCMReplacer.dll') | Out-Null
        [IO.Compression.ZipFileExtensions]::CreateEntryFromFile($z, $smfDll, 'SKSE\Plugins\MCMReplacerSMF.dll') | Out-Null
        [IO.Compression.ZipFileExtensions]::CreateEntryFromFile($z, "$proj\docs\SMF-SKYRIM-1.7-BETA.txt", 'SKSE\Plugins\MCMReplacerSMF-SKYRIM-1.7-BETA.txt') | Out-Null
    } finally { $z.Dispose() }
    Get-Item $eout | Select-Object Name, Length
}
