# Read-only audit: disposable GitHub-hosted test runner only.
$ErrorActionPreference = 'Stop'
if ($env:GITHUB_ACTIONS -ne 'true' -or $env:RUNNER_ENVIRONMENT -ne 'github-hosted' -or
    $env:RUNNER_OS -ne 'Windows' -or $env:RUNNER_ARCH -ne 'X64' -or
    $env:GITHUB_REF -ne 'refs/heads/temp/vbcable-root-cause') {
    throw 'Refusing capture privacy experiment outside the dedicated hosted test branch.'
}
$consent = 'SOFTWARE\Microsoft\Windows\CurrentVersion\CapabilityAccessManager\ConsentStore\microphone'
$legacy = 'SOFTWARE\Microsoft\Windows\CurrentVersion\DeviceAccess\Global\{2EEF81BE-33FA-4800-9670-1CD474972C3F}'
foreach ($hive in @('HKLM:','HKCU:')) {
    foreach ($suffix in @($consent,"$consent\NonPackaged",$legacy)) {
        $path = Join-Path $hive $suffix
        $value = Get-ItemPropertyValue -LiteralPath $path -Name Value -ErrorAction SilentlyContinue
        if ($null -eq $value) { $value = '<missing>' }
        Write-Host "CAPTURE_CONSENT: $path Value=$value"
    }
    $policy = Join-Path $hive 'SOFTWARE\Policies\Microsoft\Windows\AppPrivacy'
    foreach ($name in @('LetAppsAccessMicrophone','LetAppsAccessMicrophone_ForceAllowUnsigned','LetAppsAccessMicrophone_ForceDenyUnsigned')) {
        $value = Get-ItemPropertyValue -LiteralPath $policy -Name $name -ErrorAction SilentlyContinue
        if ($null -eq $value) { $value = '<missing>' }
        Write-Host "CAPTURE_POLICY: $policy $name=$value"
    }
}
$mdm = 'HKLM:\SOFTWARE\Microsoft\PolicyManager\current\device\Privacy'
foreach ($name in @('LetAppsAccessMicrophone','LetAppsAccessMicrophone_ForceAllowUnsigned','LetAppsAccessMicrophone_ForceDenyUnsigned')) {
    $value = Get-ItemPropertyValue -LiteralPath $mdm -Name $name -ErrorAction SilentlyContinue
    if ($null -eq $value) { $value = '<missing>' }
    Write-Host "CAPTURE_MDM: $name=$value"
}
Get-Service camsvc,AudioEndpointBuilder,Audiosrv -ErrorAction SilentlyContinue |
    Format-Table Name,Status,StartType -AutoSize | Out-String | Write-Host
Write-Host "CAPTURE_SESSION: $([Diagnostics.Process]::GetCurrentProcess().SessionId)"
# This WinRT query is supplementary; desktop/PowerShell contexts may not
# expose a meaningful capability status. Do not equate unavailable with denied.
try {
    $null = [Windows.Devices.Enumeration.DeviceAccessInformation,Windows.Devices.Enumeration,ContentType=WindowsRuntime]
    $null = [Windows.Devices.Enumeration.DeviceClass,Windows.Devices.Enumeration,ContentType=WindowsRuntime]
    $access = [Windows.Devices.Enumeration.DeviceAccessInformation]::CreateFromDeviceClass(
        [Windows.Devices.Enumeration.DeviceClass]::AudioCapture)
    Write-Host "CAPTURE_WINRT: $($access.CurrentStatus)"
} catch {
    Write-Host "CAPTURE_WINRT: unavailable ($($_.Exception.Message))"
}
