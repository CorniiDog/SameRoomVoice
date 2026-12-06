param(
    [Parameter(Mandatory=$true)][string]$AppDir,
    [Parameter(Mandatory=$true)][string]$DriverHelper,
    [Parameter(Mandatory=$true)][string]$UnsignedDriverDir,
    [Parameter(Mandatory=$true)][string]$WdkRoot,
    [Parameter(Mandatory=$true)][string]$UpstreamLicense,
    [string]$OutputDir = 'out/dev-vm-package',
    [string]$Version = '0.1.0'
)
$ErrorActionPreference = 'Stop'
if ($Version -notmatch '^\d+\.\d+\.\d+(\.\d+)?$') { throw 'Invalid version' }
$AppDir = (Resolve-Path $AppDir).Path
$DriverHelper = (Resolve-Path $DriverHelper).Path
$UnsignedDriverDir = (Resolve-Path $UnsignedDriverDir).Path
$WdkRoot = (Resolve-Path $WdkRoot).Path
$UpstreamLicense = (Resolve-Path $UpstreamLicense).Path
$OutputDir = [IO.Path]::GetFullPath($OutputDir)
if (Test-Path $OutputDir) { throw 'Output directory must not exist' }
$kits = Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'Windows Kits/10'
function Find-Tool([string]$Name, [string[]]$Roots) {
    foreach ($root in $Roots) {
        if (!(Test-Path $root)) { continue }
        $tool = Get-ChildItem $root -Recurse -File -Filter $Name |
            Where-Object {$_.DirectoryName -match '[\\/]x64([\\/]|$)|[\\/]x86([\\/]|$)'} |
            Sort-Object @{Expression={if ($_.DirectoryName -match '[\\/]x64([\\/]|$)') {0} else {1}}} |
            Select-Object -First 1
        if ($tool) { return $tool.FullName }
    }
    throw "Required tool not found: $Name"
}
$signTool = Find-Tool 'signtool.exe' @($WdkRoot, "$kits/bin")
$inf2cat = Find-Tool 'inf2cat.exe' @($WdkRoot)
$iscc = Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'Inno Setup 6/ISCC.exe'
if (!(Test-Path $iscc)) { throw 'Inno Setup compiler required' }
$stage = Join-Path ([IO.Path]::GetTempPath()) ("srv-dev-" + [guid]::NewGuid())
$cert = $null
try {
    New-Item -ItemType Directory -Force -Path "$stage/app","$stage/driver","$stage/installer",$OutputDir | Out-Null
    Copy-Item "$AppDir/*" "$stage/app" -Recurse
    Copy-Item $DriverHelper "$stage/srv_driver_setup.exe"
    foreach ($file in @('SameRoomVoiceAudio.inf','SameRoomVoiceAudio.sys')) {
        Copy-Item (Join-Path $UnsignedDriverDir $file) "$stage/driver"
    }
    # Ten-year validity applies only to this self-signed test certificate.
    # A fresh nonexportable private key is created per build and destroyed below.
    # This is not Microsoft kernel-mode signing or a reusable release credential.
    $testCertificateNotAfter = (Get-Date).AddYears(10)
    $cert = New-SelfSignedCertificate -Type CodeSigningCert -Subject ("CN=SameRoomVoice Development Test " + [guid]::NewGuid()) -CertStoreLocation Cert:\CurrentUser\My -KeyAlgorithm RSA -KeyLength 2048 -KeyExportPolicy NonExportable -HashAlgorithm SHA256 -NotAfter $testCertificateNotAfter
    if ([Math]::Abs(($cert.NotAfter - $testCertificateNotAfter).TotalMinutes) -gt 1) {
        throw 'Development certificate validity does not match the ten-year policy'
    }
    Write-Host ("Development-only certificate expires: " + $cert.NotAfter.ToString('o'))
    $thumb = $cert.Thumbprint
    Export-Certificate -Cert $cert -FilePath "$OutputDir/SameRoomVoice-TEST.cer" | Out-Null
    function Sign-File([string]$File) {
        & $signTool sign /fd SHA256 /sha1 $thumb $File
        if ($LASTEXITCODE -ne 0) { throw "Test signing failed: $File" }
        if ((Get-AuthenticodeSignature -LiteralPath $File).SignerCertificate.Thumbprint -ne $thumb) {
            throw "Unexpected signer: $File"
        }
    }
    Sign-File "$stage/driver/SameRoomVoiceAudio.sys"
    # Catalog hashes must reflect the signed SYS.
    & $inf2cat "/driver:$stage/driver" '/os:10_GE_X64' /uselocaltime
    if ($LASTEXITCODE -ne 0) { throw 'Inf2Cat signability validation failed' }
    Sign-File "$stage/driver/SameRoomVoiceAudio.cat"
    Sign-File "$stage/app/SameRoomVoice.exe"
    Sign-File "$stage/app/srv_native_audio_probe.exe"
    Sign-File "$stage/srv_driver_setup.exe"
    Copy-Item $UpstreamLicense "$stage/app/Microsoft-MS-PL-LICENSE.txt"
    $signCommand = '/Ssrvtest=$q' + $signTool + '$q sign /fd SHA256 /sha1 ' + $thumb + ' $f'
    & $iscc '/DDevelopmentBuild=1' "/DAppVersion=$Version" "/DPayloadDir=$stage" "/DOutputPath=$stage/installer" $signCommand "$PSScriptRoot/SameRoomVoice.iss"
    if ($LASTEXITCODE -ne 0) { throw 'Development setup signing/compilation failed' }
    $setup = "$stage/installer/SameRoomVoice-Setup-$Version-x64.exe"
    if ((Get-AuthenticodeSignature -LiteralPath $setup).SignerCertificate.Thumbprint -ne $thumb) { throw 'Wrong setup signer' }
    Copy-Item $setup "$OutputDir/SameRoomVoice-DEV-TEST-VM-Setup-$Version-x64.exe"
    Copy-Item "$stage/driver" "$OutputDir/driver" -Recurse
    Copy-Item $UpstreamLicense "$OutputDir/Microsoft-MS-PL-LICENSE.txt"
    Copy-Item "$PSScriptRoot/DEV-TESTING.md","$PSScriptRoot/test-native-vm.ps1" $OutputDir
    Get-ChildItem $OutputDir -Recurse -File | Get-FileHash -Algorithm SHA256 |
        ForEach-Object {"$($_.Hash)  $($_.Path.Substring($OutputDir.Length+1))"} |
        Set-Content "$OutputDir/SHA256SUMS.txt"
    Write-Host 'Created development-only test-signed package. No private key exported.'
} catch {
    if (Test-Path $OutputDir) { Remove-Item $OutputDir -Recurse -Force }
    throw
} finally {
    if ($cert) { Remove-Item "Cert:\CurrentUser\My\$($cert.Thumbprint)" -DeleteKey -ErrorAction Stop }
    if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
}
