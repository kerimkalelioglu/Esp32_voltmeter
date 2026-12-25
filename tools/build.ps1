# Builds the firmware; with -Port also uploads it. The image for the SD card goes to build\.
#   powershell -ExecutionPolicy Bypass -File tools\build.ps1 [-Port COM8]
param([string]$Port = '')
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent

$cli = (Get-Command arduino-cli -ErrorAction SilentlyContinue).Source
if (-not $cli) { $cli = (Get-ChildItem "C:\Program Files*\Arduino CLI\arduino-cli.exe" | Select-Object -First 1).FullName }

$fqbn = 'esp32:esp32:esp32wrover'
$out = Join-Path $env:TEMP 'voltmeter_build'  # outside the cloud-synced folder
& $cli compile --warnings all --fqbn $fqbn --build-path $out $root
if ($LASTEXITCODE) { throw 'firmware build failed' }

# Copy for the SD card update, see src/fwupdate.h
$version = [regex]::Match((Get-Content "$root\src\version.h" -Raw), '"([\d.]+)"').Groups[1].Value
$image = Join-Path $root ('build\voltmeter_v{0}.bin' -f $version.Replace('.', '_'))
New-Item -ItemType Directory -Force (Split-Path $image) | Out-Null
Copy-Item (Join-Path $out 'Esp32_voltmeter.ino.bin') $image
Write-Output "SD card image: $image"

if ($Port) {
  & $cli upload --fqbn $fqbn --port $Port --input-dir $out $root
  if ($LASTEXITCODE) { throw 'upload failed' }
}
