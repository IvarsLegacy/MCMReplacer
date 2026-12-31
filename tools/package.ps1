# Builds the release archive dist\<name>-<version>.zip (Data layout, for mod managers). Old archives in dist are removed.
# Fills {{NAME}}, {{VERSION}}, {{AUTHOR}}, {{FOLDER}} in docs\README.md and docs\NEXUS.txt; reads them from docs\release.txt.
$ErrorActionPreference = 'Stop'
$proj = Split-Path $PSScriptRoot -Parent
$cfg = @{}
Get-Content "$proj\docs\release.txt" | Where-Object { $_ -match '^\s*(\w+)\s*=\s*(.+?)\s*$' } | ForEach-Object { $cfg[$Matches[1]] = $Matches[2] }
foreach ($k in 'NAME', 'AUTHOR', 'FOLDER') { if (-not $cfg[$k]) { throw "docs\release.txt: $k missing" } }
$ver = [regex]::Match((Get-Content "$proj\xmake.lua" -Raw), "set_version\('([\d.]+)'\)").Groups[1].Value
$cfg['VERSION'] = $ver
$dll = "$proj\build\windows\x64\release\MCMReplacer.dll"
$pex = "$proj\build\scripts\MCMReplacer.pex"
foreach ($f in $dll, $pex) { if (-not (Test-Path $f)) { throw "missing: $f (run tools\build.ps1)" } }

$dist = "$proj\dist"
$stage = "$dist\stage"
if (Test-Path $dist) { Remove-Item $dist -Recurse -Force }
New-Item -ItemType Directory -Force "$stage\SKSE\Plugins", "$stage\PrismaUI\views\MCMReplacer", "$stage\Scripts", "$stage\Source\Scripts" | Out-Null
Copy-Item $dll "$stage\SKSE\Plugins\"
Copy-Item "$proj\view\MCMReplacer\index.html" "$stage\PrismaUI\views\MCMReplacer\"
New-Item -ItemType Directory -Force "$stage\PrismaUI\views\MCMReplacer\themes" | Out-Null
Copy-Item "$proj\view\MCMReplacer\themes\*.css" "$stage\PrismaUI\views\MCMReplacer\themes\"
# languages: Profiles & Saving > Language lists every lang\*.js
New-Item -ItemType Directory -Force "$stage\PrismaUI\views\MCMReplacer\lang" | Out-Null
Copy-Item "$proj\view\MCMReplacer\lang\*.js" "$stage\PrismaUI\views\MCMReplacer\lang\"
# German for the Polyglot translation framework (used only when Polyglot is installed)
New-Item -ItemType Directory -Force "$stage\SKSE\Plugins\Polyglot\MCMReplacer" | Out-Null
Copy-Item "$proj\data\SKSE\Plugins\Polyglot\MCMReplacer\*.txt" "$stage\SKSE\Plugins\Polyglot\MCMReplacer\" -Exclude TRANSLATION_TEMPLATE.txt
# in-game guide for Mod Atlas (optional mod; the file does nothing without it)
New-Item -ItemType Directory -Force "$stage\SKSE\Plugins\SkyrimTutorials\Packs" | Out-Null
Copy-Item "$proj\data\SKSE\Plugins\SkyrimTutorials\Packs\lenceviox-mcmreplacer.json" "$stage\SKSE\Plugins\SkyrimTutorials\Packs\"
Copy-Item $pex "$stage\Scripts\"
Copy-Item "$proj\papyrus\MCMReplacer.psc" "$stage\Source\Scripts\"
Copy-Item "$proj\docs\LICENSE.txt" "$stage\SKSE\Plugins\MCMReplacer-LICENSE.txt"
Copy-Item "$proj\docs\LICENSE-Risa.txt" "$stage\SKSE\Plugins\MCMReplacer-LICENSE-RisaMenuIntegrationAPI.txt"
Copy-Item "$proj\docs\MCMReplacer.ini" "$stage\SKSE\Plugins\"

function Fill([string]$src, [string]$dst) {
    $t = [IO.File]::ReadAllText($src)
    foreach ($k in $cfg.Keys) { $t = $t.Replace('{{' + $k + '}}', $cfg[$k]) }
    if ($t -match '\{\{\w+\}\}') { throw "unfilled placeholder in $src" }
    [IO.File]::WriteAllText($dst, $t, (New-Object Text.UTF8Encoding $false))
}
$safe = ($cfg['NAME'] -replace '[^\w\-]+', '_')
Fill "$proj\docs\README.md" "$stage\SKSE\Plugins\MCMReplacer-README.md"
Fill "$proj\docs\NEXUS.txt" "$dist\nexus-description.txt"
$zip = "$dist\$safe-$ver.zip"
Compress-Archive -Path "$stage\*" -DestinationPath $zip
Remove-Item $stage -Recurse -Force
Get-Item $zip | Select-Object Name, Length

# SKSE Menu Framework Edition: the same engine without the page, plus the bridge that draws the menu in SKSE Menu Framework
$smf = "$proj\build\windows\x64\release\MCMReplacerSMF.dll"
if (Test-Path $smf) {
    $sver = [regex]::Match((Get-Content "$proj\xmake.lua" -Raw), "target\('MCMReplacerSMF'\)\s*set_version\('([\d.]+)'\)").Groups[1].Value
    New-Item -ItemType Directory -Force "$stage\SKSE\Plugins", "$stage\Scripts", "$stage\Source\Scripts" | Out-Null
    Copy-Item $dll, $smf "$stage\SKSE\Plugins\"
    Copy-Item $pex "$stage\Scripts\"
    Copy-Item "$proj\papyrus\MCMReplacer.psc" "$stage\Source\Scripts\"
    Copy-Item "$proj\docs\LICENSE.txt" "$stage\SKSE\Plugins\MCMReplacerSMF-LICENSE.txt"
    Copy-Item "$proj\docs\LICENSE-Risa.txt" "$stage\SKSE\Plugins\MCMReplacer-LICENSE-RisaMenuIntegrationAPI.txt"
    Copy-Item "$proj\docs\MCMReplacer.ini" "$stage\SKSE\Plugins\"
    Copy-Item "$proj\docs\SMF-README.md" "$stage\SKSE\Plugins\MCMReplacerSMF-README.md"
    # German for the menu (used only when Polyglot is installed; the same file as the main edition)
    New-Item -ItemType Directory -Force "$stage\SKSE\Plugins\Polyglot\MCMReplacer" | Out-Null
    Copy-Item "$proj\data\SKSE\Plugins\Polyglot\MCMReplacer\*.txt" "$stage\SKSE\Plugins\Polyglot\MCMReplacer\" -Exclude TRANSLATION_TEMPLATE.txt
    New-Item -ItemType Directory -Force "$stage\SKSE\Plugins\SkyrimTutorials\Packs" | Out-Null
    Copy-Item "$proj\data\SKSE\Plugins\SkyrimTutorials\Packs\lenceviox-mcmreplacer-smf.json" "$stage\SKSE\Plugins\SkyrimTutorials\Packs\"
    $szip = "$dist\MCM_Replacer_SKSE_Menu_Framework_Edition-$sver.zip"
    Compress-Archive -Path "$stage\*" -DestinationPath $szip
    Remove-Item $stage -Recurse -Force
    Get-Item $szip | Select-Object Name, Length
}
