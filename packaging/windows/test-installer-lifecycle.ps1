# Windows CI integration test: real Inno installation, inert driver helper.
# Only the distinct CI Fixture product identity and files are touched.
$ErrorActionPreference = 'Stop'
$iscc = Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'Inno Setup 6/ISCC.exe'
$fixture = (Resolve-Path (Join-Path $PSScriptRoot '../../build/Release/srv_installer_fixture.exe')).Path
$work = Join-Path ([IO.Path]::GetTempPath()) ("srv-lifecycle-" + [guid]::NewGuid())
$appDir = Join-Path $env:ProgramFiles 'SameRoomVoice CI Fixture'
$key = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\SameRoomVoice.CI.Fixture_is1'
$runKey = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Run'
$name = 'SameRoomVoice.CI.Fixture'
function Run-Setup($exe, [string[]]$arguments) {
    $process = Start-Process -FilePath $exe -ArgumentList $arguments -Wait -PassThru
    if ($process.ExitCode -ne 0) { throw "Process failed: $($process.ExitCode) ($exe)" }
}
function Require($condition, $message) { if (!$condition) { throw $message } }
if ((Test-Path $appDir) -or (Test-Path $key) -or (Get-ItemProperty $runKey -Name $name -ErrorAction SilentlyContinue)) {
    throw 'CI fixture must start clean; refusing to modify preexisting state'
}
try {
    $payload = Join-Path $work 'payload'
    $output = Join-Path $work 'output'
    New-Item -ItemType Directory -Force -Path "$payload/app","$payload/driver",$output | Out-Null
    Copy-Item $fixture "$payload/app/SameRoomVoice.exe"
    Copy-Item $fixture "$payload/srv_driver_setup.exe"
    foreach ($file in @('SameRoomVoiceAudio.inf','SameRoomVoiceAudio.sys','SameRoomVoiceAudio.cat')) {
        Set-Content -LiteralPath "$payload/driver/$file" -Value 'INERT FIXTURE - NO KERNEL DRIVER'
    }
    foreach ($version in @('0.0.1','0.0.2')) {
        Set-Content "$payload/app/version.txt" $version
        & $iscc '/DLifecycleFixture=1' "/DAppVersion=$version" "/DPayloadDir=$payload" "/DOutputPath=$output" "$PSScriptRoot/SameRoomVoice.iss"
        if ($LASTEXITCODE -ne 0) { throw "Fixture compiler failed: $version" }
    }
    $args = @('/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART','/SP-')
    Run-Setup "$output/SameRoomVoice-Setup-0.0.1-x64.exe" ($args + @('/TASKS=autostart'))
    Require (Test-Path "$appDir/driver/srv-driver-state.txt") 'Missing installed ownership journal'
    Require ((Get-ItemProperty $key).DisplayVersion -eq '0.0.1') 'Missing initial uninstall registration'
    Require ((Get-ItemProperty $runKey -Name $name).$name -like '*--startup') 'Startup registration missing'
    Run-Setup "$output/SameRoomVoice-Setup-0.0.2-x64.exe" ($args + @('/TASKS=autostart'))
    Require ((Get-ItemProperty $key).DisplayVersion -eq '0.0.2') 'Upgrade registration failed'
    Require ((Get-Content "$appDir/version.txt").Trim() -eq '0.0.2') 'Upgrade files incorrect'
    Remove-Item "$appDir/version.txt"
    Run-Setup "$output/SameRoomVoice-Setup-0.0.2-x64.exe" ($args + @('/TASKS='))
    Require (Test-Path "$appDir/version.txt") 'Repair failed to replace missing application file'
    Require (!(Get-ItemProperty $runKey -Name $name -ErrorAction SilentlyContinue)) 'Startup opt-out failed'
    $uninstaller = Get-ChildItem $appDir -Filter 'unins*.exe' | Select-Object -First 1
    Run-Setup $uninstaller.FullName @('/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART')
    Require (!(Test-Path $key)) 'Uninstall registration remains'
    Require (!(Test-Path "$appDir/SameRoomVoice.exe")) 'App binary remains'
    Require (!(Test-Path "$appDir/driver/srv-driver-state.txt")) 'Driver fixture journal remains'
    Require (!(Get-ItemProperty $runKey -Name $name -ErrorAction SilentlyContinue)) 'Startup entry remains'
    Write-Host 'PASS: real Windows installer lifecycle: clean install, app upgrade, repair, startup opt-out, uninstall (simulated driver)'
} finally {
    if (Test-Path $appDir) {
        $uninstaller = Get-ChildItem $appDir -Filter 'unins*.exe' | Select-Object -First 1
        if ($uninstaller) { Start-Process $uninstaller.FullName -ArgumentList '/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART' -Wait }
    }
    if (Test-Path $work) { Remove-Item $work -Recurse -Force }
}
