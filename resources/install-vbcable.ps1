# Invoked by SameRoomVoice only after explicit user consent. Do not elevate
# PowerShell, change execution policy, disable security, or restart Windows.
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
$work = $null
try {
    if (-not [Environment]::Is64BitOperatingSystem -or $env:PROCESSOR_ARCHITECTURE -ne 'AMD64') {
        throw 'Automatic VB-CABLE installation currently requires Windows x64.'
    }
    $work = Join-Path ([IO.Path]::GetTempPath()) ('SameRoomVoice-VBCABLE-' + [Guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Path $work | Out-Null
    $archive = Join-Path $work 'VBCABLE_Driver_Pack46.zip'
    $url = 'https://download.vb-audio.com/Download_CABLE/VBCABLE_Driver_Pack46.zip'
    # Pin the observed package bytes; never silently accept a changed archive.
    # Fingerprint is independently reported (not vendor-published); see test plan.
    $expected = 'bc44e8974191a5a2427d6c979e2dab08dbb09925f3f435dfa2f0ba3e45b6eb90'
    [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
    Invoke-WebRequest -Uri $url -OutFile $archive -UseBasicParsing -MaximumRedirection 0 -TimeoutSec 60
    if ((Get-Item -LiteralPath $archive).Length -gt 8MB -or
        (Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash -ne $expected) {
        throw 'Unexpected VB-CABLE archive. Nothing was installed.'
    }
    $payload = Join-Path $work 'payload'
    Expand-Archive -LiteralPath $archive -DestinationPath $payload
    $setup = Join-Path $payload 'VBCABLE_Setup_x64.exe'
    if (-not (Test-Path -LiteralPath $setup -PathType Leaf)) { throw 'Expected installer not found.' }
    $signature = Get-AuthenticodeSignature -LiteralPath $setup
    if ($signature.Status -ne 'Valid' -or -not $signature.SignerCertificate) {
        throw 'Installer does not have a valid Authenticode signature.'
    }
    $publisher = $signature.SignerCertificate.GetNameInfo(
        [System.Security.Cryptography.X509Certificates.X509NameType]::SimpleName, $false)
    if ($publisher -notin @('Vincent Burel', 'VB-Audio Software', 'VB-AUDIO', 'VB-Audio')) {
        throw 'Unexpected installer publisher.'
    }
    # Vendor GUI deliberately retained; Windows displays its normal UAC prompt.
    # Only the setup executable is elevated, and it uses the verified archive.
    $result = Start-Process -FilePath $setup -WorkingDirectory $payload -Verb RunAs -PassThru -Wait
    if ($result.ExitCode -notin @(0, 3010)) { throw ('Installer exit code: ' + $result.ExitCode) }
    Write-Output 'SRV_VBCABLE_SETUP_FINISHED'
    exit 0
} catch {
    Write-Error -Message $_.Exception.Message -ErrorAction Continue
    exit 1
} finally {
    if ($work) { Remove-Item -LiteralPath $work -Recurse -Force -ErrorAction SilentlyContinue }
}
