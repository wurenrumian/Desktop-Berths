#requires -Version 5.1
<#
Builds mods/desktop-berths.wh.cpp with Windhawk's bundled clang++ toolchain and
links it against windhawk.lib, reproducing Windhawk's Compile Mod step.

Usage:
    pwsh -NoProfile -File scripts/build.ps1
    pwsh -NoProfile -File scripts/build.ps1 -OutFile E:\tmp\desktop-berths.dll
    pwsh -NoProfile -File scripts/build.ps1 -WindhawkRoot "D:\Windhawk"
#>
param(
    [string]$WindhawkRoot = (Join-Path $env:ProgramFiles 'Windhawk'),
    [string]$OutFile = ''
)

$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path -Parent $PSScriptRoot
$source = Join-Path $repoRoot 'mods\desktop-berths.wh.cpp'
if (-not (Test-Path -LiteralPath $source)) {
    throw "Mod source not found: $source"
}
if ([string]::IsNullOrWhiteSpace($OutFile)) {
    $OutFile = Join-Path $repoRoot 'tmp\scratch\desktop-berths.dll'
}

$header = Get-Content -LiteralPath $source -TotalCount 20 -Encoding UTF8
$idMatch = $header | Select-String -Pattern '^// @id\s+(\S+)' | Select-Object -First 1
$versionMatch = $header | Select-String -Pattern '^// @version\s+(\S+)' | Select-Object -First 1
if (-not $idMatch -or -not $versionMatch) {
    throw 'Could not read @id / @version from the mod header'
}
$modId = $idMatch.Matches[0].Groups[1].Value
$modVersion = $versionMatch.Matches[0].Groups[1].Value

$compiler = Join-Path $WindhawkRoot 'Compiler\bin\clang++.exe'
$includeDir = Join-Path $WindhawkRoot 'Compiler\include'
if (-not (Test-Path -LiteralPath $compiler)) {
    throw "Windhawk clang++ not found: $compiler (pass -WindhawkRoot)"
}

$engineRel = 'Engine\1.7.3'
$iniPath = Join-Path $WindhawkRoot 'windhawk.ini'
if (Test-Path -LiteralPath $iniPath) {
    $engineLine = Get-Content -LiteralPath $iniPath -Encoding UTF8 |
        Select-String -Pattern '^EnginePath=(.+)$' | Select-Object -First 1
    if ($engineLine) {
        $engineRel = $engineLine.Matches[0].Groups[1].Value.Trim()
    }
}
$engineLibDir = Join-Path (Join-Path $WindhawkRoot $engineRel) '64'
if (-not (Test-Path -LiteralPath (Join-Path $engineLibDir 'windhawk.lib'))) {
    throw "windhawk.lib not found under: $engineLibDir"
}

New-Item -ItemType Directory -Force -Path (Split-Path -Parent $OutFile) | Out-Null

$clangArgs = @(
    '-x', 'c++', '-std=c++23', '-target', 'x86_64-w64-mingw32', '-O2',
    '-DUNICODE', '-D_UNICODE', '-DWINVER=0x0A00', '-D_WIN32_WINNT=0x0A00',
    '-DWIN32_IE=0x0A00', '-DNTDDI_VERSION=0x0A000008',
    '-D__USE_MINGW_ANSI_STDIO=0', '-DWH_MOD',
    ("-DWH_MOD_ID=L`"{0}`"" -f $modId),
    ("-DWH_MOD_VERSION=L`"{0}`"" -f $modVersion),
    '-include', 'windhawk_api.h', '-I', $includeDir,
    '-L', $engineLibDir,
    '-lcomctl32', '-lole32', '-loleaut32', '-lruntimeobject', '-lwindhawk',
    '-shared', '-o', $OutFile, $source
)

$started = Get-Date
& $compiler @clangArgs
$exitCode = $LASTEXITCODE
if ($exitCode -ne 0) {
    Write-Error "Build failed ($modId $modVersion, exit=$exitCode)"
    exit $exitCode
}
$elapsed = [int]((Get-Date) - $started).TotalSeconds
Write-Host ("Built {0} {1} -> {2} ({3}s)" -f $modId, $modVersion, $OutFile, $elapsed)
