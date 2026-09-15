# SPDX-License-Identifier: GPL-2.0-or-later
# With no Firmware argument, only read the installed radio version.
[CmdletBinding()]
param(
    [string]$Firmware,
    [switch]$SelfTest,
    [switch]$Status,
    [switch]$Diagnostic,
    [switch]$ResetRadio
)
$ErrorActionPreference = 'Stop'
if (([int][bool]$Firmware + [int]$SelfTest.IsPresent + [int]$Status.IsPresent + [int]$Diagnostic.IsPresent + [int]$ResetRadio.IsPresent) -gt 1) { throw 'Choose only one of -Firmware, -SelfTest, -Status, -Diagnostic or -ResetRadio.' }
$compiler = Join-Path $env:WINDIR 'Microsoft.NET\Framework64\v4.0.30319\csc.exe'
if (-not (Test-Path -LiteralPath $compiler)) {
    $compiler = Join-Path $env:WINDIR 'Microsoft.NET\Framework\v4.0.30319\csc.exe'
}
if (-not (Test-Path -LiteralPath $compiler)) { throw 'The Windows .NET Framework C# compiler is required.' }
$source = Join-Path $PSScriptRoot 'KeychronRadioUpdate.cs'
$work = Join-Path ([IO.Path]::GetTempPath()) ('keychron-radio-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $work | Out-Null
try {
    $executable = Join-Path $work 'KeychronRadioUpdate.exe'
    & $compiler /nologo /optimize+ "/out:$executable" $source
    if ($LASTEXITCODE -ne 0) { throw 'Compiling the radio diagnostic failed.' }
    if ($SelfTest) { & $executable --self-test }
    elseif ($Status) { & $executable --status }
    elseif ($Diagnostic) { & $executable --diagnostic }
    elseif ($ResetRadio) { & $executable --reset-radio }
    elseif ($Firmware) { & $executable --flash (Resolve-Path -LiteralPath $Firmware).ProviderPath }
    else { & $executable }
    $result = $LASTEXITCODE
} finally {
    # Only remove this invocation's generated executable and private temp folder.
    if (Test-Path -LiteralPath $executable) { Remove-Item -LiteralPath $executable }
    Remove-Item -LiteralPath $work
}
exit $result
