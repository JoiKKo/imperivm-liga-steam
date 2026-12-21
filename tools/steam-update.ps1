# SPDX-License-Identifier: GPL-3.0-or-later
# Build the two assets of a Steam League update locally. The output folder must be new.
# .\tools\steam-update.ps1 -Dll .\build\winmm.dll -Out .\update -Notes "Cambios en la niebla"
[CmdletBinding()]
param(
    [Parameter(Mandatory)][ValidateNotNullOrEmpty()][string] $Dll,
    [Parameter(Mandatory)][ValidateNotNullOrEmpty()][string] $Out,
    [Parameter(Mandatory)][ValidateNotNullOrEmpty()][string] $Notes
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.IO.Compression

function ConvertTo-UpdateHex([byte[]] $Bytes) {
    return [BitConverter]::ToString($Bytes).Replace('-', '').ToLowerInvariant()
}

function Write-UpdateAsset([string] $Path, [byte[]] $Bytes) {
    $stream = [IO.File]::Open($Path, [IO.FileMode]::CreateNew, [IO.FileAccess]::Write, [IO.FileShare]::None)
    try { $stream.Write($Bytes, 0, $Bytes.Length) }
    finally { $stream.Dispose() }
}

$versionHeader = Get-Content -LiteralPath (Join-Path $PSScriptRoot '..\src\core\version_info.h') -Raw -Encoding UTF8
if ($versionHeader -cnotmatch '(?m)^\s*#define IMPERIVM_VERSION_TEXT "((?:0|[1-9][0-9]{0,3})(?:\.(?:0|[1-9][0-9]{0,3})){2})"\s*$') {
    throw 'Missing or invalid IMPERIVM_VERSION_TEXT in version_info.h'
}
$version = $Matches[1]
if ($versionHeader -cnotmatch '(?m)^\s*#define IMPERIVM_VERSION_NUMBER ([0-9]+,\s*[0-9]+,\s*[0-9]+,\s*0)\s*$' -or
    (($Matches[1] -replace '\s','') -replace ',','.') -cne "$version.0") {
    throw 'Inconsistent IMPERIVM_VERSION_NUMBER in version_info.h'
}
$header = Get-Content -LiteralPath (Join-Path $PSScriptRoot '..\src\mods\steamupdate.h') -Raw -Encoding UTF8
if ($header -cnotmatch '(?m)^\s*inline constexpr char kReleaseTag\[\] = "imperivm-liga-steam/" IMPERIVM_VERSION_TEXT;\s*$') {
    throw 'Missing or invalid kReleaseTag in steamupdate.h'
}
if ($header -cnotmatch '(?m)^\s*inline constexpr char kPublicKeyHex\[\] = "([0-9a-f]{128})";\s*$') {
    throw 'Missing or invalid kPublicKeyHex in steamupdate.h'
}
$publicHex = $Matches[1]
$utf8 = [Text.UTF8Encoding]::new($false, $true)
$Notes = $Notes.Replace("`r`n", "`n").Replace("`r", "`n").TrimEnd([char]10)
if ([string]::IsNullOrWhiteSpace($Notes) -or $Notes.IndexOf([char]0) -ge 0 -or $utf8.GetByteCount($Notes) -gt 8192) {
    throw 'Expected release notes of 1 to 8192 UTF-8 bytes without NUL'
}
if (Test-Path -LiteralPath $Out) { throw 'Choose a new output directory' }
$file = Get-Item -LiteralPath $Dll
if ($file -isnot [IO.FileInfo] -or !$file.Length -or $file.Length -ge 128MB) {
    throw 'Expected a non-empty DLL file smaller than 128 MiB'
}
$metadata = [Diagnostics.FileVersionInfo]::GetVersionInfo($file.FullName)
if ($metadata.FileVersion -cne $version -or $metadata.ProductVersion -cne $version -or
    "$($metadata.FileMajorPart).$($metadata.FileMinorPart).$($metadata.FileBuildPart).$($metadata.FilePrivatePart)" -cne "$version.0" -or
    "$($metadata.ProductMajorPart).$($metadata.ProductMinorPart).$($metadata.ProductBuildPart).$($metadata.ProductPrivatePart)" -cne "$version.0") {
    throw "FileVersion and ProductVersion must both match Liga Steam $version"
}

$name = "imperivm-liga-steam-$version.zip"
$url = "https://github.com/JoiKKo/imperivm-liga-steam/releases/download/v$version/$name"
$dllBytes = [IO.File]::ReadAllBytes($file.FullName)
$image = [Text.Encoding]::ASCII.GetString($dllBytes)
if (!$image.StartsWith('MZ') -or !$image.Contains($publicHex) -or
    !$image.Contains('https://github.com/JoiKKo/imperivm-liga-steam/releases/latest/download/version.json') -or
    !$image.Contains("imperivm-liga-steam/$version`0")) {
    throw 'Build winmm.dll for the current Steam League release before signing'
}
$buffer = [IO.MemoryStream]::new()
$sha = [Security.Cryptography.SHA256]::Create()
try {
    $archive = [IO.Compression.ZipArchive]::new($buffer, [IO.Compression.ZipArchiveMode]::Create, $true)
    try {
        $stream = $archive.CreateEntry('winmm.dll', [IO.Compression.CompressionLevel]::Optimal).Open()
        try { $stream.Write($dllBytes, 0, $dllBytes.Length) }
        finally { $stream.Dispose() }
    } finally { $archive.Dispose() }

    $zip = $buffer.ToArray()
    if ($zip.Length -ge 128MB) { throw 'The ZIP must be smaller than 128 MiB' }
    $buffer.Position = 0
    $archive = [IO.Compression.ZipArchive]::new($buffer, [IO.Compression.ZipArchiveMode]::Read, $true)
    try {
        if ($archive.Entries.Count -ne 1 -or $archive.Entries[0].FullName -cne 'winmm.dll') { throw 'Unexpected ZIP contents' }
        $stream = $archive.Entries[0].Open()
        try { $packedHash = ConvertTo-UpdateHex ($sha.ComputeHash($stream)) }
        finally { $stream.Dispose() }
        if ($packedHash -cne (ConvertTo-UpdateHex ($sha.ComputeHash($dllBytes)))) { throw 'DLL verification failed' }
    } finally { $archive.Dispose() }

    $hash = ConvertTo-UpdateHex ($sha.ComputeHash($zip))
    $message = "imperivm-liga-steam`n$version`n$hash`n$($zip.Length)`n$url`n$Notes"
    $digest = $sha.ComputeHash($utf8.GetBytes($message))
} finally {
    $sha.Dispose()
    $buffer.Dispose()
}

# Verify against the public key embedded in the client. A BCRYPT_ECCPUBLIC_BLOB
# has the ECS1 magic, a 32-byte coordinate size and the big-endian X and Y.
$blob = [byte[]]::new(72)
[Text.Encoding]::ASCII.GetBytes('ECS1').CopyTo($blob, 0)
$blob[4] = 32
for ($i = 0; $i -lt 64; ++$i) { $blob[8 + $i] = [Convert]::ToByte($publicHex.Substring(2 * $i, 2), 16) }
$public = $key = $signer = $verifier = $null
try {
    $public = [Security.Cryptography.CngKey]::Import($blob, [Security.Cryptography.CngKeyBlobFormat]::EccPublicBlob)
    $verifier = [Security.Cryptography.ECDsaCng]::new($public)
    $key = [Security.Cryptography.CngKey]::Open('Imperivm.LigaSteam.Update.v1',
        [Security.Cryptography.CngProvider]::MicrosoftSoftwareKeyStorageProvider, [Security.Cryptography.CngKeyOpenOptions]::Silent)
    if ($key.KeySize -ne 256 -or $key.ExportPolicy -ne [Security.Cryptography.CngExportPolicies]::None) {
        throw 'Expected a non-exportable P-256 signing key'
    }
    $signer = [Security.Cryptography.ECDsaCng]::new($key)
    $signature = $signer.SignHash($digest)
    if ($signature.Length -ne 64 -or !$verifier.VerifyHash($digest, $signature)) {
        throw 'The local signing key does not match the Steam League client'
    }
} finally {
    foreach ($item in @($signer, $verifier, $key, $public)) {
        if ($null -ne $item) { $item.Dispose() }
    }
}

$manifest = [ordered]@{
    version = $version
    notes = $Notes
    zip = [ordered]@{ url = $url; bytes = $zip.Length; sha256 = $hash }
    signature = ConvertTo-UpdateHex $signature
}
$json = $utf8.GetBytes(($manifest | ConvertTo-Json -Depth 4 -Compress))
$folder = New-Item -Path $Out -ItemType Directory
Write-UpdateAsset (Join-Path $folder.FullName $name) $zip
Write-UpdateAsset (Join-Path $folder.FullName 'version.json') $json
Write-Output "Verified Steam League v$version ($($zip.Length) bytes) in $($folder.FullName)"
