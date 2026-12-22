# Builds MCMReplacer.dll (xmake, release) and the Papyrus script. Prints only errors and the result.
$ErrorActionPreference = 'Continue'
$proj = Split-Path $PSScriptRoot -Parent
$game = 'C:\Steam\steamapps\common\Skyrim Special Edition'
$env:PATH = "C:\SkyrimMods\tools\xmake;$env:PATH"
if (-not $env:COMMONLIB_PATH -and -not (Test-Path "$proj\lib\commonlibsse-ng")) { $env:COMMONLIB_PATH = 'C:/SkyrimMods/projects/ETHOS/lib/commonlibsse-ng' }
Push-Location $proj
try {
    xmake f -p windows -a x64 -m release -y *> "$proj\build.log"
    xmake -y *>> "$proj\build.log"
    $ok = $LASTEXITCODE -eq 0
    Get-Content "$proj\build.log" | Where-Object { $_ -match 'error|warning C4(?!100)' } | Select-Object -First 40
    New-Item -ItemType Directory -Force "$proj\build\scripts" | Out-Null
    & "$game\Papyrus Compiler\PapyrusCompiler.exe" "$proj\papyrus\MCMReplacer.psc" -f="TESV_Papyrus_Flags.flg" `
        -i="$proj\papyrus;$game\Data\Source\Scripts;$game\Data\Scripts\Source" -o="$proj\build\scripts" -op -q | Out-Null
    if ($ok) { "BUILD OK: " + (Get-Item "$proj\build\windows\x64\release\MCMReplacer.dll").LastWriteTime } else { 'BUILD FAILED' }
} finally { Pop-Location }
