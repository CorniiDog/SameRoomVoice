# Build the real per-user installer and exercise install, repair, startup
# opt-out and silent uninstall on the Windows CI runner. The integration gate
# installs real VB-CABLE beforehand on an isolated hosted runner.
param([switch]$RequireVbCable)
$ErrorActionPreference = 'Stop'
$iscc = Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'Inno Setup 6/ISCC.exe'
$root = (Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
$dist = Join-Path $root 'dist'
$out = Join-Path $root 'out/desktop'
$app = Join-Path $env:LOCALAPPDATA 'Programs/SameRoomVoice'
$key = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\SameRoomVoice.Desktop_is1'
$run = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'
$name = 'SameRoomVoice.Desktop'
$settings = 'HKCU:\Software\SameRoomVoice\SameRoomVoice'
function Require($condition, $message) { if (!$condition) { throw $message } }
function Run-Setup($exe, [string[]]$arguments) {
    $p = Start-Process -FilePath $exe -ArgumentList $arguments -Wait -PassThru
    Require ($p.ExitCode -eq 0) "Setup process failed: $($p.ExitCode)"
}
Require (!(Test-Path $app) -and !(Test-Path $key) -and !(Test-Path $settings) -and
    !(Get-ItemProperty $run -Name $name -ErrorAction SilentlyContinue)) 'CI must start clean'
New-Item -ItemType Directory -Force -Path $out | Out-Null
& $iscc '/DAppVersion=0.1.0' "/DPayloadDir=$dist" "/DOutputPath=$out" "$PSScriptRoot/Desktop.iss"
Require ($LASTEXITCODE -eq 0) 'Desktop installer compilation failed'
$exe = Join-Path $out 'Setup-SameRoomVoice.exe'
$args = @('/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART','/SP-')
try {
    Run-Setup $exe $args
    Require (Test-Path "$app/SameRoomVoice.exe") 'App binary missing'
    Require (Test-Path $key) 'Uninstall registration missing'
    Require ((Get-ItemProperty $run -Name $name).$name -like '*--startup') 'Startup must be selected by default on clean install'
    Require (!(Test-Path "$app/driver")) 'Native driver must not be in desktop package'
    foreach ($name in @('msvcp140.dll','vcruntime140.dll','vcruntime140_1.dll')) {
        Require (Test-Path -LiteralPath (Join-Path $app $name) -PathType Leaf) "Installed runtime missing: $name"
    }
    $previousPath = $env:PATH
    try {
        $env:PATH = "$env:SystemRoot\System32;$env:SystemRoot"
        $p = Start-Process -FilePath "$app/srv_native_audio_probe.exe" -WorkingDirectory $app -ArgumentList '--runtime-check' -Wait -PassThru
        Require ($p.ExitCode -eq 0) ("Installed runtime check failed: 0x{0:X8}" -f $p.ExitCode)
    } finally { $env:PATH = $previousPath }
    if ($RequireVbCable) {
        Push-Location $app
        try {
            & "$app/srv_native_audio_probe.exe" --list
            Require ($LASTEXITCODE -eq 0) 'Installed endpoint enumeration failed'
            & "$app/srv_native_audio_probe.exe" --vbcable
            Require ($LASTEXITCODE -eq 0) 'Installed VB-CABLE endpoint/PCM round-trip failed'
        } finally { Pop-Location }
    }
    Remove-Item "$app/SameRoomVoice.exe"
    Run-Setup $exe ($args + @('/TASKS='))
    Require (Test-Path "$app/SameRoomVoice.exe") 'Repair failed'
    Require (!(Get-ItemProperty $run -Name $name -ErrorAction SilentlyContinue)) 'Startup opt-out failed'
    New-Item -Path $settings -Force | Out-Null
    New-ItemProperty -Path $settings -Name 'vbCableOwnedDevice' -Value 'CI-inert-ownership-fixture' -Force | Out-Null
    $uninstaller = Get-ChildItem $app -Filter 'unins*.exe' | Select-Object -First 1
    Run-Setup $uninstaller.FullName @('/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART')
    Require (!(Test-Path $key)) 'Uninstall registration remains'
    Require (!(Test-Path "$app/SameRoomVoice.exe")) 'App binary remains'
    Require (!(Get-ItemProperty $run -Name $name -ErrorAction SilentlyContinue)) 'Startup remains'
    Require (!(Get-ItemProperty $settings -Name 'vbCableOwnedDevice' -ErrorAction SilentlyContinue)) 'Ownership marker remains'
    if ($RequireVbCable) {
        & "$dist/srv_native_audio_probe.exe" --vbcable-present
        Require ($LASTEXITCODE -eq 0) 'Silent app uninstall must preserve installed VB-CABLE'
    }
    Write-Host 'PASS: desktop installer, default startup, repair, startup opt-out and silent uninstall.'
} finally {
    if (Test-Path $app) {
        $uninstaller = Get-ChildItem $app -Filter 'unins*.exe' | Select-Object -First 1
        if ($uninstaller) { Start-Process $uninstaller.FullName -ArgumentList '/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART' -Wait }
    }
}
