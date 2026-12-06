#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
# SPDX-License-Identifier: GPL-3.0+

# Usage: report-errors.sh <build log>
# Turns the errors of a build log into annotations, which the page of the run shows without opening the log.
log=$1
found=0

while IFS= read -r line
do
	line=${line//'%'/'%25'}
	line=${line//$'\r'/}
	echo "::error::$line"
	found=1
done < <(grep -E "error:|fatal error|CMake Error|undefined reference|could not be found because|FAILED:" "$log" | sed 's/^[[:space:]]*//' | awk '!seen[$0]++' | head -n 12)
[ "$found" = 1 ] || echo "::error::The build failed without an error line in its log (see the step output)."
