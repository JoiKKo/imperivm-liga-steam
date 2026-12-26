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
$resolver = Join-Path $PSScriptRoot 'telemetry-symbols.ps1'
$symbols = foreach ($build in @($cases.build | Sort-Object -Unique)) {
    if ($build -cnotmatch '^[0-9a-f]{12}$' -or !(Test-Path -LiteralPath $resolver -PathType Leaf)) { continue }
    $offsets = foreach ($case in $cases) {
        if ($case.build -ne $build) { continue }
        foreach ($report in $case.reports) {
            if ($report.module -eq 2) { $report.offset }
            if (!$report.diag) { continue }
            foreach ($fault in (@($report.diag.faults) + @($report.diag.hang))) {
                if (!$fault) { continue }
                if ($fault.site[1] -eq 2) { $fault.site[2] }
                foreach ($frame in $fault.frames) { if ($frame[0] -eq 2) { $frame[1] } }
            }
        }
    }
    if ($offsets) {
        try { & $resolver -Build $build -Offsets $offsets -Directory (Join-Path $folder "symbols\$build") }
        catch { Write-Warning 'Local symbols unavailable for this build.' }
    }
}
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
        details = @($case.reports | Select-Object received,role,seat,flags,tick,generation,difference,load,gap,ping,fps,pauses,code,module,offset,sync,diag)
        truncated = $case.observations -gt @($case.reports).Count
    }
}
[ordered]@{
    fromUtc = $start.ToString('o')
    toUtc = $end.ToString('o')
    totals = @($data.last24h)
    alerts = @($data.alerts)
    patterns = @($data.patterns | Where-Object { $_ })
    symbols = @($symbols | Where-Object { $_ })
    recentLimitReached = @($data.cases).Count -ge 100
    cases = @($items)
} | ConvertTo-Json -Depth 15 -Compress
