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
