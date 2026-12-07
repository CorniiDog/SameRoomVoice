# Read-only audit: disposable GitHub-hosted test runner only.
$ErrorActionPreference = 'Stop'
if ($env:GITHUB_ACTIONS -ne 'true' -or $env:RUNNER_ENVIRONMENT -ne 'github-hosted' -or
    $env:RUNNER_OS -ne 'Windows' -or $env:RUNNER_ARCH -ne 'X64' -or
    $env:GITHUB_REF -ne 'refs/heads/temp/vbcable-root-cause') {
    throw 'Refusing capture privacy experiment outside the dedicated hosted test branch.'
}
# Missing keys and missing values are normal. Use the read-only .NET API
# rather than Get-ItemPropertyValue (which can throw a terminating exception
# even with -ErrorAction SilentlyContinue in Windows PowerShell 5.1).
function Read-ConsentValue([string]$path,[string]$name) {
    try {
        $registryPath = $path.Replace('HKLM:\','HKEY_LOCAL_MACHINE\').Replace('HKCU:\','HKEY_CURRENT_USER\')
        $value = [Microsoft.Win32.Registry]::GetValue($registryPath,$name,$null)
        if ($null -eq $value) { return '<missing>' }
        if ($value -is [array]) { return ($value -join ',') }
        return [string]$value
    } catch {
        return ('<unreadable: ' + $_.Exception.GetType().Name + '>')
    }
}
$consent = 'SOFTWARE\Microsoft\Windows\CurrentVersion\CapabilityAccessManager\ConsentStore\microphone'
$legacy = 'SOFTWARE\Microsoft\Windows\CurrentVersion\DeviceAccess\Global\{2EEF81BE-33FA-4800-9670-1CD474972C3F}'
foreach ($hive in @('HKLM:','HKCU:')) {
    foreach ($suffix in @($consent,"$consent\NonPackaged",$legacy)) {
        $path = Join-Path $hive $suffix
        $value = Read-ConsentValue $path 'Value'
        if ($null -eq $value) { $value = '<missing>' }
        Write-Host "CAPTURE_CONSENT: $path Value=$value"
    }
    $policy = Join-Path $hive 'SOFTWARE\Policies\Microsoft\Windows\AppPrivacy'
    foreach ($name in @('LetAppsAccessMicrophone','LetAppsAccessMicrophone_ForceAllowUnsigned','LetAppsAccessMicrophone_ForceDenyUnsigned')) {
        $value = Read-ConsentValue $policy $name
        if ($null -eq $value) { $value = '<missing>' }
        Write-Host "CAPTURE_POLICY: $policy $name=$value"
    }
}
$mdm = 'HKLM:\SOFTWARE\Microsoft\PolicyManager\current\device\Privacy'
foreach ($name in @('LetAppsAccessMicrophone','LetAppsAccessMicrophone_ForceAllowUnsigned','LetAppsAccessMicrophone_ForceDenyUnsigned')) {
    $value = Read-ConsentValue $mdm $name
    if ($null -eq $value) { $value = '<missing>' }
    Write-Host "CAPTURE_MDM: $name=$value"
}
foreach ($name in @('camsvc','AudioEndpointBuilder','Audiosrv')) {
    try {
        $service = Get-Service -Name $name -ErrorAction Stop
        Write-Host "CAPTURE_SERVICE: $name status=$($service.Status) start=$($service.StartType)"
    } catch {
        Write-Host "CAPTURE_SERVICE: $name unavailable"
    }
}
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
