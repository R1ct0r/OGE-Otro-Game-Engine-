# Rebuilds the distributable addon .zip files in <OGE>/addons from scripts/addons/<id>/.
# Usage: powershell -ExecutionPolicy Bypass -File scripts/addons/build_addons.ps1
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$out = Join-Path $root 'addons'
New-Item -ItemType Directory -Force $out | Out-Null
Get-ChildItem -Directory $PSScriptRoot | ForEach-Object {
    if (Test-Path (Join-Path $_.FullName 'oge_addon.json')) {
        $zip = Join-Path $out ($_.Name + '.zip')
        if (Test-Path $zip) { Remove-Item $zip -Force }
        Compress-Archive -Path (Join-Path $_.FullName '*') -DestinationPath $zip -CompressionLevel Optimal
        Write-Host "Addon: $zip"
    }
}
