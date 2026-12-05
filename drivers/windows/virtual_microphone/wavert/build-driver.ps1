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
    # NuGet restore does not necessarily add WDK executables to MSBuild's PATH.
    $wdk = Join-Path $UpstreamRoot 'packages/Microsoft.Windows.WDK.x64.10.0.28000.3231'
    $stamp = Get-ChildItem -LiteralPath $wdk -Recurse -File -Filter stampinf.exe |
        Sort-Object @{Expression={if ($_.DirectoryName -match '[\\/]x64([\\/]|$)') {0} else {1}}} |
        Select-Object -First 1
    if (!$stamp) {
        $kits = Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'Windows Kits/10'
        if (Test-Path $kits) {
            $stamp = Get-ChildItem -LiteralPath $kits -Recurse -File -Filter stampinf.exe |
                Where-Object {$_.FullName -match '10\.0\.28000\.0'} | Select-Object -First 1
        }
    }
    if (!$stamp) { throw 'Pinned WDK StampInf executable not found; inspect restored WDK tool layout.' }
    Write-Host "Using StampInf: $($stamp.FullName)"
    # The native WDK NuGet package carries x64 verifier binaries; do not
    # launch the x86 MSBuild host, which requests x86\InfVerif.dll.
    $buildHost = (Get-Command msbuild.exe -ErrorAction Stop).Source
    Write-Host "MSBuild host: $buildHost"
    if ($buildHost -notmatch '[\\/]amd64[\\/]') {
        throw 'Expected the x64 MSBuild host. Set msbuild-architecture: x64.'
    }
    Get-ChildItem -LiteralPath $wdk -Recurse -File -Filter InfVerif.dll |
        ForEach-Object { Write-Host "WDK verifier: $($_.FullName)" }
    $env:Path = "$($stamp.DirectoryName);$env:Path"
    msbuild "/p:StampInfToolPath=$($stamp.DirectoryName)" audio/simpleaudiosample/SimpleAudioSample.sln /m /p:Configuration=Release /p:Platform=x64 /p:SignMode=Off /p:DriverSign=false /p:RunCodeAnalysis=false
    if ($LASTEXITCODE -ne 0) { throw 'Experimental WaveRT driver compilation failed' }
    $driver = Get-ChildItem audio/simpleaudiosample -Recurse -Filter SameRoomVoiceAudio.sys
    if (!$driver) { throw 'Expected native driver binary not found' }
    $driver | ForEach-Object { Write-Host "Built $($_.FullName) (not installable/release-approved)" }
} finally {
    Pop-Location
}
