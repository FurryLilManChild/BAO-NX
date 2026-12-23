# bao-nx: the Switch package for the console test (the request's step 10), from tools/package_switch.ps1 (katamari-nx):
#   C:\BAO-nx\out\<date>_<time>_<name>\
#     COPY_TO_SD_switch_bao-nx\   bao-nx.nro, bao-nx.toml (the test settings), configs\ (renut.toml: the shipped
#                                 settings; renut_play.toml: diagnostics off; renut_ab.toml: 30 s halves, control
#                                 target), deko3d_shaders.bin when there is one, game_root\ and update\ (empty: your
#                                 own files go there, see README.txt)
#     bao-nx.elf                  the unstripped ELF of this NRO (console profiles map to it)
#     source_<commit>.tgz         git archive of the commit (no game data, no generated code)
#     README.txt, PACKAGE_NOTES.txt
# Nothing of the game's data goes in: the NRO holds the recompiled code, the DKSH cache compiled shader code.
#   powershell -File tools/bao_package_switch.ps1 -Name test1 [-Build app\out\switch] [-Notes <file>]
param([string]$Name = "package", [string]$Build = "app\out\switch", [string]$Notes = "")
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$free = (Get-PSDrive C).Free / 1GB
if ($free -lt 2) { throw ("C: has {0:N1} GB free: not packaging" -f $free) }
$b = Join-Path $root $Build
$nro = Join-Path $b "renut.nro"
$elf = Join-Path $b "renut"
if (-not (Test-Path $nro)) { throw "no NRO at $nro" }
$stamp = Get-Date -Format "yyyy-MM-dd_HHmm"
$out = Join-Path (Split-Path -Parent $root) "out\${stamp}_$Name"
$sd = Join-Path $out "COPY_TO_SD_switch_bao-nx"
New-Item -ItemType Directory -Force $sd, (Join-Path $sd "configs"), (Join-Path $sd "game_root"), (Join-Path $sd "update") | Out-Null
Copy-Item $nro (Join-Path $sd "bao-nx.nro")
Copy-Item (Join-Path $root "app\bao_switch.toml") (Join-Path $sd "bao-nx.toml")
$dist = Join-Path $root "dist\switch\bao-nx"
Copy-Item (Join-Path $dist "*.toml") (Join-Path $sd "configs")
foreach ($c in @("app\out\renut_switch\deko3d_shaders.bin", "out\renut_switch\deko3d_shaders.bin", "out\deko3d_shaders\deko3d_shaders.bin")) {
    $p = Join-Path $root $c
    if (Test-Path $p) { Copy-Item $p $sd; break }
}
Set-Content -Path (Join-Path $sd "game_root\PUT_DISC_1_HERE.txt") -Encoding ascii -Value `
    "Your own extracted Batman: Arkham Origins disc 1 goes here: SP.xex, SP.xexp, default.xex and the BmGame folder."
Set-Content -Path (Join-Path $sd "update\PUT_THE_TITLE_UPDATE_HERE.txt") -Encoding ascii -Value `
    "Your own extracted title update 4 (its disc001 folder's contents) goes here."
if (Test-Path $elf) { Copy-Item $elf (Join-Path $out "bao-nx.elf") }
Copy-Item (Join-Path $root "dist\switch\README.txt") $out
if ($Notes) { Copy-Item $Notes (Join-Path $out "PACKAGE_NOTES.txt") }
Push-Location $root
try {
    $sha = (& git rev-parse --short=12 HEAD).Trim()
    & git archive --format=tar.gz -o (Join-Path $out "source_$sha.tgz") HEAD
} finally { Pop-Location }
$hash = (Get-FileHash -Algorithm SHA256 (Join-Path $sd "bao-nx.nro")).Hash.ToLower()
Write-Output "package: $out"
Write-Output ("NRO {0:N1} MB, sha256 {1}; commit {2}" -f ((Get-Item (Join-Path $sd "bao-nx.nro")).Length / 1MB), $hash, $sha)
Get-ChildItem -Recurse $out | Where-Object { -not $_.PSIsContainer } | Select-Object FullName, Length | Format-Table -AutoSize
