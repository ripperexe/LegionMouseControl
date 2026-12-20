[CmdletBinding()]
param(
    [string]$ToolchainRoot,
    [string]$SdkHeadersRoot
)
$ErrorActionPreference = 'Stop'
$repo = Split-Path $PSScriptRoot -Parent
$buildDir = Join-Path $repo 'build'
New-Item -ItemType Directory -Path $buildDir -Force | Out-Null

if (-not $ToolchainRoot) {
    $fallback = Join-Path (Split-Path $repo -Parent) 'HaloBattery\.build\settings-aot-toolchain'
    if (Test-Path $fallback) {
        $inputs = Get-ChildItem $fallback -Directory -Filter 'inputs-*' | Select-Object -First 1
        if ($inputs) { $ToolchainRoot = $inputs.FullName }
    }
}

if (-not $ToolchainRoot) {
    throw 'Pass -ToolchainRoot pointing to an unpacked MSVC + Windows SDK folder, or run from Developer PowerShell.'
}

$cl = Get-ChildItem "$ToolchainRoot\msvc" -Recurse -Filter 'cl.exe' | Where-Object { $_.FullName -match 'Hostx64\\x64\\cl\.exe$' } | Select-Object -First 1
if (-not $cl) { throw 'Could not find x64 cl.exe.' }
$binDir = Split-Path $cl.FullName -Parent
$cvtres = Join-Path $binDir 'cvtres.exe'
$msvcRoot = Split-Path (Split-Path (Split-Path $binDir -Parent) -Parent) -Parent
$sdkRoot = Join-Path $ToolchainRoot 'windows-sdk-x64\c'
$incVer = Get-ChildItem (Join-Path $sdkRoot 'Include') -Directory -ErrorAction SilentlyContinue | Select-Object -First 1 -ExpandProperty Name
$libVer = Get-ChildItem (Join-Path $sdkRoot 'Lib') -Directory -ErrorAction SilentlyContinue | Select-Object -First 1 -ExpandProperty Name

$includes = @("$msvcRoot\include")
if ($SdkHeadersRoot) {
    $includes += @(
        (Join-Path $SdkHeadersRoot 'ucrt'),
        (Join-Path $SdkHeadersRoot 'um'),
        (Join-Path $SdkHeadersRoot 'shared')
    ) | Where-Object { Test-Path $_ }
} elseif ($incVer) {
    $includes += @(
        "$sdkRoot\Include\$incVer\ucrt",
        "$sdkRoot\Include\$incVer\um",
        "$sdkRoot\Include\$incVer\shared"
    ) | Where-Object { Test-Path $_ }
} else {
    $includes += @("$sdkRoot\ucrt", "$sdkRoot\um", "$sdkRoot\shared") | Where-Object { Test-Path $_ }
}

$libs = @(
    "$msvcRoot\lib\x64"
)
if ($libVer) {
    $libs += @(
        "$sdkRoot\Lib\$libVer\ucrt\x64",
        "$sdkRoot\Lib\$libVer\um\x64"
    )
}
$libs += @(
    "$sdkRoot\ucrt\x64",
    "$sdkRoot\um\x64"
)
$libs = $libs | Where-Object { Test-Path $_ }

$env:INCLUDE = ($includes -join ';')
$env:LIB = ($libs -join ';')

# Compile icon & version resources into a linkable COFF object
$resFile = Join-Path $repo 'assets\app.res'
if (-not (Test-Path $resFile)) {
    throw "Missing resource file: $resFile (run scripts/make_resources.py first)."
}
$resObj = Join-Path $buildDir 'app.res.obj'
if (-not (Test-Path $cvtres)) {
    throw "Could not find cvtres.exe next to cl.exe ($cvtres)."
}
& $cvtres /NOLOGO /MACHINE:X64 /OUT:"$resObj" "$resFile"
if ($LASTEXITCODE -ne 0) { throw "cvtres failed (exit $LASTEXITCODE)." }

$src = @(
    (Join-Path $repo 'src\hid_transport.cpp'),
    (Join-Path $repo 'src\m410_protocol.cpp'),
    (Join-Path $repo 'src\main.cpp')
)
$outExe = Join-Path $buildDir 'LegionMouseControl.exe'

& $cl.FullName /nologo /std:c++17 /O2 /MT /EHsc /W4 /DUNICODE /D_UNICODE /DNDEBUG `
    /Fo"$buildDir\" /Fe"$outExe" @src "$resObj" `
    /link /SUBSYSTEM:WINDOWS /OPT:REF /OPT:ICF `
    user32.lib gdi32.lib dwmapi.lib comdlg32.lib shell32.lib hid.lib setupapi.lib

if ($LASTEXITCODE -ne 0) { throw "Build failed (exit $LASTEXITCODE)." }
Get-Item $outExe | Select-Object Name, Length, FullName