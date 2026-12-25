# SPDX-License-Identifier: GPL-3.0-or-later
# Read-only report for the daily review. No participant names or credentials in the output.
[CmdletBinding()]
param([Parameter(Mandatory)][ValidatePattern('^[a-z0-9]{20}$')][string]$Project)
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
$folder = Join-Path $env:LOCALAPPDATA "ImperivmWarclans\$Project"
$key = [IO.File]::ReadAllText((Join-Path $folder 'lectura-privada.txt')).Trim()
if ($key -cnotmatch '^[0-9a-f]{64}$') { throw 'Invalid read credential' }
try {
    $data = Invoke-RestMethod -Uri "https://$Project.supabase.co/functions/v1/liga-telemetry" -Method Post -Body '{}' -ContentType 'application/json' -Headers @{ Authorization = 'Bearer ' + $key } -MaximumRedirection 0 -TimeoutSec 30
} catch {
    throw 'The dashboard could not be read. Check the connection and local access.'
} finally { $key = $null }
if (!$data.generated -or $null -eq $data.last24h -or $null -eq $data.cases) { throw 'Incomplete report' }
$end = ([DateTimeOffset]$data.generated).ToUniversalTime()
$start = $end.AddHours(-24)
$cases = @($data.cases | Where-Object { ([DateTimeOffset]$_.last_seen) -ge $start })
$items = foreach ($case in $cases) {
    $denials = @($case.reports | Where-Object { $_.refusal } | Select-Object role,seat,refusal,target,state,retries,clock)
    [ordered]@{
        case = $case.ref
        version = $case.version
        build = $case.build
        mode = $case.mode
        lastSeen = ([DateTimeOffset]$case.last_seen).ToUniversalTime().ToString('o')
        flags = $case.flags
        tick = $case.tick
        paired = $case.paired
        reports = $case.observations
        delta = $case.delta
        exception = $case.exception
        denials = $denials
    }
}
[ordered]@{
    fromUtc = $start.ToString('o')
    toUtc = $end.ToString('o')
    totals = @($data.last24h)
    alerts = @($data.alerts)
    recentLimitReached = $cases.Count -ge 100
    cases = @($items)
} | ConvertTo-Json -Depth 9 -Compress
