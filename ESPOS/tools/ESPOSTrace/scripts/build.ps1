param(
    [string]$BuildDirectory = '',
    [string]$LvglDirectory = '',
    [ValidateSet('Release', 'Debug')][string]$Configuration = 'Release',
    [ValidateRange(1, 64)][int]$Jobs = 4,
    [switch]$CoreOnly,
    [switch]$SkipTests
)
$ErrorActionPreference = 'Stop'
$toolRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$firmwareRoot = (Resolve-Path (Join-Path $toolRoot '../..')).Path
if (-not $BuildDirectory) { $BuildDirectory = Join-Path $firmwareRoot 'build/espos-trace' }
$BuildDirectory = [IO.Path]::GetFullPath($BuildDirectory)
if ($BuildDirectory -eq $toolRoot) { throw 'Choose a build directory outside the source directory.' }

if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue) -or $env:VSCMD_ARG_TGT_ARCH -ne 'x64') {
    $installerRoots = @(
        (Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer'),
        (Join-Path $env:ProgramFiles 'Microsoft Visual Studio/Installer')
    )
    $visualStudio = ''
    foreach ($installer in $installerRoots) {
        $vswhere = Join-Path $installer 'vswhere.exe'
        if (Test-Path -LiteralPath $vswhere) {
            $visualStudio = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
            if ($visualStudio) { break }
        }
    }
    if (-not $visualStudio) {
        foreach ($edition in @('Community', 'Professional', 'Enterprise', 'BuildTools')) {
            foreach ($version in @('18', '2022', '2019')) {
                $candidate = Join-Path $env:ProgramFiles "Microsoft Visual Studio/$version/$edition"
                if (Test-Path -LiteralPath (Join-Path $candidate 'Common7/Tools/VsDevCmd.bat')) {
                    $visualStudio = $candidate
                    break
                }
            }
            if ($visualStudio) { break }
        }
    }
    if (-not $visualStudio) { throw 'Install Visual Studio C++ desktop tools, or run from an x64 Native Tools terminal.' }
    $devCommand = Join-Path $visualStudio 'Common7/Tools/VsDevCmd.bat'
    $setupCommand = 'call "{0}" -arch=x64 -host_arch=x64 >nul && set' -f $devCommand
    $environmentLines = & $env:ComSpec /d /c $setupCommand
    if ($LASTEXITCODE -ne 0) { throw 'Visual Studio could not initialize the x64 compiler environment.' }
    foreach ($line in $environmentLines) {
        if ($line -match '^([^=]+)=(.*)$') {
            [Environment]::SetEnvironmentVariable($Matches[1], $Matches[2], 'Process')
        }
    }
}

$cmakeCommand = Get-Command cmake.exe -ErrorAction SilentlyContinue
if (-not $cmakeCommand) { throw 'CMake 3.24 or later must be installed and available on PATH.' }
$cmake = $cmakeCommand.Source
$ninjaCommand = Get-Command ninja.exe -ErrorAction SilentlyContinue
if (-not $ninjaCommand -and $env:VSINSTALLDIR) {
    $bundledNinja = Join-Path $env:VSINSTALLDIR 'Common7/IDE/CommonExtensions/Microsoft/CMake/Ninja/ninja.exe'
    if (Test-Path -LiteralPath $bundledNinja) { $ninjaCommand = Get-Item -LiteralPath $bundledNinja }
}
if (-not $ninjaCommand) { throw 'Install Ninja or add it to PATH.' }
$ninjaPath = if ($ninjaCommand -is [IO.FileInfo]) { $ninjaCommand.FullName } else { $ninjaCommand.Source }
$ui = if ($CoreOnly) { 'OFF' } else { 'ON' }
$arguments = @('-S', $toolRoot, '-B', $BuildDirectory, '-G', 'Ninja',
    "-DCMAKE_MAKE_PROGRAM=$ninjaPath", "-DCMAKE_BUILD_TYPE=$Configuration",
    "-DESPOS_TRACE_BUILD_UI=$ui", '-DBUILD_TESTING=ON')
if ($LvglDirectory) { $arguments += "-DESPOS_TRACE_LVGL_DIR=$((Resolve-Path -LiteralPath $LvglDirectory).Path)" }
& $cmake @arguments
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $cmake --build $BuildDirectory --parallel $Jobs
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
if (-not $SkipTests) {
    $ctest = Join-Path (Split-Path $cmake -Parent) 'ctest.exe'
    & $ctest --test-dir $BuildDirectory --output-on-failure
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}
Write-Host "Built ESP-OS Trace in $BuildDirectory"
