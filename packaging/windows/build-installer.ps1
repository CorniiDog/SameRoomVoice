param(
    [Parameter(Mandatory = $true)][string]$NativeAppDir,
    [Parameter(Mandatory = $true)][string]$SignedDriverDir,
    [Parameter(Mandatory = $true)][string]$DriverHelper,
    [Parameter(Mandatory = $true)][string]$Iscc,
    [Parameter(Mandatory = $true)][string]$Version,
    [string]$OutputDir = "out/installer"
)

$ErrorActionPreference = 'Stop'
if ($Version -notmatch '^\d+\.\d+\.\d+(\.\d+)?$') {
    throw 'Version must be a numeric application version.'
}

$NativeAppDir = (Resolve-Path -LiteralPath $NativeAppDir).Path
$SignedDriverDir = (Resolve-Path -LiteralPath $SignedDriverDir).Path
$DriverHelper = (Resolve-Path -LiteralPath $DriverHelper).Path
$Iscc = (Resolve-Path -LiteralPath $Iscc).Path
$OutputDir = [System.IO.Path]::GetFullPath($OutputDir)

function Require-File([string]$Path) {
    if (!(Test-Path -LiteralPath $Path -PathType Leaf)) {
        throw "Missing required release input: $Path"
    }
}

function Require-Signature([string]$Path) {
    Require-File $Path
    if ((Get-AuthenticodeSignature -LiteralPath $Path).Status -ne 'Valid') {
        throw "Valid signature required: $Path"
    }
}

$exe = Join-Path $NativeAppDir 'SameRoomVoice.exe'
$manifestPath = Join-Path $NativeAppDir 'native-endpoint-ready.json'
Require-Signature $exe
Require-Signature $DriverHelper
Require-File $manifestPath
$manifest = Get-Content -LiteralPath $manifestPath -Raw | ConvertFrom-Json
if ($manifest.nativeEndpointOnly -ne $true -or
    $manifest.hardwareId -ne 'ROOT\SAMEROOMVOICE' -or
    $manifest.appSha256 -ne (Get-FileHash -LiteralPath $exe -Algorithm SHA256).Hash) {
    throw 'Native endpoint release manifest missing or inconsistent. Do not package the old cable-dependent application.'
}

$driverFiles = @('SameRoomVoiceAudio.inf', 'SameRoomVoiceAudio.sys', 'SameRoomVoiceAudio.cat')
foreach ($file in $driverFiles) {
    Require-File (Join-Path $SignedDriverDir $file)
}
Require-Signature (Join-Path $SignedDriverDir 'SameRoomVoiceAudio.cat')

# The release manifest is a build gate, not a substitute for signed-driver and VM validation.
# Never generate it for a cable-dependent app or manually override this check.
$stage = Join-Path ([System.IO.Path]::GetTempPath()) ("srv-installer-" + [guid]::NewGuid())
try {
    New-Item -ItemType Directory -Path "$stage/app", "$stage/driver", $OutputDir -Force | Out-Null
    Copy-Item -Path "$NativeAppDir/*" -Destination "$stage/app" -Recurse
    foreach ($file in $driverFiles) {
        Copy-Item -LiteralPath (Join-Path $SignedDriverDir $file) -Destination "$stage/driver"
    }
    Copy-Item -LiteralPath $DriverHelper -Destination "$stage/srv_driver_setup.exe"
    & $Iscc "/DAppVersion=$Version" "/DPayloadDir=$stage" "/DOutputPath=$OutputDir" "$PSScriptRoot/SameRoomVoice.iss"
    if ($LASTEXITCODE -ne 0) {
        throw "Inno Setup failed: $LASTEXITCODE"
    }
    Write-Host 'Installer compiled. Sign the installer and verify install/uninstall on a Windows VM before distribution.'
} finally {
    if (Test-Path -LiteralPath $stage) {
        Remove-Item -LiteralPath $stage -Recurse -Force
    }
}
