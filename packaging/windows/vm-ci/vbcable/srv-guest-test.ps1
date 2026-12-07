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
    $p = Start-Process -FilePath $probe -WorkingDirectory $dir -ArgumentList $arg -PassThru -RedirectStandardOutput $stdout -RedirectStandardError $stderr
    Require ($p.WaitForExit(180000)) "Probe timed out: $arg"
    foreach ($line in (Get-Content $stdout,$stderr)) { Report ([string]$line) }
    if ($strict) { Require ($p.ExitCode -eq 0) "Probe failed: $arg" }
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
    $expected = if (Test-Path -LiteralPath $marker) { (Get-Content -LiteralPath $marker -Raw).Trim() } else { '' }
    $actual = [string]$product.UUID
    $isUuid = $expected -match '^[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}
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
    # These experiment results are logged before the unchanged integrity test.
    Probe '--diagnose-vbcable' $app $false
    Probe '--diagnose-vbcable --com-mta' $app $false
    Probe '--diagnose-vbcable --gui-context' $app $false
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
    if ($verifiedGuest) { & shutdown.exe /s /t 0 }
}

    $matchesUuid = $isUuid -and $actual -eq $expected
    $nameOk = $env:COMPUTERNAME -eq 'SRV-AUDIO-CI'
    $mediaOk = $true
    if ($requireMedia) {
        $drive = [IO.Path]::GetPathRoot($marker).TrimEnd('\')
        $volume = Get-CimInstance Win32_LogicalDisk -Filter "DeviceID='$drive'"
        $mediaOk = $volume.DriveType -eq 5 -and $volume.VolumeName -eq 'SRV_CI'
    }
    Report "SRV_IDENTITY: computer=$env:COMPUTERNAME manufacturer=$($computer.Manufacturer) model=$($computer.Model) uuidMatches=$matchesUuid mediaMatches=$mediaOk markerPresent=$(Test-Path -LiteralPath $marker)"
    # The per-run SMBIOS UUID and corresponding marker on read-only host-built
    # media identify this exact disposable VM, independent of OEM model strings.
    # On resume the marker copied to the guest disk must still match its UUID.
    Require ($matchesUuid -and $mediaOk) 'Dedicated disposable guest identity did not match; see SRV_IDENTITY'
}
$verifiedGuest = $false
try {
    Assert-DisposableGuest "$work\SRV-DISPOSABLE-GUEST.txt" $false
    $verifiedGuest = $true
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
    Report 'SRV_RESULT: PASS vbcable reboot, installed PCM round trip, repair and uninstall'
} catch {
    $message = $_.Exception.Message
    try { DeviceReport } catch {}
    try {
        foreach ($line in (Get-Content "$env:windir\INF\setupapi.dev.log" -Tail 80 -ErrorAction SilentlyContinue)) { Report ([string]$line) }
        Report ("SRV_RESULT: FAIL " + $message)
    } catch {}
    throw
} finally {
    & shutdown.exe /s /t 0
}
