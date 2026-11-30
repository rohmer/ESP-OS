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
    [switch]$Offline,
    [string[]]$TargetNames = @(),
    [string[]]$AdditionalTargets = @()
)
$ErrorActionPreference = 'Stop'
$creatorRoot = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..')).Path
$firmwareRoot = (Resolve-Path -LiteralPath (Join-Path $creatorRoot '../..')).Path
if (-not $BuildDirectory) { $BuildDirectory = Join-Path $firmwareRoot 'build/ui-creator-github' }
if (-not $RuntimeDirectory) { $RuntimeDirectory = Join-Path $PSScriptRoot 'runtime/windows-x64' }
$BuildDirectory = [IO.Path]::GetFullPath($BuildDirectory)
$RuntimeDirectory = [IO.Path]::GetFullPath($RuntimeDirectory)
if ($BuildDirectory -eq $creatorRoot -or $RuntimeDirectory -eq $creatorRoot -or $BuildDirectory -eq $RuntimeDirectory) {
    throw 'Choose build and runtime subdirectories; do not use the source directory itself.'
}
$cachedToolset = ''
$nativeCache = Join-Path $BuildDirectory 'native/CMakeCache.txt'
if (Test-Path -LiteralPath $nativeCache) {
    foreach ($cacheLine in Get-Content -LiteralPath $nativeCache) {
        if ($cacheLine -match '^CMAKE_CXX_COMPILER:FILEPATH=.*[/\\]MSVC[/\\](\d+\.\d+)\.') { $cachedToolset = $Matches[1]; break }
    }
}
$currentToolset = if ($env:VCToolsVersion -match '^(\d+\.\d+)\.') { $Matches[1] } else { '' }
if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue) -or $env:VSCMD_ARG_TGT_ARCH -ne 'x64' -or ($cachedToolset -and $cachedToolset -ne $currentToolset)) {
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
    if ($cachedToolset) { $setupCommand = 'call "{0}" -arch=x64 -host_arch=x64 -vcvars_ver={1} >nul && set' -f $devCommand, $cachedToolset }
    $environmentLines = & $env:ComSpec /d /c $setupCommand
    if ($LASTEXITCODE -ne 0) { throw 'Visual Studio could not initialize its x64 environment.' }
    foreach ($line in $environmentLines) {
        if ($line -match '^([^=]+)=(.*)$') { [Environment]::SetEnvironmentVariable($Matches[1], $Matches[2], 'Process') }
    }
}
if (-not $CargoExecutable -and -not $CargoHome -and -not (Get-Command cargo.exe -ErrorAction SilentlyContinue)) {
    foreach ($cacheRoot in @((Join-Path $firmwareRoot '../.cache'), (Join-Path $firmwareRoot '.cache'))) {
        $privateCargo = Join-Path $cacheRoot 'ui-creator-cargo/bin/cargo.exe'
        if (Test-Path -LiteralPath $privateCargo) {
            $CargoExecutable = [IO.Path]::GetFullPath($privateCargo)
            $CargoHome = [IO.Path]::GetFullPath((Join-Path $cacheRoot 'ui-creator-cargo'))
            if (-not $RustupHome -and (Test-Path -LiteralPath (Join-Path $cacheRoot 'ui-creator-rustup'))) {
                $RustupHome = [IO.Path]::GetFullPath((Join-Path $cacheRoot 'ui-creator-rustup'))
            }
            break
        }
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
$python = (Get-Command python.exe -ErrorAction Stop).Source
$sourceArguments = @((Join-Path $PSScriptRoot 'Source.py'), '--firmware-root', $firmwareRoot)
$sourceArguments += if ($Offline) { '--offline' } else { '--update' }
$sourceJson = & $python @sourceArguments
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
$upstream = ($sourceJson -join "`n") | ConvertFrom-Json
Write-Output "UI Designer source: $($upstream.repository) [$($upstream.branch)] $($upstream.revision)"
$dependencyArguments = @((Join-Path $upstream.root 'Integrations/AdvancedKeyboard/dependency.py'), '--project-root', $upstream.root, '--kind', 'creator')
$dependencyArguments += if ($Offline) { '--check' } else { '--init' }
& $python @dependencyArguments
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
$crt = ''
if ($env:VCToolsRedistDir) {
    $crtRoot = if ($Configuration -eq 'Debug') { Join-Path $env:VCToolsRedistDir 'debug_nonredist/x64' } else { Join-Path $env:VCToolsRedistDir 'x64' }
    if (Test-Path -LiteralPath $crtRoot) {
        $crtDirectory = Get-ChildItem -LiteralPath $crtRoot -Directory -Filter 'Microsoft.VC*.CRT' | Select-Object -First 1
        if (-not $crtDirectory -and $Configuration -eq 'Debug') { $crtDirectory = Get-ChildItem -LiteralPath $crtRoot -Directory -Filter 'Microsoft.VC*.DebugCRT' | Select-Object -First 1 }
        if ($crtDirectory) { $crt = $crtDirectory.FullName }
    }
}
$requestedTargets = @($TargetNames) + @($AdditionalTargets)
$requestedTargets = @($requestedTargets | Where-Object { $_ } | Select-Object -Unique)
$stageEnabled = if ($NoStage -or $DependenciesOnly) { 'OFF' } else { 'ON' }
$offlineEnabled = if ($Offline) { 'ON' } else { 'OFF' }
$dependenciesEnabled = if ($DependenciesOnly) { 'ON' } else { 'OFF' }
$configure = @('-S', $PSScriptRoot, '-B', $BuildDirectory, '-G', 'Ninja',
    "-DCMAKE_BUILD_TYPE=$Configuration", "-DCMAKE_MAKE_PROGRAM=$ninja",
    "-DIMAGEQUANT_CARGO=$CargoExecutable", "-DPython3_EXECUTABLE=$python", '-DBUILD_TESTING=ON', '-DESPOS_UI_EXPORT_ADAPTER=ON',
    "-DESPOS_UI_RUNTIME_DIRECTORY=$RuntimeDirectory", "-DESPOS_UI_CRT_DIRECTORY=$crt",
    "-DESPOS_UI_BUILD_JOBS=$Jobs", "-DESPOS_UI_OFFLINE=$offlineEnabled", "-DESPOS_UI_STAGE_RUNTIME=$stageEnabled",
    "-DESPOS_UI_DEPENDENCIES_ONLY=$dependenciesEnabled", "-DESPOS_UI_ADDITIONAL_TARGETS=$($requestedTargets -join ';')")
& $cmake @configure
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $cmake --build $BuildDirectory --parallel $Jobs --target ESPOSUIDesignerBundle
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
if ($DependenciesOnly) { Write-Output 'Editor dependencies are built.'; exit 0 }
if ($NoStage) { Write-Output 'Requested editor targets are built.'; exit 0 }
Write-Output "LVGL UI Creator is ready at $RuntimeDirectory/UICreator.exe"
