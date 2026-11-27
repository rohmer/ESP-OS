param([Parameter(ValueFromRemainingArguments=$true)][string[]]$EditorArguments)
$ErrorActionPreference = 'Stop'
$creatorRoot = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..')).Path
$runtime = Join-Path $PSScriptRoot 'runtime/windows-x64'
$executable = Join-Path $runtime 'UICreator.exe'
if (-not (Test-Path -LiteralPath $executable)) { throw 'Build the bundled editor with ESPOSBundle/Build.ps1 first.' }
Push-Location -LiteralPath $runtime
try {
    & $executable @EditorArguments
    $editorExitCode = $LASTEXITCODE
}
finally { Pop-Location }
exit $editorExitCode
