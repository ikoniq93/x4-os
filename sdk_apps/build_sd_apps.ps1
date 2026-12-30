$ErrorActionPreference = "Stop"

$SdkDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$DistDir = Join-Path $SdkDir "dist"
New-Item -ItemType Directory -Force -Path $DistDir | Out-Null

$Gcc = Join-Path $env:USERPROFILE ".platformio\packages\toolchain-riscv32-esp\bin\riscv32-esp-elf-gcc.exe"
if (-not (Test-Path $Gcc)) {
    $Gcc = "riscv32-esp-elf-gcc"
}

$PyCmd = Get-Command python -ErrorAction SilentlyContinue
if (-not $PyCmd) {
    $PyCmd = Get-Command python3 -ErrorAction SilentlyContinue
}
$Py = if ($PyCmd) { $PyCmd.Source } else { "python" }

$LdScript = Join-Path $SdkDir "x4app.ld"
$Packer   = Join-Path $SdkDir "pack_x4app.py"

$CommonFlags = @(
    "-march=rv32imc_zicsr_zifencei",
    "-mabi=ilp32",
    "-mcmodel=medany",
    "-Os",
    "-Wall",
    "-Wextra",
    "-Werror",
    "-ffreestanding",
    "-fno-builtin",
    "-fno-common",
    "-fno-pic",
    "-mno-relax",
    "-msmall-data-limit=0",
    "-ffunction-sections",
    "-fdata-sections",
    "-nostartfiles",
    "-nostdlib",
    "-Wl,--gc-sections",
    "-Wl,--emit-relocs",
    "-T", $LdScript
)

$Apps = @(
    @{ Name = "snake";     Src = (Join-Path $SdkDir "examples\snake_app.c") },
    @{ Name = "stopwatch"; Src = (Join-Path $SdkDir "examples\stopwatch_app.c") }
)

foreach ($App in $Apps) {
    $ElfOut = Join-Path $DistDir "$($App.Name).elf"
    $AppOut = Join-Path $DistDir "$($App.Name).x4app"

    Write-Host "Compiling $($App.Name).elf..."
    & $Gcc @CommonFlags -o $ElfOut $App.Src -lgcc
    if ($LASTEXITCODE -ne 0) {
        throw "GCC failed for $($App.Name)"
    }

    & $Py $Packer $ElfOut $AppOut
    if ($LASTEXITCODE -ne 0) {
        throw "Packer failed for $($App.Name)"
    }
}

Write-Host "`nAll MicroSD .x4app packages built in: $DistDir"
