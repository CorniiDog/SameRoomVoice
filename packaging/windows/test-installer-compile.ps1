# Compile installer syntax without distributing or installing placeholder payloads.
$ErrorActionPreference = 'Stop'
$iscc = Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'Inno Setup 6/ISCC.exe'
if (!(Test-Path $iscc)) { throw 'Inno Setup compiler not found' }
$work = Join-Path ([IO.Path]::GetTempPath()) ("srv-compile-" + [guid]::NewGuid().ToString())
try {
    $payload = Join-Path $work 'payload'
    $output = Join-Path $work 'output'
    New-Item -ItemType Directory -Force -Path (Join-Path $payload 'app'), (Join-Path $payload 'driver'), $output | Out-Null
    foreach ($file in @('app/SameRoomVoice.exe', 'driver/SameRoomVoiceAudio.inf', 'driver/SameRoomVoiceAudio.sys', 'driver/SameRoomVoiceAudio.cat', 'srv_driver_setup.exe')) {
        Set-Content -LiteralPath (Join-Path $payload $file) -Value 'INERT COMPILE FIXTURE - NOT A RELEASE'
    }
    & $iscc '/DCompileOnly=1' '/DAppVersion=0.0.0' "/DPayloadDir=$payload" "/DOutputPath=$output" (Join-Path $PSScriptRoot 'SameRoomVoice.iss')
    if ($LASTEXITCODE -ne 0) { throw 'Installer script compilation failed' }
    if (!(Test-Path (Join-Path $output 'SameRoomVoice-Setup-0.0.0-x64.exe'))) { throw 'Expected compiler output missing' }
    Write-Host 'Installer syntax compiled; inert output will be deleted.'
} finally {
    Remove-Item -LiteralPath $work -Recurse -Force
}
