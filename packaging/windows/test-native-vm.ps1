param([switch]$ConfirmDisposableVM, [switch]$VerifyAudio)
$ErrorActionPreference = 'Stop'
if (!$ConfirmDisposableVM) { throw 'Run only in an isolated snapshot-backed test VM.' }
$setup = Get-ChildItem $PSScriptRoot -Filter 'SameRoomVoice-DEV-TEST-VM-Setup-*.exe'
if (@($setup).Count -ne 1) { throw 'Expected one development installer' }
$certificate = [System.Security.Cryptography.X509Certificates.X509Certificate2]::new((Join-Path $PSScriptRoot 'SameRoomVoice-TEST.cer'))
$sig = Get-AuthenticodeSignature -LiteralPath $setup.FullName
if ($sig.Status -ne 'Valid' -or $sig.SignerCertificate.Thumbprint -ne $certificate.Thumbprint) { throw 'Verify the test certificate and setup signature in the VM first' }
$appDir = Join-Path $env:ProgramFiles 'SameRoomVoice'
$key = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\SameRoomVoice.Native_is1'
$runKey = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Run'
$logs = Join-Path $PSScriptRoot 'vm-test-logs'
function OwnedDevices {
    @(Get-PnpDevice -PresentOnly | Where-Object {
        $_.Class -eq 'MEDIA' -and
        (Get-PnpDeviceProperty -InstanceId $_.InstanceId -KeyName DEVPKEY_Device_HardwareIds -ErrorAction SilentlyContinue).Data -contains 'ROOT\SAMEROOMVOICE'
    })
}
function Run-Installer($exe,$log,[string[]]$extra) {
    $p = Start-Process $exe -ArgumentList (@('/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART',('/LOG="' + $log + '"')) + $extra) -PassThru -Wait
    if ($p.ExitCode -ne 0) { throw "Installer failed: $($p.ExitCode). See $log" }
}
if ((Test-Path $appDir) -or (Test-Path $key) -or (OwnedDevices).Count -ne 0) { throw 'VM must start clean' }
New-Item -ItemType Directory -Force $logs | Out-Null
Run-Installer $setup.FullName "$logs/install.log" @('/SP-','/TASKS=autostart')
$devices = @(OwnedDevices)
if ($devices.Count -ne 1 -or $devices[0].Status -ne 'OK') { throw 'Native device did not start; check SetupAPI and reboot requirement' }
if ((Get-PnpDeviceProperty -InstanceId $devices[0].InstanceId -KeyName DEVPKEY_Device_Service).Data -ne 'SameRoomVoiceAudio') { throw 'Wrong service' }
if (!(Test-Path $key)) { throw 'Uninstall registration missing' }
if ((Get-ItemProperty $runKey -Name SameRoomVoice).SameRoomVoice -notlike '*--startup') { throw 'Startup registration missing' }
Run-Installer $setup.FullName "$logs/repair.log" @('/SP-','/TASKS=autostart')
if (@(OwnedDevices).Count -ne 1) { throw 'Repair changed owned device count' }
if ($VerifyAudio) {
    $probe = Join-Path $appDir 'srv_native_audio_probe.exe'
    $probeSig = Get-AuthenticodeSignature -LiteralPath $probe
    if ($probeSig.Status -ne 'Valid' -or $probeSig.SignerCertificate.Thumbprint -ne $certificate.Thumbprint) {
        throw 'Native audio probe signature mismatch'
    }
    $p = Start-Process $probe -WorkingDirectory $appDir -RedirectStandardOutput "$logs/audio.stdout.log" -RedirectStandardError "$logs/audio.stderr.log" -PassThru
    if (!$p.WaitForExit(90000)) { $p.Kill(); throw 'Native audio probe timed out' }
    $p.Refresh()
    Get-Content "$logs/audio.stdout.log" | Write-Host
    Get-Content "$logs/audio.stderr.log" | Write-Host
    if ($p.ExitCode -ne 0) { throw "Native audio probe failed: $($p.ExitCode)" }
}
$uninstaller = Get-ChildItem $appDir -Filter 'unins*.exe' | Select-Object -First 1
if ((Get-AuthenticodeSignature $uninstaller.FullName).Status -ne 'Valid') { throw 'Uninstaller signature invalid' }
Run-Installer $uninstaller.FullName "$logs/uninstall.log" @()
if (@(OwnedDevices).Count -ne 0) { throw 'Device remains; check reboot requirement' }
if ((Test-Path $key) -or (Test-Path "$appDir/SameRoomVoice.exe")) { throw 'Product remains after uninstall' }
if (Get-ItemProperty $runKey -Name SameRoomVoice -ErrorAction SilentlyContinue) { throw 'Startup entry remains' }
Write-Host 'PASS: native clean install, same-package repair, uninstall.'
if ($VerifyAudio) { Write-Host 'PASS: actual native PCM round trip. Default-role and physical-mic testing remain separate.' }
