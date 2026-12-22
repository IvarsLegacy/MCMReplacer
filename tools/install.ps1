# MCM Replacer: copies DLL, Prisma view and script into Data. Only with Skyrim and the Creation Kit closed.
# -Remove takes all files out again (they did not exist before the first install).
param([switch]$Remove)
$ErrorActionPreference = 'Stop'
$proj = Split-Path $PSScriptRoot -Parent
$data = 'C:\Steam\steamapps\common\Skyrim Special Edition\Data'
if (Get-Process -Name SkyrimSE, CreationKit -ErrorAction SilentlyContinue) { throw 'Skyrim or the Creation Kit is running - close it first.' }

# files of the private build before the rename (22.12.2026): two copies of the DLL would hook twice
foreach ($o in 'SKSE\Plugins\MCMErsatz.dll', 'SKSE\Plugins\MCMErsatz.pdb', 'Scripts\MCMErsatz.pex', 'Source\Scripts\MCMErsatz.psc', 'PrismaUI\views\MCMErsatz') {
    $t = Join-Path $data $o
    if (Test-Path $t) { Remove-Item $t -Force -Recurse; "removed old $o" }
}

$files = @(
    @{ src = "$proj\build\windows\x64\release\MCMReplacer.dll"; dst = 'SKSE\Plugins\MCMReplacer.dll' },
    @{ src = "$proj\build\windows\x64\release\MCMReplacer.pdb"; dst = 'SKSE\Plugins\MCMReplacer.pdb' },
    @{ src = "$proj\view\MCMReplacer\index.html"; dst = 'PrismaUI\views\MCMReplacer\index.html' },
    @{ src = "$proj\build\scripts\MCMReplacer.pex"; dst = 'Scripts\MCMReplacer.pex' },
    @{ src = "$proj\papyrus\MCMReplacer.psc"; dst = 'Source\Scripts\MCMReplacer.psc' }
)
foreach ($f in $files) {
    $t = Join-Path $data $f.dst
    if ($Remove) { if (Test-Path $t) { Remove-Item $t -Force; "removed $($f.dst)" }; continue }
    if (-not (Test-Path $f.src)) { throw "missing: $($f.src)" }
    New-Item -ItemType Directory -Force (Split-Path $t) | Out-Null
    Copy-Item $f.src $t -Force
    "installed $($f.dst)"
}
if (-not $Remove) {
    $th = Join-Path $data 'PrismaUI\views\MCMReplacer\themes'
    New-Item -ItemType Directory -Force $th | Out-Null
    Get-ChildItem "$proj\view\MCMReplacer\themes\*.css" | ForEach-Object { Copy-Item $_.FullName $th -Force; "installed PrismaUI\views\MCMReplacer\themes\$($_.Name)" }
}
if ($Remove) { $v = Join-Path $data 'PrismaUI\views\MCMReplacer'; if (Test-Path $v) { Remove-Item $v -Force -Recurse } }
