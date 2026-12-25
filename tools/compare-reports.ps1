# SPDX-License-Identifier: GPL-3.0-or-later
<#
.SYNOPSIS
Compare local Liga Steam report ZIPs by match and original turn.
.EXAMPLE
.\tools\compare-reports.ps1 -Path first.zip,second.zip
.EXAMPLE
.\tools\compare-reports.ps1 -Path first.zip,second.zip -MoveTick 8069
.PARAMETER Path
Up to 64 local ZIP files, in report order. Each archive can contain up to 256
entries and occupy up to 384 MiB. Only diagnosis.json (256 KiB) or the legacy
rejoin/turns.txt (16 KiB) is read by default. No files are extracted or sent anywhere.
.PARAMETER MoveTick
Read only rejoin/moves.txt (up to 16 MiB per archive). Summarize the retained
events at this tick and compare each matching trace to the first report.
.DESCRIPTION
Report numbers follow the input order. Seats start at zero. The origin observed
the problem and the sender relayed it. Neither identifies who caused it.
Legacy summaries only describe the last cancellation and may be from an earlier
session. Other reasons are numbered by exact text without displaying private data.
#>
[CmdletBinding()]
param([Parameter(Mandatory, Position=0)][ValidateCount(1,64)][string[]] $Path,
      [ValidateRange(0,2147483647)][int] $MoveTick)

Set-StrictMode -Version 1
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.IO.Compression

function Read-ReportText($Zip, $Name, $Limit) {
    $items = @($Zip.Entries | Where-Object { $_.FullName.Replace('\','/') -ceq $Name })
    if (!$items.Count) { return }
    if ($items.Count -ne 1 -or $items[0].Length -gt $Limit) { throw 'Invalid entry' }
    $stream = $items[0].Open()
    try {
        # Enforce the limit on the stream as well as the declared size.
        $bytes = [byte[]]::new($items[0].Length + 1)
        $n = 0
        while ($n -lt $bytes.Length) {
            $read = $stream.Read($bytes, $n, $bytes.Length - $n)
            if (!$read) { break }
            $n += $read
        }
        if ($n -ne $items[0].Length) { throw 'Invalid size' }
        [Text.UTF8Encoding]::new($false,$true).GetString($bytes,0,$n)
    } finally { $stream.Dispose() }
}

function Read-MovementTick($Zip, $Tick) {
    $text = Read-ReportText $Zip 'rejoin/moves.txt' 16MB
    if (!$text) { return }
    $key = ''
    $first = ($text -split '\r?\n',2)[0]
    if ($first -cmatch '^# Match ([1-9][0-9]{0,18}), generation ([0-9]{1,10}), original tick ([0-9]{1,10}), local seat [0-7](?:, local exit after defeat)?$') {
        $key = "turns/$($Matches[1])/$($Matches[2])/$($Matches[3])"
    } elseif ($first -cmatch '^# Match ([1-9][0-9]{0,18}), native desync at tick ([0-9]{1,10})$') {
        $key = "native/$($Matches[1])/$($Matches[2])"
    }
    $rows = [Collections.Generic.List[string]]::new()
    $counts = @{ M=0; R=0 }
    $reader = [IO.StringReader]::new($text)
    try {
        while ($null -ne ($line = $reader.ReadLine())) {
            if (!$line.StartsWith("$Tick ", [StringComparison]::Ordinal)) { continue }
            if ($line -cnotmatch '^[0-9]{1,10} ([MRSCPTD]) [0-9]{1,5} [0-9a-f]{8} [0-9]{1,10} [0-9]{1,10} [0-9a-f]{8} [0-9a-f]{8}$') {
                throw 'Invalid movement record'
            }
            $kind = $Matches[1]
            if ($counts.ContainsKey($kind)) { ++$counts[$kind] }
            if ($rows.Count -ge 131072) { throw 'Too many events' }
            $rows.Add($line)
        }
    } finally { $reader.Dispose() }
    [pscustomobject]@{ Key=$key; Rows=$rows; Moves=$counts.M; Removed=$counts.R }
}

$movement = $PSBoundParameters.ContainsKey('MoveTick')
function Read-ReportIncidents($File) {
    $stream = [IO.File]::OpenRead((Get-Item -LiteralPath $File).FullName)
    try {
        if ($stream.Length -gt 384MB) { throw 'Oversized archive' }
        $zip = [IO.Compression.ZipArchive]::new($stream, [IO.Compression.ZipArchiveMode]::Read)
        try {
            if ($zip.Entries.Count -gt 256) { throw 'Too many entries' }
            if ($movement) { return Read-MovementTick $zip $MoveTick }
            $json = Read-ReportText $zip 'diagnosis.json' 256KB
            if ($null -ne $json) {
                $doc = ConvertFrom-Json -InputObject $json
                if ($doc.schema -ne 1 -or $doc.incidents -isnot [array] -or $doc.incidents.Count -gt 128) {
                    throw 'Unknown schema'
                }
                if ($doc.unlinked_cancellation) {
                    Write-Warning "Report $id includes a separate cancellation with no matching log. Its date is unconfirmed."
                    $doc.unlinked_cancellation
                }
                return $doc.incidents
            }
            $text = Read-ReportText $zip 'rejoin/turns.txt' 16KB
            if (!$text) { return }
            $old = @{kind='turns'; source='rejoin/turns.txt'}
            foreach ($line in $text.Split([char]10)) {
                switch -Regex ($line.TrimEnd([char]13)) {
                    '^Match start \(ms\): ([0-9]+)$' { $old.match_ms = $Matches[1] }
                    '^Original tick: ([0-9]+)$'      { $old.tick = $Matches[1] }
                    '^Local tick: ([0-9]+)$'         { $old.local_tick = $Matches[1] }
                    '^Reload generation: ([0-9]+)$'  { $old.generation = $Matches[1] }
                    '^Reason: (.+)$'                 { $old.reason = $Matches[1] }
                    '^(Local|Origin|Sender): seat ([0-7])\b' { $old[$Matches[1] + '_seat'] = $Matches[2] }
                }
            }
            [pscustomobject]$old
        } finally { $zip.Dispose() }
    } finally { $stream.Dispose() }
}

if ($movement) {
    $baseline = $null
    for ($i = 0; $i -lt $Path.Count; ++$i) {
        $id = $i + 1
        try { $trace = Read-ReportIncidents $Path[$i] }
        catch { Write-Warning "Report $id has an invalid or oversized trace."; continue }
        if (!$trace -or !$trace.Rows.Count) { "Report $id has no retained events at tick $MoveTick."; continue }
        $timers = $trace.Rows.Count - $trace.Moves - $trace.Removed
        "Report $id  tick $MoveTick  moves $($trace.Moves)  removals $($trace.Removed)  timers $timers"
        if (!$trace.Key) { '  No match identifier in trace. Skipping comparison.'; continue }
        if (!$baseline) { $baseline = $trace; $baseId = $id; continue }
        if ($trace.Key -cne $baseline.Key) { '  Different match, reload or failure tick. Skipping comparison.'; continue }
        $n = [Math]::Min($baseline.Rows.Count, $trace.Rows.Count)
        $j = 0
        while ($j -lt $n -and $baseline.Rows[$j] -ceq $trace.Rows[$j]) { ++$j }
        if ($j -eq $n -and $baseline.Rows.Count -eq $trace.Rows.Count) { "  Same retained events as report $baseId."; continue }
        "  First different retained event $($j + 1) (tick, kind, handle, class, x/id, y/time, caller, fingerprint)"
        if ($j) { "  Previous  $($baseline.Rows[$j - 1])" }
        $a = if ($j -lt $baseline.Rows.Count) { $baseline.Rows[$j] } else { 'end of trace for this tick' }
        $b = if ($j -lt $trace.Rows.Count) { $trace.Rows[$j] } else { 'end of trace for this tick' }
        "  Report $baseId  $a"
        "  Report $id  $b"
    }
    return
}

# Only return allowlisted scalars. Never echo log text, file paths or parser errors.
function Get-Field($Value, $Pattern) {
    if ($Value -is [string] -or $Value -is [int] -or $Value -is [long]) {
        if ("$Value" -cmatch "\A(?:$Pattern)\z") { return "$Value" }
    }
    '-'
}

$unknown = [Collections.Generic.Dictionary[string,int]]::new()
function Get-Reason($Value) {
    if ($Value -isnot [string] -or !$Value) { return '-' }
    $counter = '(?:slots|threads|pathfinder|exploration|scriptstate|netcmds|extra|ai|turn size|players|speed|clock)'
    $mismatch = "state mismatch on tick [0-9]{1,10} in $counter(?:, $counter){0,11} \(seats [0-7] and [0-7](?:, netcmds [0-9]{1,10} and [0-9]{1,10})?\)"
    if ($Value -cmatch "\A(?:$mismatch|turn timeout|receive backlog|local input backlog|Steam room unavailable)\z") { return $Value }
    if (!$unknown.ContainsKey($Value)) { $unknown[$Value] = $unknown.Count + 1 }
    "other#$($unknown[$Value])"
}

$events = for ($i = 0; $i -lt $Path.Count; ++$i) {
    $id = $i + 1
    try { $records = @(Read-ReportIncidents $Path[$i]) }
    catch { Write-Warning "Report $id could not be read. Check the ZIP, format and size limits."; continue }
    if (!$records.Count) { Write-Warning "Report $id has no incident summary."; continue }
    foreach ($r in $records) {
        $source = Get-Field $r.source 'logs[\\/]imperivm-mod(?:\.[1-4]|\.crashed(?:\.1)?)?\.log|rejoin[\\/](?:turns|desync)\.txt|game[\\/](?:vx\.log|desync\.txt)'
        $line = Get-Field $r.line '[1-9][0-9]{0,8}'
        if ($source -ne '-' -and $line -ne '-') { $source += ":$line" }
        [pscustomobject]@{
            Report = $id
            Source = $source
            Match = Get-Field $r.match_ms '[1-9][0-9]{0,14}'
            Tick = Get-Field $r.tick '[0-9]{1,10}'
            Generation = Get-Field $r.generation '[0-9]{1,10}'
            Kind = Get-Field $r.kind 'turns|desync|isolated|lag|exception|hang|error|unclean'
            Local = Get-Field $r.local_seat '[0-7]'
            LocalTick = Get-Field $r.local_tick '[0-9]{1,10}'
            Origin = Get-Field $r.origin_seat '[0-7]'
            Sender = Get-Field $r.sender_seat '[0-7]'
            Version = Get-Field $r.version '[0-9]{1,4}\.[0-9]{1,4}\.[0-9]{1,4}'
            Build = Get-Field $r.build '[0-9a-fA-F]{12}'
            Reason = Get-Reason $r.reason
        }
    }
}

'Report numbers follow input order. Seats start at 0. Origin identifies the observer. It does not establish fault.'
'Missing values are shown as -. A legacy summary may refer to a previous session.'
function Show-ReportRow($Row) {
    "  Report $($Row.Report)  $($Row.Kind)  seat $($Row.Local)  local tick $($Row.LocalTick)  origin $($Row.Origin)  sender $($Row.Sender)  generation $($Row.Generation)  version $($Row.Version)  build $($Row.Build)"
    "    Reason  $($Row.Reason)    Source  $($Row.Source)"
}
foreach ($m in ($events | Group-Object Match | Sort-Object Name -Descending)) {
    $ticks = @($m.Group | Where-Object { $_.Match -ne '-' -and $_.Tick -ne '-' } | Group-Object Tick)
    if ($ticks.Count -gt 1) { Write-Warning "Match $($m.Name) includes several original ticks. They are listed separately." }
    foreach ($t in $ticks) {
        $reports = @($t.Group.Report | Sort-Object -Unique)
        "Match $($m.Name)  original tick $($t.Name)  reports $($reports.Count)/$($Path.Count)"
        foreach ($row in $t.Group) { Show-ReportRow $row }
        if ($reports.Count -lt 2) { '  No second report for this match and tick.' }
        foreach ($field in 'Generation','Version','Build','Kind','Origin','Reason') {
            $values = @($t.Group.$field | Where-Object { $_ -ne '-' } | Sort-Object -Unique)
            if ($values.Count -gt 1) { Write-Warning "$field differs. Check the original records before linking these incidents." }
        }
        $seats = @($t.Group.Local | Where-Object { $_ -ne '-' } | Sort-Object -Unique)
        if ($seats.Count -lt $reports.Count) { Write-Warning 'Distinct local seats could not be confirmed for all reports.' }
    }
    foreach ($row in $m.Group) {
        if ($row.Match -eq '-' -or $row.Tick -eq '-') {
            "Unlinked incident  match $($row.Match)  original tick $($row.Tick)"
            Show-ReportRow $row
        }
    }
}
