# Signed vendor-driver integration gate, ONLY on a disposable GitHub-hosted
# Windows runner. No changes to boot security, certificate trust, or host policy.
# Unattended setup flags are CI-only. No automatic reboot.
$ErrorActionPreference = 'Stop'
if ($env:GITHUB_ACTIONS -ne 'true' -or $env:RUNNER_ENVIRONMENT -ne 'github-hosted' -or
    $env:RUNNER_OS -ne 'Windows' -or $env:RUNNER_ARCH -ne 'X64') {
    throw 'Refusing to install a driver outside a disposable GitHub-hosted Windows x64 runner.'
}
$root = (Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
$probe = Join-Path $root 'dist/srv_native_audio_probe.exe'
$env:PATH = "$env:QT_ROOT_DIR/bin;$env:PATH"
function Require($condition, $message) { if (!$condition) { throw $message } }
function Probe([string]$arg) {
    & $probe $arg
    Require ($LASTEXITCODE -eq 0) "SameRoomVoice probe failed: $arg"
}
function Report {
    Get-PnpDevice -Class Media,AudioEndpoint -ErrorAction Continue |
        Format-Table Status,Class,FriendlyName,InstanceId -AutoSize | Out-String | Write-Host
    Get-Service AudioEndpointBuilder,Audiosrv | Format-Table -AutoSize | Out-String | Write-Host
    & $probe --list
}
$work = Join-Path $env:RUNNER_TEMP ('srv-real-cable-' + [guid]::NewGuid())
New-Item -ItemType Directory -Path $work | Out-Null
try {
    foreach ($name in @('AudioEndpointBuilder','Audiosrv')) {
        Set-Service -Name $name -StartupType Automatic
        Start-Service -Name $name
        Require ((Get-Service $name).Status -eq 'Running') "Audio service $name is unavailable"
    }
    Probe '--vbcable-missing'
    $archive = Join-Path $work 'vendor.zip'
    Invoke-WebRequest -Uri 'https://download.vb-audio.com/Download_CABLE/VBCABLE_Driver_Pack46.zip' -OutFile $archive -MaximumRedirection 0 -TimeoutSec 60
    Require ((Get-Item $archive).Length -le 8MB) 'Vendor archive exceeded size limit'
    Require ((Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash -eq
        'bc44e8974191a5a2427d6c979e2dab08dbb09925f3f435dfa2f0ba3e45b6eb90') 'Vendor archive mismatch'
    $payload = Join-Path $work 'payload'
    Expand-Archive -LiteralPath $archive -DestinationPath $payload
    $setup = Join-Path $payload 'VBCABLE_Setup_x64.exe'
    Require ((Get-FileHash -LiteralPath $setup -Algorithm SHA256).Hash -eq
        '734c35dfa6d98f48782a451633ceb471166ec70d60482fd89a1123d0ee3c4f41') 'Vendor installer mismatch'
    $sig = Get-AuthenticodeSignature -LiteralPath $setup
    Require ($sig.Status -eq 'Valid' -and $sig.SignerCertificate -and
        $sig.SignerCertificate.GetNameInfo([System.Security.Cryptography.X509Certificates.X509NameType]::SimpleName,$false) -eq
        'BUREL VINCENT Entrepreneur individuel') 'Vendor signature/publisher invalid'
    $process = Start-Process -FilePath $setup -WorkingDirectory $payload -ArgumentList '-i','-h' -PassThru
    if (!$process.WaitForExit(120000)) {
        throw 'Vendor unattended installation timed out; driver integration is NOT validated.'
    }
    Require ($process.ExitCode -in @(0,3010)) "Vendor installer exit code: $($process.ExitCode)"
    & pnputil.exe /scan-devices
    Start-Sleep -Seconds 8
    Report
    Probe '--vbcable-present'
    Write-Host '=== Windows capabilities and session ==='
    Get-CimInstance Win32_OperatingSystem | Select-Object Caption,Version,BuildNumber | Format-List | Out-String | Write-Host
    Write-Host "Process session: $([Diagnostics.Process]::GetCurrentProcess().SessionId)"
    if (Get-Command Get-WindowsFeature -ErrorAction SilentlyContinue) {
        Get-WindowsFeature -Name Server-Media-Foundation -ErrorAction Continue | Format-List Name,InstallState | Out-String | Write-Host
    } else {
        Write-Host 'Server feature inspection not available; native MFStartup diagnostic will determine availability.'
    }
    # Native exit codes from experimental probes are recorded, not terminating.
    # The strict round trip below explicitly checks its own exit code.
    $PSNativeCommandUseErrorActionPreference = $false
    Write-Host '=== Matrix: normal Qt initialization ==='
    & $probe --diagnose-vbcable
    Write-Host "Normal matrix exit: $LASTEXITCODE"
    Write-Host '=== Matrix: explicit COM MTA initialization ==='
    & $probe --diagnose-vbcable --com-mta
    Write-Host "COM MTA matrix exit: $LASTEXITCODE"
    Write-Host '=== Matrix: actual desktop QApplication context ==='
    & $probe --diagnose-vbcable --gui-context
    Write-Host "GUI matrix exit: $LASTEXITCODE"
    Write-Host '=== Unchanged end-to-end transport acceptance test ==='
    Probe '--vbcable'
    Write-Host 'PASS: fresh official VB-CABLE installation and actual audio sample round trip.'
} catch {
    Report
    throw
} finally {
    Remove-Item -LiteralPath $work -Recurse -Force -ErrorAction SilentlyContinue
}
# Retain cable for the next desktop installer test; GitHub disposes of the VM.
