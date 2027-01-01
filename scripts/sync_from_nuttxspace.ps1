$ErrorActionPreference = "Stop"

$RepoRoot   = Split-Path -Parent $PSScriptRoot
$NuttxSpace = Join-Path $RepoRoot "nuttxspace"
$NuttxDir   = Join-Path $NuttxSpace "nuttx"
$AppsDir    = Join-Path $NuttxSpace "apps"
$HalDir     = Join-Path $NuttxSpace "build\arch\risc-v\src\common\espressif\esp-hal-3rdparty"

$OverlayNuttx = Join-Path $RepoRoot "overlay\nuttx\boards\risc-v\esp32c3\xteink-x4"
$OverlayApps  = Join-Path $RepoRoot "overlay\apps"
$SdkAppsOut   = Join-Path $RepoRoot "sdk_apps"
$PatchesDir   = Join-Path $RepoRoot "patches"
$DocsDir      = Join-Path $RepoRoot "docs"

function Replace-DirectoryContents {
    param(
        [Parameter(Mandatory=$true)][string]$Source,
        [Parameter(Mandatory=$true)][string]$Destination
    )

    if (-not (Test-Path $Source)) {
        throw "Source directory not found: $Source"
    }

    $Staging = "$Destination.tmp"
    if (Test-Path $Staging) {
        Remove-Item -Recurse -Force $Staging
    }

    $Parent = Split-Path -Parent $Destination
    if (-not (Test-Path $Parent)) {
        New-Item -ItemType Directory -Force -Path $Parent | Out-Null
    }

    New-Item -ItemType Directory -Force -Path $Staging | Out-Null
    Copy-Item -Recurse -Force -Path (Join-Path $Source "*") -Destination $Staging

    if (Test-Path $Destination) {
        Remove-Item -Recurse -Force $Destination
    }

    Move-Item -Force -Path $Staging -Destination $Destination
}

Write-Host "Syncing board overlay..."
Replace-DirectoryContents `
    -Source (Join-Path $NuttxDir "boards\risc-v\esp32c3\xteink-x4") `
    -Destination $OverlayNuttx

Write-Host "Syncing app overlays..."
Replace-DirectoryContents `
    -Source (Join-Path $AppsDir "examples\x4_launcher") `
    -Destination (Join-Path $OverlayApps "examples\x4_launcher")
Replace-DirectoryContents `
    -Source (Join-Path $AppsDir "include\x4sdk") `
    -Destination (Join-Path $OverlayApps "include\x4sdk")
Replace-DirectoryContents `
    -Source (Join-Path $AppsDir "system\x4sdk") `
    -Destination (Join-Path $OverlayApps "system\x4sdk")

Write-Host "Syncing standalone .x4app SDK (excluding dist/)..."
if (Test-Path $SdkAppsOut) {
    Remove-Item -Recurse -Force $SdkAppsOut
}
New-Item -ItemType Directory -Force -Path (Join-Path $SdkAppsOut "examples") | Out-Null
foreach ($File in @("x4app_sdk.h", "x4app.ld", "pack_x4app.py", "build_sd_apps.ps1")) {
    Copy-Item -Force -Path (Join-Path $NuttxSpace "sdk_apps\$File") -Destination (Join-Path $SdkAppsOut $File)
}
Copy-Item -Recurse -Force -Path (Join-Path $NuttxSpace "sdk_apps\examples\*") -Destination (Join-Path $SdkAppsOut "examples")

Write-Host "Syncing documentation..."
New-Item -ItemType Directory -Force -Path $DocsDir | Out-Null
Copy-Item -Force -Path (Join-Path $NuttxSpace "X4_SDK_GUIDE.md") -Destination (Join-Path $DocsDir "X4_SDK_GUIDE.md")

Write-Host "Exporting upstream git patches (UTF-8)..."
New-Item -ItemType Directory -Force -Path $PatchesDir | Out-Null

git -C $NuttxDir diff --output (Join-Path $PatchesDir "nuttx.patch")
if ($LASTEXITCODE -ne 0) {
    throw "Failed to export patches/nuttx.patch"
}

git -C $AppsDir diff --output (Join-Path $PatchesDir "nuttx-apps.patch")
if ($LASTEXITCODE -ne 0) {
    throw "Failed to export patches/nuttx-apps.patch"
}

if (Test-Path $HalDir) {
    git -C $HalDir diff --output (Join-Path $PatchesDir "esp-hal-3rdparty.patch") -- nuttx/esp32c3/include/sdkconfig.h
    if ($LASTEXITCODE -ne 0) {
        throw "Failed to export patches/esp-hal-3rdparty.patch"
    }
}
else {
    Write-Warning "esp-hal-3rdparty directory not found; skipped esp-hal-3rdparty.patch"
}

Write-Host "Sync complete."
