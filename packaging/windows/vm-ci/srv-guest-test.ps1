$ErrorActionPreference = 'Stop'
$work = 'C:\SRV-CI'
$package = Join-Path $work 'package'
$transcript = Join-Path $work 'guest-test.log'
$started = $false
function Report([string]$message) {
    $port = [IO.Ports.SerialPort]::new('COM1',115200)
    try { $port.Open(); $port.WriteLine($message) } finally { $port.Dispose() }
}
function Send-Log([string]$path,[int]$tail=100) {
    if (Test-Path $path) {
        Report ("SRV_LOG: " + (Split-Path $path -Leaf))
        foreach ($line in (Get-Content -LiteralPath $path -Tail $tail)) {
            Report ([string]$line)
        }
    }
}
try {
    $computer = Get-CimInstance Win32_ComputerSystem
    if ($env:COMPUTERNAME -ne 'SRV-AUDIO-CI' -or $computer.Manufacturer -notmatch 'QEMU' -or
        !(Test-Path "$work\SRV-DISPOSABLE-GUEST.txt")) { throw 'Not the disposable guest' }
    Unregister-ScheduledTask -TaskName 'SRV-DisposableAudioTest' -Confirm:$false
    Start-Transcript -Path $transcript -Force | Out-Null
    $started = $true
    Report 'SRV_STAGE: guest rebooted; verifying test certificate and package hashes'
    # The build artifact is obtained from trusted main by the host. Recheck its
    # manifest before importing its public certificate into the throwaway guest.
    $root = (Resolve-Path $package).Path
    foreach ($entry in (Get-Content "$package\SHA256SUMS.txt")) {
        if ($entry -notmatch '^([A-Fa-f0-9]{64})  (.+)$') { throw 'Invalid checksum manifest' }
        $expected = $Matches[1]
        $path = [IO.Path]::GetFullPath((Join-Path $root $Matches[2]))
        if (!$path.StartsWith($root + '\',[StringComparison]::OrdinalIgnoreCase)) { throw 'Unsafe manifest path' }
        if ((Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash -ne $expected) { throw "Hash mismatch: $path" }
    }
    $cer = Join-Path $package 'SameRoomVoice-TEST.cer'
    Import-Certificate -FilePath $cer -CertStoreLocation Cert:\LocalMachine\Root | Out-Null
    Import-Certificate -FilePath $cer -CertStoreLocation Cert:\LocalMachine\TrustedPublisher | Out-Null
    foreach ($service in @('AudioEndpointBuilder','Audiosrv')) {
        Set-Service $service -StartupType Automatic
        Start-Service $service
    }
    Report 'SRV_STAGE: installing driver and exercising actual audio endpoint'
    & "$package\test-native-vm.ps1" -ConfirmDisposableVM -VerifyAudio
    Stop-Transcript | Out-Null
    $started = $false
    Send-Log $transcript 80
    Send-Log "$package\vm-test-logs\audio.stdout.log" 60
    Send-Log "$package\vm-test-logs\audio.stderr.log" 60
    Report 'SRV_RESULT: PASS installed driver, stereo PCM round trip, repair and uninstall'
} catch {
    $message = $_.Exception.Message
    if ($started) { Stop-Transcript | Out-Null }
    try {
        Send-Log $transcript 80
        foreach ($file in @('install.log','repair.log','audio.stdout.log','audio.stderr.log','uninstall.log')) {
            Send-Log "$package\vm-test-logs\$file" 80
        }
        Send-Log "$env:windir\INF\setupapi.dev.log" 100
        Report ("SRV_RESULT: FAIL " + $message)
    } catch {}
    throw
} finally {
    shutdown.exe /s /t 3 /f
}
