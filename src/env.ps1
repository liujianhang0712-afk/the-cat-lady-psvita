# Project-local build environment. ASCII-only on purpose: Windows PowerShell 5.1
# decodes BOM-less .ps1 as the ANSI codepage (GBK here), which corrupts non-ASCII
# literals. Root is derived from this script's location instead of being hardcoded.
$Root = Split-Path $PSScriptRoot -Parent

$Vitasdk = Join-Path $Root "tools\vitasdk\vitasdk"
$CMakeBin = Join-Path $Root "tools\cmake\cmake-3.31.6-windows-x86_64\bin"
$NinjaBin = Join-Path $Root "tools\ninja"

$env:VITASDK = $Vitasdk
$env:PATH = "$Vitasdk\bin;$CMakeBin;$NinjaBin;$env:PATH"

# Keep temp/cache activity inside the project root
$env:TMP  = Join-Path $Root ".cache\tmp"
$env:TEMP = $env:TMP
$env:XDG_CACHE_HOME  = Join-Path $Root ".cache\xdg"
$env:XDG_CONFIG_HOME = Join-Path $Root ".home\config"
$env:XDG_DATA_HOME   = Join-Path $Root ".home\data"
New-Item -ItemType Directory -Force -Path $env:TMP, $env:XDG_CACHE_HOME, $env:XDG_CONFIG_HOME, $env:XDG_DATA_HOME | Out-Null

$env:CC  = "$Vitasdk\bin\arm-vita-eabi-gcc.exe"
$env:CXX = "$Vitasdk\bin\arm-vita-eabi-g++.exe"
