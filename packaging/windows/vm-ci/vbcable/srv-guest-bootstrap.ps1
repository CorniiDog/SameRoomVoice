# First interactive logon of the isolated, freshly installed QEMU guest.
$ErrorActionPreference = 'Stop'
$work = 'C:\SRV-CI'
function Report([string]$message) {
    $port = [IO.Ports.SerialPort]::new('COM1',115200)
    try { $port.Open(); $port.WriteLine($message) } finally { $port.Dispose() }
}
function Require($condition, $message) { if (!$condition) { throw $message } }
function Run-Installer([string]$file,[string[]]$options,[int]$timeout=120) {
    $process = Start-Process -FilePath $file -WorkingDirectory (Split-Path -Parent $file) -ArgumentList $options -PassThru
    Require ($process.WaitForExit($timeout*1000)) "Installer timed out: $file"
    Require ($process.ExitCode -in @(0,3010)) "Installer exit code $($process.ExitCode): $file"
}
function Probe([string]$arg) {
    $app = Join-Path $env:LOCALAPPDATA 'Programs\SameRoomVoice'
    $probe = Join-Path $app 'srv_native_audio_probe.exe'
    $stdout = Join-Path $work 'probe-before.stdout'
    $stderr = Join-Path $work 'probe-before.stderr'
    Require (Test-Path -LiteralPath $probe -PathType Leaf) "Packaged probe missing: $probe"
    $p = Start-Process -FilePath $probe -WorkingDirectory $app -ArgumentList $arg -PassThru -RedirectStandardOutput $stdout -RedirectStandardError $stderr
    if (!$p.WaitForExit(60000)) {
        try { $p.Kill() } catch {}
        throw "Probe timed out: $arg"
    }
    $p.WaitForExit()
    $exitCode = $p.ExitCode
    $hex = '0x{0:X8}' -f $exitCode
    Report "SRV_PROBE: $arg exit=$exitCode ($hex) stdoutBytes=$((Get-Item -LiteralPath $stdout).Length) stderrBytes=$((Get-Item -LiteralPath $stderr).Length)"
    foreach ($line in (Get-Content -LiteralPath $stdout,$stderr)) { Report ([string]$line) }
    Require ($exitCode -eq 0) "Probe failed: $arg ($hex)"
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
try {
    Assert-DisposableGuest "$PSScriptRoot\SRV-DISPOSABLE-GUEST.txt" $true
    $verifiedGuest = $true
    Require (!(Test-Path $work)) 'Guest work directory already exists'
    New-Item -ItemType Directory -Path $work | Out-Null
    Copy-Item "$PSScriptRoot\package" "$work\package" -Recurse
    Copy-Item "$PSScriptRoot\srv-guest-test.ps1","$PSScriptRoot\SRV-DISPOSABLE-GUEST.txt","$PSScriptRoot\vendor.zip","$PSScriptRoot\ci-capture-consent.ps1" $work
    $package = Join-Path $work 'package'
    $manifest = @(Get-Content "$package\SHA256SUMS.txt")
    Require ($manifest.Count -eq 1 -and $manifest[0] -match '^([A-Fa-f0-9]{64})  Setup-SameRoomVoice\.exe$') 'Unexpected candidate manifest'
    $hash = $Matches[1]
    $setup = Join-Path $package 'Setup-SameRoomVoice.exe'
    Require ((Get-FileHash -LiteralPath $setup -Algorithm SHA256).Hash -eq $hash) 'Candidate hash mismatch'
    foreach ($name in @('AudioEndpointBuilder','Audiosrv')) {
        Set-Service -Name $name -StartupType Automatic
        Start-Service -Name $name
        Require ((Get-Service $name).Status -eq 'Running') "Audio service unavailable: $name"
    }
    Report 'SRV_STAGE: clean guest; installing the actual desktop candidate'
    Run-Installer $setup @('/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART','/SP-')
    $app = Join-Path $env:LOCALAPPDATA 'Programs\SameRoomVoice'
    $key = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\SameRoomVoice.Desktop_is1'
    $run = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'
    $name = 'SameRoomVoice.Desktop'
    Require ((Test-Path "$app\SameRoomVoice.exe") -and (Test-Path $key)) 'Desktop installation failed'
    Require ((Get-ItemProperty $run -Name $name).$name -like '*--startup') 'Default sign-in startup missing'
    Require (!(Test-Path "$app\driver")) 'Unexpected native-driver payload'
    foreach ($name in @('msvcp140.dll','vcruntime140.dll','vcruntime140_1.dll','Qt6Core.dll','Qt6Multimedia.dll','Qt6Network.dll','Qt6Widgets.dll')) {
        $file = Join-Path $app $name
        Require (Test-Path -LiteralPath $file -PathType Leaf) "Installed runtime dependency missing: $name"
        Report "SRV_RUNTIME: $name version=$((Get-Item -LiteralPath $file).VersionInfo.FileVersion)"
    }
    # Distinguish process-loader failure from an actual PnP enumeration
    # failure. Both must pass; no device query is skipped or mocked.
    Probe '--runtime-check'
    Probe '--vbcable-missing'
    # Verify default startup, then opt out through the real installer before
    # reboot so that the background app cannot race with the transport probe.
    Run-Installer $setup @('/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART','/SP-','/TASKS=')
    Require (!(Get-ItemProperty $run -Name $name -ErrorAction SilentlyContinue)) 'Startup opt-out failed'
    $archive = Join-Path $work 'vendor.zip'
    Require ((Get-Item $archive).Length -le 8MB -and
        (Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash -eq 'bc44e8974191a5a2427d6c979e2dab08dbb09925f3f435dfa2f0ba3e45b6eb90') 'Vendor archive hash mismatch'
    $payload = Join-Path $work 'vendor'
    Expand-Archive -LiteralPath $archive -DestinationPath $payload
    $vendor = Join-Path $payload 'VBCABLE_Setup_x64.exe'
    # The Windows build job independently verifies Authenticode on this exact
    # executable and archive. The guest has no network for online revocation.
    # The normal guest driver-signing policy remains in effect.
    Require ((Get-FileHash -LiteralPath $vendor -Algorithm SHA256).Hash -eq
        '734c35dfa6d98f48782a451633ceb471166ec70d60482fd89a1123d0ee3c4f41') 'Vendor executable hash mismatch'
    Report 'SRV_STAGE: installing signed official VB-CABLE'
    Run-Installer $vendor @('-i','-h')
    (Get-CimInstance Win32_OperatingSystem).LastBootUpTime.ToUniversalTime().Ticks.ToString() |
        Set-Content -LiteralPath "$work\before-boot.txt" -Encoding ascii
    $action = New-ScheduledTaskAction -Execute 'powershell.exe' -Argument '-NoProfile -ExecutionPolicy Bypass -File C:\SRV-CI\srv-guest-test.ps1'
    # Process-local script policy only, as in Windows Setup bootstrap; no
    # machine policy, certificate trust or driver security changes.
    $trigger = New-ScheduledTaskTrigger -AtLogOn -User "$env:COMPUTERNAME\Administrator"
    $principal = New-ScheduledTaskPrincipal -UserId "$env:COMPUTERNAME\Administrator" -LogonType Interactive -RunLevel Highest
    Register-ScheduledTask -TaskName 'SRV-DisposableAudioTest' -Action $action -Trigger $trigger -Principal $principal -Force | Out-Null
    Report 'SRV_STAGE: rebooting only the isolated guest after VB-CABLE setup'
    Require $verifiedGuest 'Refusing to reboot an unverified guest'
    & shutdown.exe /r /t 0
    Require ($LASTEXITCODE -eq 0) 'Guest reboot request failed'
} catch {
    try {
        foreach ($line in (Get-Content "$env:windir\INF\setupapi.dev.log" -Tail 60 -ErrorAction SilentlyContinue)) { Report ([string]$line) }
        Report ('SRV_RESULT: FAIL bootstrap: ' + $_.Exception.Message)
    } catch {}
    throw
}
