param(
    [string]$BuildDirectory = '',
    [Parameter(ValueFromRemainingArguments = $true)][string[]]$AppArguments
)
$ErrorActionPreference = 'Stop'
$toolRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
if (-not $BuildDirectory) {
    $firmwareRoot = (Resolve-Path (Join-Path $toolRoot '../..')).Path
    $BuildDirectory = Join-Path $firmwareRoot 'build/project-creator'
}
$application = Join-Path $BuildDirectory 'bin/ESPOSProjectCreator.exe'
if (-not (Test-Path -LiteralPath $application)) {
    & (Join-Path $PSScriptRoot 'build.ps1') -BuildDirectory $BuildDirectory
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}
& $application @AppArguments
exit $LASTEXITCODE
