# Creates the .zip that users download: the engine, its documentation and the readme. Nothing from anybody's projects.
# Usage: powershell -ExecutionPolicy Bypass -File scripts/release/package.ps1 -Version v0.1.0 [-Build build/bin/Release] [-Out build/release]
param(
    [Parameter(Mandatory = $true)][string]$Version,
    [string]$Build = 'build/bin/Release',
    [string]$Out = 'build/release'
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
Set-Location $root

$dir = Join-Path $Out 'OGE'
if (Test-Path $dir) { Remove-Item $dir -Recurse -Force }
foreach ($sub in 'scripts', 'ico', 'addons', 'documentation/imagenes', 'licencias') {
    New-Item -ItemType Directory -Force (Join-Path $dir $sub) | Out-Null
}

# Engine. Only these files: the list is explicit so that nothing else can slip in.
Copy-Item "$Build/OGE.exe", "$Build/OGE_GameRuntime.exe" $dir
Copy-Item 'scripts/oge_blend_bridge.py', 'scripts/oge_fbx_bridge.py', 'scripts/oge_base_bridge.py' "$dir/scripts"
Copy-Item 'ico/OGE.ico' "$dir/ico"
Copy-Item 'addons/polyhaven_library.zip' "$dir/addons"

# Documentation
Copy-Item 'documentation/*.html' "$dir/documentation"
Copy-Item 'documentation/imagenes/*' "$dir/documentation/imagenes"
$utf8 = New-Object System.Text.UTF8Encoding($true)
$readme = [IO.File]::ReadAllText("$root/scripts/release/LEEME.txt", $utf8) -replace "`r?`n", "`r`n"
[IO.File]::WriteAllText((Join-Path (Resolve-Path $dir) 'LEEME.txt'), $readme, $utf8)

# Licences of the libraries inside the executables
$lic = "$dir/licencias"
Copy-Item 'third_party/joltphysics/LICENSE' "$lic/JoltPhysics.txt"
Copy-Item 'third_party/glfw/LICENSE.md' "$lic/GLFW.txt"
Copy-Item 'third_party/imgui/LICENSE.txt' "$lic/DearImGui.txt"
Copy-Item 'third_party/glm/copying.txt' "$lic/GLM.txt"
Copy-Item 'third_party/blast/PACKAGE-LICENSES/blast-sdk-LICENSE.md' "$lic/NVIDIA-Blast.txt"
Copy-Item 'third_party/blast/PACKAGE-LICENSES/boost-LICENSE.md' "$lic/Boost.txt"
Copy-Item 'third_party/blast/PACKAGE-LICENSES/vhacd-LICENSE.md' "$lic/VHACD.txt"
Copy-Item 'scripts/release/Roboto-LICENSE.txt' "$lic/Roboto.txt"
Get-Content 'third_party/miniaudio/miniaudio.h' -Tail 50 -Encoding UTF8 | Set-Content "$lic/miniaudio.txt" -Encoding UTF8
Get-Content 'third_party/stb/stb_image.h' -Tail 45 -Encoding UTF8 | Set-Content "$lic/stb.txt" -Encoding UTF8
Get-Content 'third_party/tinyexr/tinyexr.h' -TotalCount 68 -Encoding UTF8 | Set-Content "$lic/TinyEXR.txt" -Encoding UTF8

$zip = Join-Path $Out "OGE-$Version-windows.zip"
if (Test-Path $zip) { Remove-Item $zip -Force }
Compress-Archive -Path $dir -DestinationPath $zip -CompressionLevel Optimal
Write-Host "Release: $zip"
