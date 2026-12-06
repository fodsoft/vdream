# SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
# SPDX-License-Identifier: GPL-3.0+

# Usage: report-errors.ps1 <build log>
# Turns the compiler and linker errors of a build log into annotations, which the page of the run shows
# without opening the log (a long log hides them far above its last line).
param([Parameter(Mandatory = $true)][string]$Log)

$pattern = 'error C\d+|error LNK\d+|: (fatal )?error[: ]|CMake Error|MSB\d+: .*error|FAILED:'
$lines = Get-Content -LiteralPath $Log |
	Where-Object { $_ -match $pattern } |
	ForEach-Object { $_.Trim() } |
	Select-Object -Unique -First 12

foreach ($line in $lines)
{
	$text = $line.Replace('%', '%25').Replace("`r", '%0D').Replace("`n", '%0A')
	Write-Host "::error::$text"
}
if (-not $lines)
{
	Write-Host "::error::The build failed without an error line in its log (see the step output)."
}
