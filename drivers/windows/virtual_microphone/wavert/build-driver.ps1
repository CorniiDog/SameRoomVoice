param([Parameter(Mandatory = $true)][string]$UpstreamRoot)
$ErrorActionPreference = 'Stop'
$UpstreamRoot = (Resolve-Path -LiteralPath $UpstreamRoot).Path
python "$PSScriptRoot/prepare_sample.py" $UpstreamRoot
if ($LASTEXITCODE -ne 0) { throw 'Native WaveRT overlay failed' }
Push-Location $UpstreamRoot
try {
    # Use exactly the SDK/WDK release referenced by the pinned sample.
    foreach ($package in @('Microsoft.Windows.SDK.CPP', 'Microsoft.Windows.SDK.CPP.x64', 'Microsoft.Windows.WDK.x64')) {
        nuget install $package -Version 10.0.28000.3231 -OutputDirectory packages -NonInteractive
        if ($LASTEXITCODE -ne 0) { throw "WDK restore failed: $package" }
    }
    msbuild audio/simpleaudiosample/SimpleAudioSample.sln /m /p:Configuration=Release /p:Platform=x64 /p:SignMode=Off /p:DriverSign=false /p:RunCodeAnalysis=false
    if ($LASTEXITCODE -ne 0) { throw 'Experimental WaveRT driver compilation failed' }
    $driver = Get-ChildItem audio/simpleaudiosample -Recurse -Filter SameRoomVoiceAudio.sys
    if (!$driver) { throw 'Expected native driver binary not found' }
    $driver | ForEach-Object { Write-Host "Built $($_.FullName) (not installable/release-approved)" }
} finally {
    Pop-Location
}
