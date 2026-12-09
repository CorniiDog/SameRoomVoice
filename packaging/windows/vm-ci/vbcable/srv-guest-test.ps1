# Resume once after an actual guest reboot, never on the host.
$ErrorActionPreference = 'Stop'
$work = 'C:\SRV-CI'
$app = Join-Path $env:LOCALAPPDATA 'Programs\SameRoomVoice'
$key = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\SameRoomVoice.Desktop_is1'
$run = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'
$name = 'SameRoomVoice.Desktop'
function Report([string]$message) {
    $port = [IO.Ports.SerialPort]::new('COM1',115200)
    try { $port.Open(); $port.WriteLine($message) } finally { $port.Dispose() }
}
function Require($condition,$message) { if (!$condition) { throw $message } }
function Run-Installer([string]$file,[string[]]$options,[int]$timeout=120) {
    $process = Start-Process -FilePath $file -WorkingDirectory (Split-Path -Parent $file) -ArgumentList $options -PassThru
    Require ($process.WaitForExit($timeout*1000)) "Installer timed out: $file"
    Require ($process.ExitCode -eq 0) "Installer exit code $($process.ExitCode): $file"
}
function Probe([string]$arg,[string]$dir=$app,[bool]$strict=$true) {
    $probe = Join-Path $dir 'srv_native_audio_probe.exe'
    $stdout = Join-Path $work 'probe.stdout'
    $stderr = Join-Path $work 'probe.stderr'
    Require (Test-Path -LiteralPath $probe -PathType Leaf) "Packaged probe missing: $probe"
    $p = Start-Process -FilePath $probe -WorkingDirectory $dir -ArgumentList $arg -PassThru -RedirectStandardOutput $stdout -RedirectStandardError $stderr
    if (!$p.WaitForExit(180000)) {
        try { $p.Kill() } catch {}
        throw "Probe timed out: $arg"
    }
    $p.WaitForExit()
    $exitCode = $p.ExitCode
    $hex = '0x{0:X8}' -f $exitCode
    Report "SRV_PROBE: $arg exit=$exitCode ($hex) stdoutBytes=$((Get-Item -LiteralPath $stdout).Length) stderrBytes=$((Get-Item -LiteralPath $stderr).Length)"
    foreach ($line in (Get-Content -LiteralPath $stdout,$stderr)) { Report ([string]$line) }
    if ($strict) { Require ($exitCode -eq 0) "Probe failed: $arg ($hex)" }
}
function DeviceReport {
    $report = Get-PnpDevice -Class Media,AudioEndpoint -ErrorAction SilentlyContinue |
        Format-Table Status,Class,FriendlyName,InstanceId -AutoSize | Out-String
    foreach ($line in ($report -split "\r?\n")) { Report $line }
    Probe '--list' $app $false
}
function Assert-DisposableGuest([string]$marker,[bool]$requireMedia) {
    $computer = Get-CimInstance Win32_ComputerSystem
    $product = Get-CimInstance Win32_ComputerSystemProduct
    $markerPresent = Test-Path -LiteralPath $marker -PathType Leaf
    $expectedText = if ($markerPresent) { (Get-Content -LiteralPath $marker -Raw).Trim() } else { '' }
    $expected = [guid]::Empty
    $actual = [guid]::Empty
    $expectedValid = [guid]::TryParseExact($expectedText, 'D', [ref]$expected)
    $actualValid = [guid]::TryParseExact([string]$product.UUID, 'D', [ref]$actual)
    $matchesUuid = $markerPresent -and $expectedValid -and $actualValid -and
        $expected -ne [guid]::Empty -and $actual -eq $expected
    $mediaOk = $true
    if ($requireMedia) {
        $drive = [IO.Path]::GetPathRoot($marker).TrimEnd('\')
        $volume = Get-CimInstance Win32_LogicalDisk -Filter "DeviceID='$drive'"
        $mediaOk = $null -ne $volume -and $volume.DriveType -eq 5 -and $volume.VolumeName -eq 'SRV_CI'
    }
    Report "SRV_IDENTITY: computer=$env:COMPUTERNAME manufacturer=$($computer.Manufacturer) model=$($computer.Model) expectedUuidValid=$expectedValid actualUuidValid=$actualValid uuidMatches=$matchesUuid mediaMatches=$mediaOk markerPresent=$markerPresent"
    # A nonempty per-run SMBIOS UUID matching the marker on the host-created
    # read-only CD identifies the isolated guest. After reboot, the previously
    # verified marker copied to its disk must still match the same UUID.
    Require ($matchesUuid -and $mediaOk) 'Dedicated disposable guest identity did not match; see SRV_IDENTITY'
}
$verifiedGuest = $false
$consent = @()
try {
    Assert-DisposableGuest "$work\SRV-DISPOSABLE-GUEST.txt" $false
    $verifiedGuest = $true
    . "$work\ci-capture-consent.ps1"
    Unregister-ScheduledTask -TaskName 'SRV-DisposableAudioTest' -Confirm:$false
    $before = [long](Get-Content -LiteralPath "$work\before-boot.txt")
    $after = (Get-CimInstance Win32_OperatingSystem).LastBootUpTime.ToUniversalTime().Ticks
    Require ($after -gt $before) 'Boot timestamp did not advance'
    Report "SRV_STAGE: actual guest reboot verified ($before -> $after)"
    foreach ($name in @('AudioEndpointBuilder','Audiosrv')) {
        Start-Service -Name $name
        Require ((Get-Service $name).Status -eq 'Running') "Audio service unavailable: $name"
    }
    $name = 'SameRoomVoice.Desktop'
    Require (!(Get-Process SameRoomVoice -ErrorAction SilentlyContinue)) 'Unexpected startup application before audio test'
    DeviceReport
    Probe '--vbcable-present'
    $consent = @(Set-CiCaptureConsent)
    Report 'SRV_STAGE: enabled capture only for the verified disposable guest account'
    Probe '--microphone-privacy-not-denied'
    Probe '--vbcable'
    # Repair the actual installed executable and repeat audio after repair.
    $setup = Join-Path $work 'package\Setup-SameRoomVoice.exe'
    Remove-Item "$app\SameRoomVoice.exe"
    Run-Installer $setup @('/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART','/SP-','/TASKS=')
    Require ((Test-Path "$app\SameRoomVoice.exe") -and !(Get-ItemProperty $run -Name $name -ErrorAction SilentlyContinue)) 'Repair or startup opt-out failed'
    Probe '--vbcable'
    # Copy only installed runtime into the disposable guest work directory to
    # verify cable survival after the real application uninstaller runs.
    $verifyDir = Join-Path $work 'verify-after-uninstall'
    Copy-Item -LiteralPath $app -Destination $verifyDir -Recurse
    $uninstaller = Get-ChildItem $app -Filter 'unins*.exe' | Select-Object -First 1
    Require ($null -ne $uninstaller) 'Missing desktop uninstaller'
    Run-Installer $uninstaller.FullName @('/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART')
    Require (!(Test-Path $key) -and !(Test-Path "$app\SameRoomVoice.exe") -and
        !(Get-ItemProperty $run -Name $name -ErrorAction SilentlyContinue)) 'Desktop uninstall did not remove owned files/registration'
    Probe '--vbcable-present' $verifyDir
    Probe '--vbcable' $verifyDir
    Restore-CiCaptureConsent $consent
    $consent = @()
    Report 'SRV_RESULT: PASS vbcable reboot, installed PCM round trip, repair and uninstall'
} catch {
    $message = $_.Exception.Message
    if ($verifiedGuest) { try { DeviceReport } catch {} }
    try {
        foreach ($line in (Get-Content "$env:windir\INF\setupapi.dev.log" -Tail 80 -ErrorAction SilentlyContinue)) { Report ([string]$line) }
        Report ("SRV_RESULT: FAIL " + $message)
    } catch {}
    throw
} finally {
    if ($verifiedGuest) {
        try { if ($consent.Count) { Restore-CiCaptureConsent $consent } }
        finally { & shutdown.exe /s /t 0 }
    }
}
