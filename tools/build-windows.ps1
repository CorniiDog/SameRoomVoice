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
& "$QtDir/bin/windeployqt.exe" --release --compiler-runtime dist/SameRoomVoice.exe
CheckExit
Copy-Item README.md dist/
Compress-Archive -Path dist/* -DestinationPath SameRoomVoice-windows-x64.zip -Force
Write-Host 'Created SameRoomVoice-windows-x64.zip (development app only; native driver and installer not included).'
