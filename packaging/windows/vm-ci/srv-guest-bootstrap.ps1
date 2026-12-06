# This is executed by Windows Setup in the disposable QEMU guest only.
# Do not run on the GitHub runner or a daily-use Windows system.
$ErrorActionPreference = 'Stop'
$work = 'C:\SRV-CI'
function Assert-Guest {
    $computer = Get-CimInstance Win32_ComputerSystem
    if ($env:COMPUTERNAME -ne 'SRV-AUDIO-CI' -or
        $computer.Manufacturer -notmatch 'QEMU' -or
        !(Test-Path (Join-Path $PSScriptRoot 'SRV-DISPOSABLE-GUEST.txt'))) {
        throw 'Refusing to change boot policy outside the dedicated QEMU guest'
    }
}
function Report([string]$message) {
    $port = [IO.Ports.SerialPort]::new('COM1',115200)
    try { $port.Open(); $port.WriteLine($message) } finally { $port.Dispose() }
}
try {
    Assert-Guest
    if (Test-Path $work) { throw 'Expected a fresh guest' }
    Report 'SRV_STAGE: first logon; staging trusted development package'
    New-Item -ItemType Directory -Path $work | Out-Null
    Copy-Item (Join-Path $PSScriptRoot 'package') "$work\package" -Recurse
    Copy-Item "$PSScriptRoot\srv-guest-test.ps1","$PSScriptRoot\SRV-DISPOSABLE-GUEST.txt" $work
    # Use the guest's own boot store. Secure Boot is not configured in this
    # disposable BIOS VM; no host boot, TPM, BitLocker or CI settings touched.
    & bcdedit.exe /set testsigning on
    if ($LASTEXITCODE -ne 0) { throw 'Guest refused test signing' }
    $action = New-ScheduledTaskAction -Execute 'powershell.exe' -Argument '-NoProfile -ExecutionPolicy Bypass -File C:\SRV-CI\srv-guest-test.ps1'
    $trigger = New-ScheduledTaskTrigger -AtLogOn -User "$env:COMPUTERNAME\Administrator"
    $principal = New-ScheduledTaskPrincipal -UserId "$env:COMPUTERNAME\Administrator" -LogonType Interactive -RunLevel Highest
    Register-ScheduledTask -TaskName 'SRV-DisposableAudioTest' -Action $action -Trigger $trigger -Principal $principal -Force | Out-Null
    Report 'SRV_STAGE: rebooting isolated guest into test-signing mode'
    shutdown.exe /r /t 3 /f
} catch {
    try { Report ('SRV_RESULT: FAIL bootstrap: ' + $_.Exception.Message) } catch {}
    throw
}
