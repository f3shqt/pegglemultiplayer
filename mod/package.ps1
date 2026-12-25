<#
Makes PegglePvP.zip, the file to send to a friend, from the built files in mod\dist.
  .\package.ps1
  .\package.ps1 -WithBot        also the practice bot
  .\package.ps1 -WithDisplay    also PeggleDisplay.dll (copy it to dist first)
Stops without making a zip if a file is missing, damaged, not 32-bit or contains personal paths.
#>
param(
    [string]$Source = (Join-Path $PSScriptRoot 'dist'),
    [string]$OutDir = (Join-Path $PSScriptRoot 'dist'),
    [switch]$WithBot,
    [switch]$WithDisplay
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.IO.Compression

function Get-Sha256([byte[]]$Bytes) {
    $sha = [Security.Cryptography.SHA256]::Create()
    try { [BitConverter]::ToString($sha.ComputeHash($Bytes)) -replace '-' } finally { $sha.Dispose() }
}

# Returns what is wrong with a program file, or nothing.
function Get-ProgramProblem([byte[]]$Bytes, [bool]$IsDll) {
    if ($Bytes.Length -lt 512 -or $Bytes[0] -ne 0x4D -or $Bytes[1] -ne 0x5A) { return 'is damaged or not a program' }
    $pe = [BitConverter]::ToInt32($Bytes, 0x3C)
    if ($pe -lt 0x40 -or $pe + 24 -gt $Bytes.Length -or [BitConverter]::ToUInt32($Bytes, $pe) -ne 0x4550) { return 'is damaged' }
    if ([BitConverter]::ToUInt16($Bytes, $pe + 4) -ne 0x14C) { return 'is not 32-bit' }
    if ([bool]([BitConverter]::ToUInt16($Bytes, $pe + 22) -band 0x2000) -ne $IsDll) { return 'is the wrong kind of file' }
    # Every section must be there, or the file was cut off.
    $sections = [BitConverter]::ToUInt16($Bytes, $pe + 6)
    $table = $pe + 24 + [BitConverter]::ToUInt16($Bytes, $pe + 20)
    if (-not $sections -or $table + 40 * $sections -gt $Bytes.Length) { return 'is damaged' }
    for ($i = 0; $i -lt $sections; $i++) {
        $at = $table + 40 * $i
        $end = [long][BitConverter]::ToUInt32($Bytes, $at + 16) + [BitConverter]::ToUInt32($Bytes, $at + 20)
        if ($end -gt $Bytes.Length) { return 'is cut off' }
    }
}

# Returns the first path, email address, user name or PC name in the file, or nothing.
function Find-PersonalText([byte[]]$Bytes) {
    $patterns = @(
        '(?<![A-Za-z])[A-Za-z]:[\\/]+[\w .()~-]{2,}[\\/]', # a full path with a folder, not steam://
        '[\\/](Users|home)[\\/]+[\w .-]{2,}',
        '[\w.+-]{2,}@[\w-]{2,}\.[A-Za-z]{2,}'
    )
    # Short names would match ordinary words.
    foreach ($name in $env:USERNAME, $env:COMPUTERNAME) {
        if ($name -and $name.Length -ge 5) { $patterns += '(?<![A-Za-z0-9])' + [regex]::Escape($name) + '(?![A-Za-z0-9])' }
    }
    $texts = @(
        [Text.Encoding]::GetEncoding(28591).GetString($Bytes)
        [Text.Encoding]::Unicode.GetString($Bytes)
        [Text.Encoding]::Unicode.GetString($Bytes, 1, $Bytes.Length - 1)
    )
    foreach ($text in $texts) {
        foreach ($p in $patterns) {
            $m = [regex]::Match($text, $p, 'IgnoreCase, ECMAScript')
            if ($m.Success) { return $m.Value }
        }
    }
}

$texts = Join-Path $PSScriptRoot 'package'
$files = @(
    @{ Path = Join-Path $Source 'PeggleLauncher.exe'; Code = 'launcher' }
    @{ Path = Join-Path $Source 'PegglePvP.dll'; Code = 'src' }
    @{ Path = Join-Path $texts 'How to play.txt' }
    @{ Path = Join-Path $texts 'MinHook licence.txt' }
)
if ($WithBot) {
    $files += @{ Path = Join-Path $Source 'PeggleBot.exe'; Code = 'src' }, @{ Path = Join-Path $texts 'Practice bot.txt' }
}
if ($WithDisplay) {
    $files += @{ Path = Join-Path $Source 'PeggleDisplay.dll'; Code = 'display' }, @{ Path = Join-Path $texts 'Larger view.txt' }
}

# Each file is read once, so what was checked is what goes into the zip.
$problems = @()
foreach ($f in $files) {
    $f.Name = Split-Path $f.Path -Leaf
    if (-not (Test-Path -LiteralPath $f.Path -PathType Leaf)) { $problems += "$($f.Name) is missing"; continue }
    $f.Bytes = [IO.File]::ReadAllBytes((Resolve-Path -LiteralPath $f.Path).ProviderPath)
    if (-not $f.Bytes.Length) { $problems += "$($f.Name) is empty"; continue }
    if ($f.Code) {
        $wrong = Get-ProgramProblem $f.Bytes ($f.Name -like '*.dll')
        if ($wrong) { $problems += "$($f.Name) $wrong"; continue }
        $built = (Get-Item -LiteralPath $f.Path).LastWriteTime
        $newer = Get-ChildItem (Join-Path $PSScriptRoot $f.Code) -File | Where-Object LastWriteTime -gt $built
        if ($newer) { Write-Warning "$($f.Name) is older than the source code. Run build.ps1 first to pack the latest version." }
    }
    $found = Find-PersonalText $f.Bytes
    if ($found) { $problems += "$($f.Name) contains a path or personal detail: $found" }
}
$zip = Join-Path $OutDir 'PegglePvP.zip'
if ($problems) {
    $old = if (Test-Path -LiteralPath $zip) { "`nThe PegglePvP.zip that is there now is an older one." }
    throw "No zip was made:`n  $($problems -join "`n  ")$old"
}

# The files get the date of the commit, not of the build, so that the same files make the same zip.
$date = if (Get-Command git -ErrorAction SilentlyContinue) { & git -C $PSScriptRoot log -1 --format=%cI }
if ($date) { $date = [DateTimeOffset]::Parse($date).ToUniversalTime() }
else {
    Write-Warning 'This is not a git clone, so the zip gets the date of today and a SHA-256 of its own.'
    $date = [DateTimeOffset]::UtcNow
}

$memory = New-Object IO.MemoryStream
$archive = New-Object IO.Compression.ZipArchive($memory, [IO.Compression.ZipArchiveMode]::Create, $true)
foreach ($f in $files) {
    $entry = $archive.CreateEntry("PegglePvP/$($f.Name)", [IO.Compression.CompressionLevel]::Optimal)
    $entry.LastWriteTime = $date
    $stream = $entry.Open()
    $stream.Write($f.Bytes, 0, $f.Bytes.Length)
    $stream.Dispose()
}
$archive.Dispose()
New-Item -ItemType Directory -Force $OutDir | Out-Null
$zip = Join-Path (Resolve-Path -LiteralPath $OutDir).ProviderPath 'PegglePvP.zip'
[IO.File]::WriteAllBytes($zip, $memory.ToArray())

# Read the finished zip back and compare it with what was checked.
$written = [IO.File]::ReadAllBytes($zip)
$archive = New-Object IO.Compression.ZipArchive((New-Object IO.MemoryStream(, $written)), [IO.Compression.ZipArchiveMode]::Read)
try {
    $same = $archive.Entries.Count -eq $files.Count
    foreach ($f in $files) {
        $entry = $archive.GetEntry("PegglePvP/$($f.Name)")
        if (-not $entry) { $same = $false; continue }
        $copy = New-Object IO.MemoryStream
        $stream = $entry.Open(); $stream.CopyTo($copy); $stream.Dispose()
        if ((Get-Sha256 $copy.ToArray()) -ne (Get-Sha256 $f.Bytes)) { $same = $false }
    }
    if (-not $same) { throw 'The finished zip is not right. Delete it and try again.' }
    Write-Host "Made $zip"
    foreach ($entry in $archive.Entries) { Write-Host ('  {0,9:N0}  {1}' -f $entry.Length, $entry.FullName) }
} finally { $archive.Dispose() }
Write-Host "SHA-256: $(Get-Sha256 $written)"
