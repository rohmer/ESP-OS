param(
    [string]$BuildDirectory = '',
    [string]$RuntimeDirectory = '',
    [ValidateSet('Release', 'RelWithDebInfo', 'Debug')][string]$Configuration = 'Release',
    [ValidateRange(1, 64)][int]$Jobs = 4,
    [string]$CargoExecutable = '',
    [string]$CargoHome = '',
    [string]$RustupHome = '',
    [switch]$DependenciesOnly,
    [switch]$NoStage,
    [string[]]$TargetNames = @(),
    [string[]]$AdditionalTargets = @()
)
$ErrorActionPreference = 'Stop'
$creatorRoot = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..')).Path
$firmwareRoot = (Resolve-Path -LiteralPath (Join-Path $creatorRoot '../..')).Path
if (-not $BuildDirectory) { $BuildDirectory = Join-Path $firmwareRoot 'build/ui-creator' }
if (-not $RuntimeDirectory) { $RuntimeDirectory = Join-Path $PSScriptRoot 'runtime/windows-x64' }
$BuildDirectory = [IO.Path]::GetFullPath($BuildDirectory)
$RuntimeDirectory = [IO.Path]::GetFullPath($RuntimeDirectory)
if ($BuildDirectory -eq $creatorRoot -or $RuntimeDirectory -eq $creatorRoot) {
    throw 'Choose build and runtime subdirectories; do not use the source directory itself.'
}
if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue) -or $env:VSCMD_ARG_TGT_ARCH -ne 'x64') {
    $visualStudio = ''
    foreach ($installerRoot in @(${env:ProgramFiles(x86)}, $env:ProgramFiles)) {
        $vswhere = Join-Path $installerRoot 'Microsoft Visual Studio/Installer/vswhere.exe'
        if (Test-Path -LiteralPath $vswhere) {
            $visualStudio = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
            if ($visualStudio) { break }
        }
    }
    if (-not $visualStudio) { throw 'Install Visual Studio Desktop development with C++.' }
    $devCommand = Join-Path $visualStudio 'Common7/Tools/VsDevCmd.bat'
    $setupCommand = 'call "{0}" -arch=x64 -host_arch=x64 >nul && set' -f $devCommand
    $environmentLines = & $env:ComSpec /d /c $setupCommand
    if ($LASTEXITCODE -ne 0) { throw 'Visual Studio could not initialize its x64 environment.' }
    foreach ($line in $environmentLines) {
        if ($line -match '^([^=]+)=(.*)$') { [Environment]::SetEnvironmentVariable($Matches[1], $Matches[2], 'Process') }
    }
}
if ($CargoHome) { $env:CARGO_HOME = [IO.Path]::GetFullPath($CargoHome) }
if ($RustupHome) { $env:RUSTUP_HOME = [IO.Path]::GetFullPath($RustupHome) }
if (-not $CargoExecutable) {
    $cargoCommand = Get-Command cargo.exe -ErrorAction SilentlyContinue
    if ($cargoCommand) { $CargoExecutable = $cargoCommand.Source }
    elseif ($env:CARGO_HOME -and (Test-Path -LiteralPath (Join-Path $env:CARGO_HOME 'bin/cargo.exe'))) {
        $CargoExecutable = Join-Path $env:CARGO_HOME 'bin/cargo.exe'
    }
}
if (-not $CargoExecutable) { throw 'Install Rust/Cargo, or pass -CargoExecutable with the matching CargoHome and RustupHome.' }
$cmake = (Get-Command cmake.exe -ErrorAction Stop).Source
$ninjaCommand = Get-Command ninja.exe -ErrorAction SilentlyContinue
if ($ninjaCommand) { $ninja = $ninjaCommand.Source }
else { $ninja = Join-Path $env:VSINSTALLDIR 'Common7/IDE/CommonExtensions/Microsoft/CMake/Ninja/ninja.exe' }
if (-not (Test-Path -LiteralPath $ninja)) { throw 'Install Ninja or add it to PATH.' }
$helper = Join-Path $PSScriptRoot 'helpers/windows-x64/project-creator'
$configure = @('-S', $creatorRoot, '-B', $BuildDirectory, '-G', 'Ninja',
    "-DCMAKE_BUILD_TYPE=$Configuration", "-DCMAKE_MAKE_PROGRAM=$ninja",
    "-DIMAGEQUANT_CARGO=$CargoExecutable", '-DUICREATOR_WINDOWS_ARCH=x64',
    '-DBUILD_TESTING=ON', '-DUICREATOR_TEST_LVGL_VERSIONS=OFF',
    "-DUICREATOR_PREBUILT_PROJECT_TOOL_DIR=$helper", "-DCMAKE_RUNTIME_OUTPUT_DIRECTORY=$BuildDirectory/bin")
& $cmake @configure
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
$targets = if ($DependenciesOnly) { @('UICreatorImageConversion', 'UICreatorFontConversion', 'UICreatorLanguageModels') }
           elseif ($TargetNames.Count) { $TargetNames }
           else { @('UICreator', 'UICreatorCodeGen', 'LVGLCompiler') + $AdditionalTargets }
& $cmake --build $BuildDirectory --parallel $Jobs --target @targets
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
if ($DependenciesOnly) { Write-Output 'Editor dependencies are built.'; exit 0 }
if ($NoStage) { Write-Output 'Requested editor targets are built.'; exit 0 }
$crt = ''
if ($env:VCToolsRedistDir) {
    $crtDirectory = Get-ChildItem -LiteralPath (Join-Path $env:VCToolsRedistDir 'x64') -Directory -Filter 'Microsoft.VC*.CRT' | Select-Object -First 1
    if ($crtDirectory) { $crt = $crtDirectory.FullName }
}
$stage = @((Join-Path $PSScriptRoot 'Stage.py'), '--source', $creatorRoot, '--build', $BuildDirectory,
    '--runtime', $RuntimeDirectory)
if ($crt) { $stage += @('--crt', $crt) }
& python @stage
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
Write-Output "LVGL UI Creator is ready at $RuntimeDirectory/UICreator.exe"
