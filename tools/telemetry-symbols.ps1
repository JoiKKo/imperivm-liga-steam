# SPDX-License-Identifier: GPL-3.0-or-later
# Resolve numeric proxy RVAs locally. No symbol server, game code or raw paths in the output.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][ValidatePattern('^[0-9a-f]{12}$')][string]$Build,
    [Parameter(Mandatory)][uint32[]]$Offsets,
    [string]$Directory = (Join-Path $PSScriptRoot "symbols\$Build")
)
$ErrorActionPreference = 'Stop'
$dll = Join-Path $Directory 'winmm.dll'
$pdb = Join-Path $Directory 'winmm.pdb'
if (!(Test-Path -LiteralPath $dll -PathType Leaf) -or !(Test-Path -LiteralPath $pdb -PathType Leaf)) { return }
if ((Get-FileHash -LiteralPath $dll -Algorithm SHA256).Hash.Substring(0,12) -ne $Build) { return }
$tool = Get-Command llvm-symbolizer.exe -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1 -ExpandProperty Source
if (!$tool) {
    $tool = Get-ChildItem -Path 'C:\BuildTools\VC\Tools\MSVC\*\bin\Hostx64\x64\llvm-symbolizer.exe' -File -ErrorAction SilentlyContinue |
        Sort-Object FullName -Descending | Select-Object -First 1 -ExpandProperty FullName
}
if (!$tool) { return }
$sites = @($Offsets | Where-Object { $_ -gt 0 -and $_ -lt 128MB } | Sort-Object -Unique | Select-Object -First 256)
if (!$sites.Count) { return }
$argList = @($sites | ForEach-Object { '0x{0:x}' -f $_ })
$urls = $env:DEBUGINFOD_URLS
$nt = $env:_NT_SYMBOL_PATH
try {
    $env:DEBUGINFOD_URLS = ''
    $env:_NT_SYMBOL_PATH = ''
    $json = & $tool --relative-address --basenames --no-inlines --output-style=JSON "--obj=$dll" @argList 2>$null
    if ($LASTEXITCODE -ne 0) { return }
    $decoded = @($json | ConvertFrom-Json | ForEach-Object { $_ })
    if ($decoded.Count -ne $sites.Count) { return }
    for ($i = 0; $i -lt $sites.Count; $i++) {
        $sym = $decoded[$i].Symbol[0]
        if (!$sym.FunctionName -or $sym.FunctionName -eq '??' -or !$sym.Line) { continue }
        $name = ($sym.FunctionName -split '\(')[0]
        if (!$name -or $name -match '[\\/]') { continue }
        [pscustomobject]@{
            build = $Build
            offset = $sites[$i]
            function = $name
            source = [IO.Path]::GetFileName($sym.FileName)
            line = $sym.Line
        }
    }
} finally {
    $env:DEBUGINFOD_URLS = $urls
    $env:_NT_SYMBOL_PATH = $nt
}
