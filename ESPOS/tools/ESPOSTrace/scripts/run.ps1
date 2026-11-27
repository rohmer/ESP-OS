[CmdletBinding(PositionalBinding = $false)]
param(
    [string]$BuildDirectory = '',
    [Parameter(ValueFromRemainingArguments = $true)][string[]]$AppArguments
)
$ErrorActionPreference = 'Stop'
if (-not $BuildDirectory) { $BuildDirectory = Join-Path $PSScriptRoot '../../../build/espos-trace' }
$application = Join-Path $BuildDirectory 'bin/ESPOSTrace.exe'
if (-not (Test-Path -LiteralPath $application)) {
    & (Join-Path $PSScriptRoot 'build.ps1') -BuildDirectory $BuildDirectory
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}
& $application @AppArguments | Out-Host
exit $LASTEXITCODE
