# Parse only. Never dot-source either full guest script or perform guest actions.
$ErrorActionPreference = 'Stop'
$folder = Join-Path $PSScriptRoot 'vm-ci\vbcable'
$guards = @()
foreach ($name in @('srv-guest-bootstrap.ps1','srv-guest-test.ps1')) {
    $file = Join-Path $folder $name
    $tokens = $null
    $errors = $null
    $ast = [System.Management.Automation.Language.Parser]::ParseFile($file,[ref]$tokens,[ref]$errors)
    if ($errors.Count -ne 0) {
        foreach ($err in $errors) { Write-Host "$($err.Extent.StartLineNumber): $($err.Message)" }
        throw "PowerShell parser rejected $name"
    }
    $guard = @($ast.FindAll({
        param($node)
        $node -is [System.Management.Automation.Language.FunctionDefinitionAst] -and $node.Name -eq 'Assert-DisposableGuest'
    },$true))
    $calls = @($ast.FindAll({
        param($node)
        $node -is [System.Management.Automation.Language.CommandAst] -and $node.GetCommandName() -eq 'Assert-DisposableGuest'
    },$true))
    $tries = @($ast.EndBlock.Statements | Where-Object { $_ -is [System.Management.Automation.Language.TryStatementAst] })
    if ($guard.Count -ne 1 -or $calls.Count -ne 1 -or $tries.Count -ne 1) {
        throw "Expected exactly one guard definition, one invocation and one top-level try in $name"
    }
    if ($tries[0].Body.Statements[0].Extent.Text -ne $calls[0].Extent.Text) {
        throw "Guest guard must be the first action in the top-level try: $name"
    }
    $guards += $guard[0].Extent.Text
    Write-Host "PASS: $name parsed in PowerShell $($PSVersionTable.PSVersion); unique first-action guest guard"
}
if ($guards[0] -cne $guards[1]) { throw 'Guest UUID guards differ' }
# Execute only the parsed, isolated guard with in-memory mocked dependencies.
# No actual WMI, filesystem mutation, installer, service or shutdown calls.
function Test-Guard([string]$expected,[string]$actual,[bool]$markerPresent,[int]$driveType,[string]$volumeName,[bool]$requireMedia,[bool]$accept) {
    function Get-CimInstance($ClassName,$Filter) {
        switch ($ClassName) {
            'Win32_ComputerSystem' { [pscustomobject]@{Manufacturer='QEMU';Model='SRV-VBCABLE-CI'} }
            'Win32_ComputerSystemProduct' { [pscustomobject]@{UUID=$actual} }
            'Win32_LogicalDisk' { [pscustomobject]@{DriveType=$driveType;VolumeName=$volumeName} }
            default { throw "Unexpected mocked WMI query: $ClassName" }
        }
    }
    function Test-Path($LiteralPath,$PathType) { $markerPresent }
    function Get-Content($LiteralPath,[switch]$Raw) { $expected }
    function Report([string]$message) {}
    function Require($condition,$message) { if (!$condition) { throw $message } }
    . ([scriptblock]::Create($guards[0]))
    $passed = $true
    try { Assert-DisposableGuest 'D:\SRV-DISPOSABLE-GUEST.txt' $requireMedia }
    catch { $passed = $false; if ($_.Exception.Message -notlike 'Dedicated disposable guest identity did not match*') { throw } }
    if ($passed -ne $accept) { throw "Unexpected guest guard result: expected=$expected actual=$actual marker=$markerPresent drive=$driveType label=$volumeName requireMedia=$requireMedia" }
}
$id = '0c5c851d-a304-4a99-bc8e-9fbe2f001987'
$other = '11223344-5566-7788-99aa-bbccddeeff00'
$empty = [guid]::Empty.ToString()
Test-Guard $id $id.ToUpperInvariant() $true 5 'SRV_CI' $true $true
Test-Guard $id $other $true 5 'SRV_CI' $true $false
Test-Guard 'invalid' $id $true 5 'SRV_CI' $true $false
Test-Guard $empty $empty $true 5 'SRV_CI' $true $false
Test-Guard $id $id $false 5 'SRV_CI' $true $false
Test-Guard $id $id $true 3 'SRV_CI' $true $false
Test-Guard $id $id $true 5 'WRONG' $true $false
Test-Guard $id $id $true 3 'guest-disk' $false $true
Test-Guard $id $other $true 3 'guest-disk' $false $false
Write-Host 'PASS: all nine isolated guest identity cases'


# Exercise the actual shared process helper on harmless local subprocesses.
# Neither complete guest script is executed; no guest services/registry/
# installers/reboot operations can run on the hosted Windows test machine.
$processFile = Join-Path $folder 'srv-guest-process.ps1'
$tokens = $null
$errors = $null
$processAst = [System.Management.Automation.Language.Parser]::ParseFile($processFile,[ref]$tokens,[ref]$errors)
if ($errors.Count) { $errors | Format-List; throw 'Guest process helper parser errors' }
$definitions = @($processAst.EndBlock.Statements)
if ($definitions.Count -ne 1 -or
    $definitions[0] -isnot [System.Management.Automation.Language.FunctionDefinitionAst] -or
    $definitions[0].Name -ne 'Invoke-SrvGuestProcess') {
    throw 'Unexpected top-level actions in guest process helper'
}
. ([scriptblock]::Create($definitions[0].Extent.Text))
function Check-ProcessResult($result,[int]$expected) {
    if ($result.ExitCode -isnot [int] -or $result.ExitCode -ne $expected -or
        $result.HexCode -ne ('0x{0:X8}' -f $expected)) {
        throw "Invalid process result: expected $expected, received $($result.ExitCode) / $($result.HexCode)"
    }
}
$cmd = Join-Path $env:SystemRoot 'System32\cmd.exe'
$cwd = $env:RUNNER_TEMP
if (!$cwd) { $cwd = [IO.Path]::GetTempPath() }
foreach ($i in 1..12) {
    $r = Invoke-SrvGuestProcess -File $cmd -Arguments '/d /c exit /b 0' -WorkingDirectory $cwd -TimeoutMs 10000 -Capture
    Check-ProcessResult $r 0
}
$r = Invoke-SrvGuestProcess -File $cmd -Arguments '/d /c exit /b 7' -WorkingDirectory $cwd -TimeoutMs 10000 -Capture
Check-ProcessResult $r 7
$r = Invoke-SrvGuestProcess -File $cmd -Arguments '/d /c exit /b 3010' -WorkingDirectory $cwd -TimeoutMs 10000
Check-ProcessResult $r 3010
$r = Invoke-SrvGuestProcess -File $cmd -Arguments '/d /c exit /b -1073741515' -WorkingDirectory $cwd -TimeoutMs 10000 -Capture
Check-ProcessResult $r -1073741515
$ps = Join-Path $env:SystemRoot 'System32\WindowsPowerShell\v1.0\powershell.exe'
$source = '[Console]::Out.Write("o"*131072); [Console]::Error.Write("e"*131072); exit 9'
$encoded = [Convert]::ToBase64String([Text.Encoding]::Unicode.GetBytes($source))
$r = Invoke-SrvGuestProcess -File $ps -Arguments "-NoProfile -NonInteractive -EncodedCommand $encoded" -WorkingDirectory $cwd -TimeoutMs 20000 -Capture
Check-ProcessResult $r 9
if ($r.Stdout.Length -ne 131072 -or $r.Stderr.Length -ne 131072) { throw 'Concurrent output capture truncated' }
$source = 'Start-Sleep -Seconds 30; exit 0'
$encoded = [Convert]::ToBase64String([Text.Encoding]::Unicode.GetBytes($source))
$timedOut = $false
try {
    $null = Invoke-SrvGuestProcess -File $ps -Arguments "-NoProfile -NonInteractive -EncodedCommand $encoded" -WorkingDirectory $cwd -TimeoutMs 1000 -Capture
} catch {
    if ($_.Exception.Message -notlike 'Process timed out:*') { throw }
    $timedOut = $true
}
if (!$timedOut) { throw 'Timed-out process accepted' }
$failedStart = $false
try {
    $missing = Join-Path $cwd ('srv-no-such-process-' + [guid]::NewGuid().ToString() + '.exe')
    $null = Invoke-SrvGuestProcess -File $missing -WorkingDirectory $cwd -TimeoutMs 1000 -Capture
} catch { $failedStart = $true }
if (!$failedStart) { throw 'Failed process launch accepted' }
Write-Host 'PASS: process runner fast exits, nonzero/NTSTATUS exits, installer reboot code, dual-stream capture, timeout and failed launch'
