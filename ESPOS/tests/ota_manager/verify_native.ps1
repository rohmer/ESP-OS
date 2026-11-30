$ErrorActionPreference = 'Stop'
$serviceWorkspace = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../../..'))
$serviceEnvironment = & $env:ComSpec /d /c 'call "C:\Program Files\Microsoft Visual Studio\18\Community\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64 -vcvars_ver=14.51 >nul && set'
if ($LASTEXITCODE -ne 0) { throw 'Visual Studio initialization failed' }
foreach ($serviceLine in $serviceEnvironment) { if ($serviceLine -match '^([^=]+)=(.*)$') { [Environment]::SetEnvironmentVariable($Matches[1], $Matches[2], 'Process') } }
$env:TEMP = Join-Path $serviceWorkspace '.t'
$env:TMP = $env:TEMP
foreach ($serviceName in @('runtime_settings', 'diagnostics', 'ota_manager')) {
    $serviceBuild = Join-Path $serviceWorkspace "build/services-platform-native/$serviceName"
    & 'E:/Program Files/CMake/bin/cmake.exe' -S (Join-Path $serviceWorkspace "ESPOS/tests/$serviceName") -B $serviceBuild -G Ninja -DCMAKE_MAKE_PROGRAM=C:/Espressif/tools/ninja/1.12.1/ninja.exe -DCMAKE_BUILD_TYPE=Release
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    & 'E:/Program Files/CMake/bin/cmake.exe' --build $serviceBuild --parallel 4
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    & 'E:/Program Files/CMake/bin/ctest.exe' --test-dir $serviceBuild --output-on-failure
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}
