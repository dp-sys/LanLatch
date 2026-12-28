param(
    [ValidateSet('x86','x64','arm64')]
    [string[]]$Architectures = @('x86','x64','arm64')
)
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
if (!(Test-Path $vswhere)) { throw 'Visual Studio 2022 C++ Build Tools are required.' }
$vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$vs) { throw 'Install Visual Studio 2022 with C++ desktop tools.' }
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvarsall.bat'
$wix = Get-Command wix -ErrorAction SilentlyContinue
if (!$wix) {
    $wixPath = Join-Path $env:USERPROFILE '.dotnet\tools\wix.exe'
    if (!(Test-Path $wixPath)) {
        dotnet tool install --global wix --version 5.0.2
        if ($LASTEXITCODE) { throw 'Could not install WiX 5.0.2.' }
    }
    $wix = Get-Command $wixPath
}
if ((& $wix.Source --version) -notmatch '^5\.0\.2(?:\+|$)') {
    $toolPath = Join-Path $root 'build\wix'
    if (!(Test-Path (Join-Path $toolPath 'wix.exe'))) {
        dotnet tool install --tool-path $toolPath wix --version 5.0.2
        if ($LASTEXITCODE) { throw 'Could not install WiX 5.0.2.' }
    }
    $wix = Get-Command (Join-Path $toolPath 'wix.exe')
}
$extensions = & $wix.Source extension list -g
foreach ($extension in @('WixToolset.Firewall.wixext','WixToolset.UI.wixext')) {
    if (!($extensions -match "^$extension 5\.0\.2$")) {
        & $wix.Source extension add -g "$extension/5.0.2"
        if ($LASTEXITCODE) { throw "Could not install $extension." }
    }
}
$dist = Join-Path $root 'dist'
New-Item -ItemType Directory -Force $dist | Out-Null
function CheckSize([string]$path) {
    $length = (Get-Item -LiteralPath $path).Length
    if ($length -ge 1000000) { throw "$path is $length bytes, exceeding the strict 1 MB maximum." }
    Write-Host "$(Split-Path $path -Leaf) $length bytes"
}
foreach ($arch in $Architectures) {
    $build = Join-Path $root "build\$arch"
    New-Item -ItemType Directory -Force $build | Out-Null
    $target = @{ x86='x64_x86'; x64='x64'; arm64='x64_arm64' }[$arch]
    $batch = Join-Path $build 'compile.cmd'
    @"
@echo off
call "$vcvars" $target >nul
if errorlevel 1 exit /b 1
cd /d "$build"
cl /nologo /std:c++17 /EHsc /Os /GL /Gy /Gw /MT /W4 /utf-8 /DUNICODE /D_UNICODE /D_WIN32_WINNT=0x0A00 /c "$root\src\ftp.cpp" "$root\src\main.cpp" "$root\src\settings.cpp" "$root\src\theme.cpp"
if errorlevel 1 exit /b 1
cl /nologo /Os /GL /Gy /Gw /MT /W4 /c "$root\src\qrcodegen.c"
if errorlevel 1 exit /b 1
rc /nologo /i "$root\assets" /fo LanLatch.res "$root\src\LanLatch.rc"
if errorlevel 1 exit /b 1
link /nologo /LTCG /subsystem:windows /opt:ref /opt:icf /manifest:embed /manifestinput:"$root\src\LanLatch.manifest" /out:LanLatch.exe ftp.obj main.obj settings.obj theme.obj qrcodegen.obj LanLatch.res ws2_32.lib iphlpapi.lib crypt32.lib shell32.lib ole32.lib comctl32.lib user32.lib gdi32.lib uuid.lib dwmapi.lib uxtheme.lib
if errorlevel 1 exit /b 1
"@ | Set-Content -Encoding ascii $batch
    & $batch
    if ($LASTEXITCODE) { throw "Compilation failed for $arch. Ensure the corresponding MSVC tools are installed." }
    $exe = Join-Path $build 'LanLatch.exe'
    CheckSize $exe
    $msi = Join-Path $dist "LanLatch-$arch.msi"
    & $wix.Source build -arch $arch -ext WixToolset.Firewall.wixext/5.0.2 -ext WixToolset.UI.wixext/5.0.2 -d "Exe=$exe" -d "Icon=$root\assets\NewLanLatchico.ico" -o $msi "$root\installer\LanLatch.wxs"
    if ($LASTEXITCODE) { throw "WiX build failed for $arch." }
    CheckSize $msi
    Copy-Item -LiteralPath $exe -Destination (Join-Path $dist "LanLatch-$arch.exe") -Force
    CheckSize (Join-Path $dist "LanLatch-$arch.exe")
}
