param(
    [string]$OutputDir = '',
    [string]$NsisExe = ''
)

$ErrorActionPreference = 'Stop'

$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$sourceDir = Join-Path $root 'build\Release'
if (-not $OutputDir) {
    $OutputDir = Join-Path $root 'dist'
}

$required = @('MediaPeek.exe', 'libmpv-2.dll', 'libmpv-NOTICE.txt',
              'libmpv-LICENSE-LGPL-2.1.txt', 'jpeg-turbo-LICENSE.md', 'jpeg-turbo-README.ijg',
              'avcodec-63.dll', 'avfilter-12.dll', 'avformat-63.dll', 'avutil-61.dll',
              'libwinpthread-1.dll', 'swresample-7.dll', 'swscale-10.dll',
              'ffmpeg-LICENSE-LGPL-2.1.txt', 'ffmpeg-NOTICE.txt',
              'ffmpeg-LICENSE-zlib.txt', 'ffmpeg-LICENSE-winpthreads.txt')
foreach ($name in $required) {
    $path = Join-Path $sourceDir $name
    if (-not (Test-Path $path)) {
        throw "Missing release file: $path"
    }
}

$cmakeText = Get-Content (Join-Path $root 'CMakeLists.txt') -Raw
if ($cmakeText -notmatch 'project\s*\(\s*MediaPeek\s+VERSION\s+([0-9]+\.[0-9]+\.[0-9]+)') {
    throw 'Unable to read project version from CMakeLists.txt'
}
$version = $Matches[1]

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

& $NsisExe /V2 "/DPRODUCT_VERSION=$version" "/DSOURCE_DIR=$sourceDir" "/DOUTPUT_DIR=$OutputDir" (Join-Path $PSScriptRoot 'MediaPeek.nsi')
if ($LASTEXITCODE -ne 0) {
    throw "makensis failed with exit code $LASTEXITCODE"
}

$installer = Join-Path $OutputDir 'MediaPeekSetup.exe'
if (-not (Test-Path $installer)) {
    throw "Installer was not produced: $installer"
}
Write-Host "Installer: $installer"
