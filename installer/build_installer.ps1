param(
    [string]$OutputDir = '',
    [string]$NsisExe = ''
)

$ErrorActionPreference = 'Stop'

$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$sourceDir = Join-Path $root 'build\bin\Release'
if (-not $OutputDir) {
    $OutputDir = Join-Path $root 'dist'
}

$required = @('MediaPeek.exe',
              'runtime\libmpv-2.dll', 'runtime\avcodec-63.dll', 'runtime\avfilter-12.dll',
              'runtime\avformat-63.dll', 'runtime\avutil-61.dll', 'runtime\libwinpthread-1.dll',
              'runtime\swresample-7.dll', 'runtime\swscale-10.dll',
              'licenses\libmpv-NOTICE.txt', 'licenses\libmpv-LICENSE-LGPL-2.1.txt',
              'licenses\jpeg-turbo-LICENSE.md', 'licenses\jpeg-turbo-README.ijg',
              'licenses\ffmpeg-LICENSE-LGPL-2.1.txt', 'licenses\ffmpeg-NOTICE.txt',
              'licenses\ffmpeg-LICENSE-zlib.txt', 'licenses\ffmpeg-LICENSE-winpthreads.txt')
foreach ($name in $required) {
    $path = Join-Path $sourceDir $name
    if (-not (Test-Path $path)) {
        throw "Missing release file: $path"
    }
}

$cmakeText = Get-Content (Join-Path $root 'CMakeLists.txt') -Raw
if ($cmakeText -notmatch 'project\s*\(\s*MediaPeek\s+VERSION\s+([0-9]+\.[0-9]+\.[0-9]+(?:\.[0-9]+)?)') {
    throw 'Unable to read project version from CMakeLists.txt'
}
$version = $Matches[1]
$fileVersion = $version
if (($fileVersion -split '\.').Count -lt 4) {
    $fileVersion = "$fileVersion.0"
}

if (-not $NsisExe) {
    $candidates = @(
        (Join-Path $root 'build\tools\nsis\nsis-3.11\makensis.exe'),
        (Join-Path ${env:ProgramFiles(x86)} 'NSIS\makensis.exe'),
        (Join-Path $env:ProgramFiles 'NSIS\makensis.exe')
    )
    $NsisExe = $candidates | Where-Object { $_ -and (Test-Path $_) } | Select-Object -First 1
}
if (-not $NsisExe) {
    throw 'makensis.exe not found. Set -NsisExe or install NSIS.'
}

if (-not (Test-Path $OutputDir)) {
    New-Item -ItemType Directory -Path $OutputDir | Out-Null
}

& $NsisExe /V2 "/DPRODUCT_VERSION=$version" "/DFILE_VERSION=$fileVersion" "/DSOURCE_DIR=$sourceDir" "/DOUTPUT_DIR=$OutputDir" (Join-Path $PSScriptRoot 'MediaPeek.nsi')
if ($LASTEXITCODE -ne 0) {
    throw "makensis failed with exit code $LASTEXITCODE"
}

$installer = Join-Path $OutputDir 'MediaPeekSetup.exe'
if (-not (Test-Path $installer)) {
    throw "Installer was not produced: $installer"
}
(Get-Item $installer).CreationTime = [datetime]::ParseExact('2026-12-01 00:00', 'yyyy-MM-dd HH:mm', $null)
Write-Host "Installer: $installer"
