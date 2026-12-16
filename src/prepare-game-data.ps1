# Creates the Vita-side game-data folder from the local Steam install.
#
# ASCII-only file on purpose: Windows PowerShell 5.1 decodes BOM-less .ps1 using
# the ANSI codepage (GBK here), so ANY non-ASCII literal in this script would be
# corrupted - including the default destination path. The project root is
# therefore derived from this script's own location ($PSScriptRoot), never
# hardcoded.
#
# Only the 5 files the port actually needs are copied - NOT the whole directory.
# A whole-directory copy would not work, because the local install has been
# modified by a fan-translation patch: TheCatLady.exe is now a 3 MB AGS 3.6.0.47
# launcher containing no game data, while the real 54 MB main library lives in
# TheCatLady_original.exe.

param(
    [string]$Source = 'C:\Path\To\TheCatLady',   # pass your own installed game directory
    [string]$Dest   = ''
)

$ErrorActionPreference = 'Stop'

if (-not $Dest) {
    $ProjectRoot = Split-Path $PSScriptRoot -Parent
    $Dest = Join-Path $ProjectRoot 'assets\vita-game'
}

if (-not (Test-Path -LiteralPath $Source)) { throw "Source game dir not found: $Source" }
New-Item -ItemType Directory -Force -Path $Dest | Out-Null

# Map: source file -> name inside ux0:data/TheCatLady/game/
$map = @(
    @{ src = 'TheCatLady_original.exe'; dst = 'TheCatLady.ags'; why = 'main game library (game28.dta + fonts + sprite index)' },
    @{ src = 'TheCatLady.001';          dst = 'TheCatLady.001'; why = 'sprite library acsprset.spr' },
    @{ src = 'TheCatLady.002';          dst = 'TheCatLady.002'; why = 'room data + intro movie' },
    @{ src = 'audio.vox';               dst = 'audio.vox';      why = 'music / sfx' },
    @{ src = 'speech.vox';              dst = 'speech.vox';     why = 'voice acting' }
)

Write-Host "Copying from: $Source"
Write-Host "          to: $Dest"
Write-Host ""

$total = 0
foreach ($m in $map) {
    $s = Join-Path $Source $m.src
    if (-not (Test-Path -LiteralPath $s)) { throw "missing required file: $s" }
    $d = Join-Path $Dest $m.dst
    Write-Host ("  {0,-28} -> {1,-20} ({2})" -f $m.src, $m.dst, $m.why)
    Copy-Item -LiteralPath $s -Destination $d -Force
    $total += (Get-Item -LiteralPath $d).Length
}

Write-Host ""
Write-Host ("Copied {0:N0} bytes ({1:N2} GB)" -f $total, ($total / 1GB))
Write-Host ""
Write-Host "Next: copy the CONTENTS of"
Write-Host "  $Dest"
Write-Host "to the Vita at"
Write-Host "  ux0:data/TheCatLady/game/"
Write-Host ""
Get-ChildItem -LiteralPath $Dest | Select-Object Name, Length | Format-Table -AutoSize
