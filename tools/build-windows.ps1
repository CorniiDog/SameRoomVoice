param([Parameter(Mandatory=$true)][string]$QtDir,[string]$VcpkgRoot=$env:VCPKG_ROOT)
$ErrorActionPreference='Stop'
function CheckExit { if ($LASTEXITCODE -ne 0) { throw "Command failed: $LASTEXITCODE" } }
$Root = Split-Path -Parent $PSScriptRoot
Set-Location $Root
if (!(Test-Path "$QtDir/bin/windeployqt.exe")) { throw 'QtDir must point at the Qt MSVC x64 installation.' }
if (!$VcpkgRoot -or !(Test-Path "$VcpkgRoot/scripts/buildsystems/vcpkg.cmake")) { throw 'Set VCPKG_ROOT to an initialized vcpkg checkout.' }
cmake -S . -B build -G 'Visual Studio 17 2022' -A x64 "-DCMAKE_PREFIX_PATH=$QtDir" "-DCMAKE_TOOLCHAIN_FILE=$VcpkgRoot/scripts/buildsystems/vcpkg.cmake" -DVCPKG_TARGET_TRIPLET=x64-windows
CheckExit
cmake --build build --config Release --parallel
CheckExit
$env:PATH = "$QtDir/bin;$env:PATH"
ctest --test-dir build -C Release --output-on-failure
CheckExit
New-Item -ItemType Directory -Force dist | Out-Null
Copy-Item build/Release/SameRoomVoice.exe dist/
Copy-Item build/Release/srv_wav.exe dist/
Copy-Item build/Release/srv_native_audio_probe.exe dist/
Get-ChildItem build/Release/*.dll | Copy-Item -Destination dist/ -Force
# Use the actual Visual Studio 2022 redistributable files. The hosted
# runner already has a central CRT, so running there alone cannot catch a
# missing app-local runtime on a clean Windows installation.
$vswhere = Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'Microsoft Visual Studio/Installer/vswhere.exe'
if (!(Test-Path -LiteralPath $vswhere)) { throw 'Visual Studio discovery tool missing' }
$vs = & $vswhere -latest -version '[17.0,18.0)' -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
CheckExit
if (!$vs) { throw 'Visual Studio 2022 installation not found' }
$env:VCINSTALLDIR = Join-Path $vs 'VC'
$redistRoot = Join-Path $env:VCINSTALLDIR 'Redist/MSVC'
$redist = Get-ChildItem -LiteralPath $redistRoot -Directory |
    Where-Object { $_.Name -match '^\d+\.\d+\.\d+(\.\d+)?$' -and (Test-Path (Join-Path $_.FullName 'x64/Microsoft.VC143.CRT')) } |
    Sort-Object { [version]$_.Name } -Descending | Select-Object -First 1
if (!$redist) { throw 'Official x64 VC143 CRT redistributable directory not found' }
$crt = Join-Path $redist.FullName 'x64/Microsoft.VC143.CRT'
& "$QtDir/bin/windeployqt.exe" --release --no-compiler-runtime dist/SameRoomVoice.exe
CheckExit
# Deploy licensed redistributable DLLs beside the per-user executables.
# Do not copy development/debug files, System32 files or install global CRT.
Get-ChildItem -LiteralPath $crt -File -Filter '*.dll' | ForEach-Object {
    Copy-Item -LiteralPath $_.FullName -Destination dist/ -Force
    Write-Host "App-local Microsoft CRT: $($_.Name) $($_.VersionInfo.FileVersion)"
}
foreach ($name in @('msvcp140.dll','vcruntime140.dll','vcruntime140_1.dll')) {
    if (!(Test-Path -LiteralPath (Join-Path dist $name) -PathType Leaf)) {
        throw "Required app-local CRT missing: $name"
    }
}
# Inspect direct dependencies of both executables and packaged DLLs. Fail
# closed for a missing non-Windows dependency, rather than rely on PATH
# entries containing the development tools or Qt installation.
$toolRoot = Join-Path $env:VCINSTALLDIR 'Tools/MSVC'
$tool = Get-ChildItem -LiteralPath $toolRoot -Directory |
    Where-Object { $_.Name -match '^\d+\.\d+\.\d+(\.\d+)?$' -and (Test-Path (Join-Path $_.FullName 'bin/Hostx64/x64/dumpbin.exe')) } |
    Sort-Object { [version]$_.Name } -Descending | Select-Object -First 1
if (!$tool) { throw 'MSVC dependency inspection tool missing' }
$dumpbin = Join-Path $tool.FullName 'bin/Hostx64/x64/dumpbin.exe'
foreach ($binary in (Get-ChildItem -LiteralPath dist -File | Where-Object { $_.Extension -in @('.exe','.dll') })) {
    $imports = & $dumpbin /nologo /dependents $binary.FullName
    CheckExit
    $deps = @($imports | ForEach-Object { if ($_ -match '^\s+([a-zA-Z0-9_.+-]+\.dll)\s*$') { $Matches[1] } } | Sort-Object -Unique)
    Write-Host "Imports $($binary.Name): $($deps -join ', ')"
    foreach ($dep in $deps) {
        if ($dep -match '^(api-ms-win-|ext-ms-win-)') { continue }
        if (Test-Path -LiteralPath (Join-Path dist $dep)) { continue }
        if ($dep -match '^(msvcp140|vcruntime140|concrt140|vccorlib140|vcomp140|Qt6)') { throw "Missing packaged dependency $dep for $($binary.Name)" }
        if (!(Test-Path -LiteralPath (Join-Path "$env:SystemRoot/System32" $dep))) { throw "Unresolved dependency $dep for $($binary.Name)" }
    }
}
# Execute the same packaged probe without the Qt/developer PATH.
$previousPath = $env:PATH
try {
    $env:PATH = "$env:SystemRoot\System32;$env:SystemRoot"
    & ./dist/srv_native_audio_probe.exe --runtime-check
    CheckExit
} finally { $env:PATH = $previousPath }
Copy-Item README.md dist/
Compress-Archive -Path dist/* -DestinationPath SameRoomVoice-windows-x64.zip -Force
Write-Host 'Created SameRoomVoice-windows-x64.zip (development app only; native driver and installer not included).'
