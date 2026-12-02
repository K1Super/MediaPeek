param(
    [string]$FfmpegRoot = (Join-Path $PSScriptRoot '..\third_party\ffmpeg'),
    [string]$VsInstall = ''
)

$ErrorActionPreference = 'Stop'

$FfmpegRoot = (Resolve-Path $FfmpegRoot).Path
if (-not $VsInstall) {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (-not (Test-Path $vswhere)) {
        throw "vswhere.exe not found"
    }
    $VsInstall = (& $vswhere -latest -products * -property installationPath | Select-Object -First 1)
}
if (-not $VsInstall) {
    throw "Visual Studio installation not found"
}

$toolsRoot = Join-Path $VsInstall 'VC\Tools\MSVC'
$dumpbin = Get-ChildItem $toolsRoot -Recurse -Filter 'dumpbin.exe' |
    Where-Object { $_.FullName -match 'HostX64\\x64' } | Select-Object -First 1
$lib = Get-ChildItem $toolsRoot -Recurse -Filter 'lib.exe' |
    Where-Object { $_.FullName -match 'HostX64\\x64' } | Select-Object -First 1
if (-not $dumpbin -or -not $lib) {
    throw "MSVC dumpbin.exe or lib.exe not found"
}

$binDir = Join-Path $FfmpegRoot 'bin'
$libDir = Join-Path $FfmpegRoot 'lib'
New-Item -ItemType Directory -Force -Path $libDir | Out-Null

foreach ($dll in Get-ChildItem $binDir -Filter '*.dll') {
    # winpthread 是运行时依赖，不作为导入库参与链接。
    if ($dll.Name -ieq 'libwinpthread-1.dll') {
        continue
    }
    $exportLines = & $dumpbin.FullName /nologo /exports $dll.FullName
    if ($LASTEXITCODE -ne 0) {
        throw "dumpbin failed: $($dll.Name)"
    }
    $names = New-Object System.Collections.Generic.List[string]
    foreach ($line in $exportLines) {
        if ($line -match '^\s+\d+\s+[0-9A-Fa-f]+\s+[0-9A-Fa-f]+\s+([A-Za-z_][A-Za-z0-9_@$?]*)\s*$') {
            $names.Add($Matches[1])
        }
    }
    if ($names.Count -eq 0) {
        throw "No exports found: $($dll.Name)"
    }
    $baseName = [System.IO.Path]::GetFileNameWithoutExtension($dll.Name)
    $defPath = Join-Path $libDir ($baseName + '.def')
    $libPath = Join-Path $libDir ($baseName + '.lib')
    $lines = New-Object System.Collections.Generic.List[string]
    $lines.Add("LIBRARY $($dll.Name)")
    $lines.Add('EXPORTS')
    foreach ($name in $names) {
        $lines.Add("    $name")
    }
    Set-Content -Path $defPath -Value $lines -Encoding ascii
    & $lib.FullName /nologo "/def:$defPath" /machine:x64 "/out:$libPath"
    if ($LASTEXITCODE -ne 0) {
        throw "lib.exe failed: $($dll.Name)"
    }
    Remove-Item $defPath -Force
    $expPath = Join-Path $libDir ($baseName + '.exp')
    if (Test-Path $expPath) {
        Remove-Item $expPath -Force
    }
    Write-Host "Import library: $baseName.lib ($($names.Count) exports)"
}
