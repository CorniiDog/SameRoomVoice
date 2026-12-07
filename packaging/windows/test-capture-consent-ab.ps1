# Temporary A/B/A experiment. Never shipped or run against a user's PC.
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $false
if ($env:GITHUB_ACTIONS -ne 'true' -or $env:RUNNER_ENVIRONMENT -ne 'github-hosted' -or
    $env:RUNNER_OS -ne 'Windows' -or $env:RUNNER_ARCH -ne 'X64' -or
    $env:GITHUB_REF -ne 'refs/heads/temp/vbcable-root-cause') {
    throw 'Refusing consent experiment outside the disposable hosted test branch.'
}
$root = (Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
$probe = Join-Path $root 'dist/srv_native_audio_probe.exe'
if (!(Test-Path -LiteralPath $probe -PathType Leaf)) { throw 'Diagnostic probe missing' }
function Require($condition,$message) { if (!$condition) { throw $message } }
function Invoke-Probe([string]$arg,[string]$label) {
    $log = Join-Path $env:RUNNER_TEMP ('srv-consent-' + [guid]::NewGuid().ToString() + '.log')
    try {
        $process = Start-Process -FilePath $probe -WorkingDirectory (Split-Path -Parent $probe) -ArgumentList $arg -PassThru -RedirectStandardOutput $log -RedirectStandardError "$log.err"
        if (!$process.WaitForExit(90000)) {
            try { $process.Kill() } catch {}
            throw "Probe timed out: $label"
        }
        $content = ((Get-Content -LiteralPath $log -Raw) + [Environment]::NewLine + (Get-Content -LiteralPath "$log.err" -Raw))
        Write-Host "CONSENT_EXPERIMENT: $label exit=$($process.ExitCode)"
        Write-Host $content
        [pscustomobject]@{ExitCode=$process.ExitCode;Log=$content}
    } finally {
        Remove-Item -LiteralPath $log,"$log.err" -ErrorAction SilentlyContinue
    }
}
function Test-CaptureDenied($result) {
    return ($result.ExitCode -ne 0 -and $result.Log -match '=== Native WASAPI capture ===[\s\S]*?Initialize\(shared, 100ms\): 0x80070005')
}
function CaptureId($result) {
    $match = [regex]::Match($result.Log,'Diagnostic capture endpoint ID: ([^\r\n]+)')
    Require $match.Success 'Capture endpoint identity missing'
    return $match.Groups[1].Value.Trim()
}
# No physical mic capture: the diagnostic probe verifies the base cable pair
# and opens only those two virtual endpoints, never the default microphone.
$present = Invoke-Probe '--vbcable-present' 'verified virtual pair present'
Require ($present.ExitCode -eq 0) 'Vendor installation or verified endpoint pair missing'
$path = 'SOFTWARE\Microsoft\Windows\CurrentVersion\CapabilityAccessManager\ConsentStore\microphone'
$key = [Microsoft.Win32.Registry]::CurrentUser.OpenSubKey($path,$true)
Require ($null -ne $key) 'Current-user consent key not found; no changes'
$changed = $false
try {
    $old = $key.GetValue('Value',$null)
    Require ($old -ceq 'Deny') "Expected original consent Deny, found '$old'; no change made"
    $kind = $key.GetValueKind('Value')
    Require ($kind -eq [Microsoft.Win32.RegistryValueKind]::String) 'Unexpected consent value type'
    $baseline = Invoke-Probe '--diagnose-vbcable' 'A: original Deny'
    Require (Test-CaptureDenied $baseline) 'Original access denial was not reproduced; no change made'
    $endpoint = CaptureId $baseline
    # Explicitly allow capture for this ephemeral CI account only. Do not
    # touch HKLM, Group Policy, service security, or driver signing.
    $changed = $true
    $key.SetValue('Value','Allow',$kind)
    $key.Flush()
    Require ($key.GetValue('Value') -ceq 'Allow') 'Consent change did not take effect'
    Start-Sleep -Seconds 3
    $allowed = Invoke-Probe '--diagnose-vbcable' 'B: temporary Allow'
    Require ((CaptureId $allowed) -eq $endpoint) 'Endpoint changed; experiment not comparable'
    $roundTrip = Invoke-Probe '--vbcable' 'B: strict PCM integrity'
    Require ($allowed.Log -match 'Native WASAPI capture frames transferred: [1-9][0-9]*, packets: [1-9][0-9]*') 'Native capture did not transfer frames after allowing access'
    Require ($allowed.ExitCode -eq 0) 'Qt diagnostic matrix did not transfer capture and render bytes'
    Require ($roundTrip.ExitCode -eq 0) 'Full PCM integrity test failed despite permission change'
} finally {
    if ($changed) {
        $key.SetValue('Value',$old,$kind)
        $key.Flush()
        Require ($key.GetValue('Value') -ceq $old) 'Failed to restore original consent'
        Write-Host 'CONSENT_EXPERIMENT: original Deny restored'
    }
    $key.Dispose()
}
Start-Sleep -Seconds 3
$restored = Invoke-Probe '--diagnose-vbcable' 'A2: restored Deny'
Require ((CaptureId $restored) -eq $endpoint) 'Endpoint changed after restoration'
Require (Test-CaptureDenied $restored) 'Restored consent did not reproduce denial; causal test incomplete'
Write-Host 'PASS: deny-allow-deny on identical cable endpoint; native capture and strict Qt PCM round trip passed only with Allow'
