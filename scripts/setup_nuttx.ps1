param(
    [switch]$ApplyHalPatch
)

$ErrorActionPreference = "Stop"

$NuttxCommit = "3cab7bd14611c77becae14416cb4060c24711efe"
$AppsCommit  = "133785f38318f2fa653d59d059bed54096aeff7c"

$RepoRoot   = Split-Path -Parent $PSScriptRoot
$NuttxSpace = Join-Path $RepoRoot "nuttxspace"
$NuttxDir   = Join-Path $NuttxSpace "nuttx"
$AppsDir    = Join-Path $NuttxSpace "apps"
$HalDir     = Join-Path $NuttxSpace "build\arch\risc-v\src\common\espressif\esp-hal-3rdparty"
$PatchesDir = Join-Path $RepoRoot "patches"

if ($ApplyHalPatch) {
    $HalPatch = Join-Path $PatchesDir "esp-hal-3rdparty.patch"
    if (-not (Test-Path $HalDir)) {
        throw "esp-hal-3rdparty not found at $HalDir. Run the initial CMake configure first."
    }

    Write-Host "Applying patches/esp-hal-3rdparty.patch..."
    git -C $HalDir apply --check $HalPatch 2>$null
    if ($LASTEXITCODE -eq 0) {
        git -C $HalDir apply $HalPatch
        if ($LASTEXITCODE -ne 0) {
            throw "Failed to apply esp-hal-3rdparty.patch"
        }
        Write-Host "Applied esp-hal-3rdparty.patch successfully."
    }
    else {
        Write-Host "esp-hal-3rdparty.patch appears already applied or conflicts; check 'git -C `"$HalDir`" diff'."
    }
    exit 0
}

New-Item -ItemType Directory -Force -Path $NuttxSpace | Out-Null

if (-not (Test-Path (Join-Path $NuttxDir ".git"))) {
    Write-Host "Cloning apache/nuttx..."
    git clone https://github.com/apache/nuttx.git $NuttxDir
    if ($LASTEXITCODE -ne 0) {
        throw "Failed to clone apache/nuttx"
    }
}

Write-Host "Checking out pinned apache/nuttx commit $NuttxCommit..."
git -C $NuttxDir checkout --detach $NuttxCommit
if ($LASTEXITCODE -ne 0) {
    throw "Failed to checkout nuttx commit $NuttxCommit"
}

if (-not (Test-Path (Join-Path $AppsDir ".git"))) {
    Write-Host "Cloning apache/nuttx-apps..."
    git clone https://github.com/apache/nuttx-apps.git $AppsDir
    if ($LASTEXITCODE -ne 0) {
        throw "Failed to clone apache/nuttx-apps"
    }
}

Write-Host "Checking out pinned apache/nuttx-apps commit $AppsCommit..."
git -C $AppsDir checkout --detach $AppsCommit
if ($LASTEXITCODE -ne 0) {
    throw "Failed to checkout nuttx-apps commit $AppsCommit"
}

Write-Host "Applying patches/nuttx.patch..."
git -C $NuttxDir apply (Join-Path $PatchesDir "nuttx.patch")
if ($LASTEXITCODE -ne 0) {
    throw "Failed to apply patches/nuttx.patch"
}

Write-Host "Applying patches/nuttx-apps.patch..."
git -C $AppsDir apply (Join-Path $PatchesDir "nuttx-apps.patch")
if ($LASTEXITCODE -ne 0) {
    throw "Failed to apply patches/nuttx-apps.patch"
}

Write-Host "Copying X4 OS overlays into nuttxspace/..."
Copy-Item -Recurse -Force -Path (Join-Path $RepoRoot "overlay\nuttx\*") -Destination $NuttxDir
Copy-Item -Recurse -Force -Path (Join-Path $RepoRoot "overlay\apps\*") -Destination $AppsDir
Copy-Item -Recurse -Force -Path (Join-Path $RepoRoot "sdk_apps") -Destination $NuttxSpace
Copy-Item -Force -Path (Join-Path $RepoRoot "docs\X4_SDK_GUIDE.md") -Destination (Join-Path $NuttxSpace "X4_SDK_GUIDE.md")

Write-Host "`nSetup complete!"
Write-Host "Next steps:"
Write-Host "  1. Configure: cmake -B nuttxspace/build -S nuttxspace/nuttx -DBOARD_CONFIG=xteink-x4:launcher -GNinja"
Write-Host "  2. Patch HAL: .\scripts\setup_nuttx.ps1 -ApplyHalPatch"
Write-Host "  3. Build:     cmake --build nuttxspace/build"
