param(
    [string]$Msys2Root = 'C:\msys64',
    [string]$Version = '9.1',
    [string]$Root = '',
    [int]$Jobs = 8,
    [switch]$CheckOnly
)

$ErrorActionPreference = 'Stop'

if (-not $Root) {
    $Root = Join-Path $PSScriptRoot '..\build\ffmpeg'
}
$Root = [System.IO.Path]::GetFullPath($Root)
$repoRoot = [System.IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$FfmpegRoot = Join-Path $repoRoot 'third_party\ffmpeg'
$SourceUrl = "https://ffmpeg.org/releases/ffmpeg-$Version.tar.xz"
$SourceSha256 = '1A4D394AE63D190A526CD052EB4415C156B5C5E2DF37EFAB41A7DE0B8FDE2433'
$Configuration = '--disable-everything --enable-shared --disable-static --disable-programs --disable-doc --disable-avdevice --disable-network --disable-debug --disable-autodetect --enable-small --enable-w32threads --enable-mediafoundation --enable-demuxer=mov,matroska --enable-muxer=mp4 --enable-decoder=h264,aac,mp3,opus,vorbis,ac3,pcm_s16le --enable-encoder=h264_mf,aac --enable-parser=h264,aac,mpegaudio,opus,vorbis,ac3 --enable-bsf=aac_adtstoasc --enable-filter=crop,transpose,format,scale,aresample,hflip,vflip --enable-protocol=file --enable-zlib --disable-gpl --disable-nonfree'
$DllNames = @(
    'avcodec-63.dll',
    'avfilter-12.dll',
    'avformat-63.dll',
    'avutil-61.dll',
    'libwinpthread-1.dll',
    'swresample-7.dll',
    'swscale-10.dll'
)

function Assert-Path([string]$Path, [string]$Message) {
    if (-not (Test-Path $Path)) {
        throw "$Message : $Path"
    }
}

function ConvertTo-MsysPath([string]$Path) {
    $text = $Path.Replace('\', '/')
    if ($text -match '^([A-Za-z]):/(.*)$') {
        return '/' + $Matches[1].ToLowerInvariant() + '/' + $Matches[2]
    }
    return $text
}

$bash = Join-Path $Msys2Root 'usr\bin\bash.exe'
$gcc = Join-Path $Msys2Root 'mingw64\bin\gcc.exe'
$make = Join-Path $Msys2Root 'usr\bin\make.exe'
$zlibLibrary = Join-Path $Msys2Root 'mingw64\lib\libz.a'
$zlibHeader = Join-Path $Msys2Root 'mingw64\include\zlib.h'

Assert-Path $bash 'MSYS2 bash.exe is missing'
Assert-Path $gcc 'MinGW-w64 gcc.exe is missing'
Assert-Path $make 'MSYS2 make.exe is missing'
Assert-Path $zlibLibrary 'Static zlib library is missing'
Assert-Path $zlibHeader 'zlib header is missing'

$binutils = @('ar', 'as', 'ld', 'dlltool', 'ranlib', 'nm', 'objcopy', 'objdump', 'strip', 'windres')
foreach ($tool in $binutils) {
    $prefixed = Join-Path $Msys2Root "mingw64\bin\x86_64-w64-mingw32-$tool.exe"
    $plain = Join-Path $Msys2Root "mingw64\bin\$tool.exe"
    Assert-Path $plain "MinGW-w64 $tool.exe is missing"
    if (-not (Test-Path $prefixed)) {
        Write-Host "Creating binutils alias: x86_64-w64-mingw32-$tool.exe"
        New-Item -ItemType HardLink -Path $prefixed -Target $plain | Out-Null
    }
}

if ($CheckOnly) {
    Assert-Path (Join-Path $FfmpegRoot 'MANIFEST.txt') 'FFmpeg manifest is missing'
    & cmake "-DFFMPEG_ROOT=$FfmpegRoot" -P (Join-Path $repoRoot 'cmake\verify_ffmpeg.cmake')
    if ($LASTEXITCODE -ne 0) {
        throw 'FFmpeg artifact verification failed'
    }
    Write-Host 'FFmpeg check passed'
    exit 0
}

$archive = Join-Path $Root "ffmpeg-$Version.tar.xz"
$sourceDir = Join-Path $Root "ffmpeg-$Version"
$buildDir = Join-Path $Root 'configure-static'
$installDir = Join-Path $Root 'install-static'
$zlibDir = Join-Path $Root 'zlib-static'

New-Item -ItemType Directory -Force -Path $Root | Out-Null
if (-not (Test-Path $archive)) {
    Write-Host "Downloading $SourceUrl"
    Invoke-WebRequest -Uri $SourceUrl -OutFile $archive
}
$actualHash = (Get-FileHash $archive -Algorithm SHA256).Hash
if ($actualHash -ne $SourceSha256) {
    throw "FFmpeg source archive SHA256 mismatch: $actualHash"
}

if (-not (Test-Path (Join-Path $sourceDir 'configure'))) {
    Write-Host "Extracting $archive"
    & tar.exe -xf $archive -C $Root
    if ($LASTEXITCODE -ne 0) {
        throw 'Failed to extract the FFmpeg source archive'
    }
}

if (-not (Test-Path (Join-Path $zlibDir 'lib\libz.a'))) {
    New-Item -ItemType Directory -Force -Path (Join-Path $zlibDir 'lib') | Out-Null
    New-Item -ItemType Directory -Force -Path (Join-Path $zlibDir 'include') | Out-Null
    Copy-Item $zlibLibrary (Join-Path $zlibDir 'lib\libz.a')
    Copy-Item $zlibHeader (Join-Path $zlibDir 'include\zlib.h')
    Copy-Item (Join-Path $Msys2Root 'mingw64\include\zconf.h') (Join-Path $zlibDir 'include\zconf.h')
}

New-Item -ItemType Directory -Force -Path $buildDir | Out-Null
$scriptPath = Join-Path $Root 'build_ffmpeg_min.sh'
$scriptText = @"
#!/usr/bin/env bash
set -u
export PATH=/mingw64/bin:/usr/bin:/bin
SRC='$(ConvertTo-MsysPath $sourceDir)'
BUILD='$(ConvertTo-MsysPath $buildDir)'
PREFIX='$(ConvertTo-MsysPath $installDir)'
ZLIB='$(ConvertTo-MsysPath $zlibDir)'
mkdir -p "`$BUILD"
cd "`$BUILD" || exit 1
if ! "`$SRC/configure" \
  --prefix="`$PREFIX" \
  --arch=x86_64 --target-os=mingw32 --cross-prefix=x86_64-w64-mingw32- \
  --enable-shared --disable-static \
  --disable-everything --disable-programs --disable-doc --disable-avdevice \
  --disable-network --disable-debug --disable-autodetect --enable-small \
  --enable-w32threads --enable-mediafoundation \
  --enable-demuxer=mov,matroska \
  --enable-muxer=mp4 \
  --enable-decoder=h264,aac,mp3,opus,vorbis,ac3,pcm_s16le \
  --enable-encoder=h264_mf,aac \
  --enable-parser=h264,aac,mpegaudio,opus,vorbis,ac3 \
  --enable-bsf=aac_adtstoasc \
  --enable-filter=crop,transpose,format,scale,aresample,hflip,vflip \
  --enable-protocol=file \
  --enable-zlib \
  --disable-gpl --disable-nonfree \
  --extra-cflags="-I`$ZLIB/include" \
  --extra-ldflags="-L`$ZLIB/lib -static-libgcc -Wl,-Bstatic -lz -lwinpthread -Wl,-Bdynamic" \
  > configure.log 2>&1; then
  echo CONFIGURE_FAILED
  tail -40 configure.log
  exit 1
fi
if ! make -j$Jobs > make.log 2>&1; then
  echo MAKE_FAILED
  tail -60 make.log
  exit 1
fi
if ! make install > install.log 2>&1; then
  echo INSTALL_FAILED
  tail -40 install.log
  exit 1
fi
echo FFMPEG_BUILD_OK
"@
[System.IO.File]::WriteAllText($scriptPath, $scriptText.Replace("`r`n", "`n"))

Write-Host 'Building FFmpeg (this can take several minutes)'
& $bash --noprofile --norc $scriptPath
if ($LASTEXITCODE -ne 0) {
    throw "FFmpeg build failed with exit code $LASTEXITCODE"
}

$binDir = Join-Path $FfmpegRoot 'bin'
$libDir = Join-Path $FfmpegRoot 'lib'
$includeDir = Join-Path $FfmpegRoot 'include'
New-Item -ItemType Directory -Force -Path $binDir | Out-Null
New-Item -ItemType Directory -Force -Path $libDir | Out-Null
if (Test-Path $includeDir) {
    Remove-Item $includeDir -Recurse -Force
}
Copy-Item (Join-Path $installDir 'include') $includeDir -Recurse
Copy-Item (Join-Path $installDir 'bin\*.dll') $binDir -Force
Copy-Item (Join-Path $Msys2Root 'mingw64\bin\libwinpthread-1.dll') $binDir -Force
Copy-Item (Join-Path $sourceDir 'COPYING.LGPLv2.1') (Join-Path $FfmpegRoot 'LICENSE-LGPL-2.1.txt') -Force
Copy-Item (Join-Path $Msys2Root 'mingw64\share\licenses\zlib\LICENSE') (Join-Path $FfmpegRoot 'LICENSE-zlib.txt') -Force
Copy-Item (Join-Path $Msys2Root 'mingw64\share\licenses\winpthreads\COPYING') (Join-Path $FfmpegRoot 'LICENSE-winpthreads.txt') -Force

& (Join-Path $PSScriptRoot 'build_ffmpeg_import_libs.ps1') -FfmpegRoot $FfmpegRoot
if ($LASTEXITCODE -ne 0) {
    throw 'Failed to generate MSVC import libraries'
}

$zlibVersion = '1.4'
$manifestLines = New-Object System.Collections.Generic.List[string]
$manifestLines.Add('component=FFmpeg')
$manifestLines.Add("version=$Version")
$manifestLines.Add('license=LGPL-2.1-or-later')
$manifestLines.Add("source=$SourceUrl")
$manifestLines.Add("source_sha256=$SourceSha256")
$manifestLines.Add('toolchain=MSYS2 MinGW-w64 GCC 16.2.0')
$manifestLines.Add("configuration=$Configuration")
$manifestLines.Add("static_dependencies=zlib $zlibVersion (LICENSE-zlib.txt)")
$manifestLines.Add('runtime_dependencies=libwinpthread-1.dll from MSYS2 MinGW-w64 (LICENSE-winpthreads.txt)')
$manifestLines.Add('import_libraries=generated by tools/build_ffmpeg_import_libs.ps1 from DLL export tables')
foreach ($name in $DllNames) {
    $path = Join-Path $binDir $name
    Assert-Path $path 'Expected FFmpeg runtime file is missing'
    $hash = (Get-FileHash $path -Algorithm SHA256).Hash.ToLowerInvariant()
    $manifestLines.Add("dll.$name.sha256=$hash")
}
$manifestLines.Add('notes=The application loads these libraries dynamically from the runtime directory under its own directory. No GPL components are included. Binaries are rebuilt by tools/build_ffmpeg_min.ps1; update this manifest after any rebuild.')
[System.IO.File]::WriteAllLines((Join-Path $FfmpegRoot 'MANIFEST.txt'), $manifestLines, [System.Text.UTF8Encoding]::new($false))

& cmake "-DFFMPEG_ROOT=$FfmpegRoot" -P (Join-Path $repoRoot 'cmake\verify_ffmpeg.cmake')
if ($LASTEXITCODE -ne 0) {
    throw 'Generated FFmpeg artifacts failed verification'
}
Write-Host 'FFmpeg build completed'
