<#
Builds the mod with Visual Studio 2022 and copies the results to mod\dist.
  .\build.ps1 -MinHookDir C:\src\minhook
  .\build.ps1 -MinHookDir C:\src\minhook -BuildDir C:\b\pvp -Test
Keep BuildDir short: the compiler cannot handle very long paths.
#>
param(
    [string]$MinHookDir = $env:MINHOOK_DIR,
    [string]$BuildDir = (Join-Path $HOME '.pvp-build'),
    [switch]$Test
)
$ErrorActionPreference = 'Stop'

if (-not $MinHookDir -or -not (Test-Path (Join-Path $MinHookDir 'include\MinHook.h'))) {
    throw 'Pass -MinHookDir with the path of a MinHook source folder.'
}
if ($BuildDir.Length -gt 120) { throw 'Choose a shorter -BuildDir.' }

& cmake -S $PSScriptRoot -B $BuildDir -G 'Visual Studio 17 2022' -A Win32 "-DMINHOOK_DIR=$($MinHookDir -replace '\\','/')"
if ($LASTEXITCODE) { throw 'Configuring failed.' }
& cmake --build $BuildDir --config Release --parallel
if ($LASTEXITCODE) { throw 'The build failed.' }
if ($Test) {
    & ctest --test-dir $BuildDir -C Release --output-on-failure
    if ($LASTEXITCODE) { throw 'Tests failed.' }
}

$dist = Join-Path $PSScriptRoot 'dist'
New-Item -ItemType Directory -Force $dist | Out-Null
foreach ($f in 'PegglePvP.dll', 'PeggleLauncher.exe', 'PeggleBot.exe') {
    try { Copy-Item (Join-Path $BuildDir "Release\$f") $dist -Force }
    catch { throw "Could not replace $f in dist. Close Peggle and the launcher, then try again." }
}
Write-Host "Done: $dist"
