# CI-only fixture, NOT included in desktop dist or installer.
# Call only after the hosted-runner or unique disposable-guest guard succeeds.
function Set-CiCaptureConsent {
    $root = 'SOFTWARE\Microsoft\Windows\CurrentVersion\CapabilityAccessManager\ConsentStore\microphone'
    $snapshots = @()
    try {
        foreach ($path in @($root,"$root\NonPackaged")) {
            $key = [Microsoft.Win32.Registry]::CurrentUser.CreateSubKey($path)
            try {
                $exists = $key.GetValueNames() -contains 'Value'
                $old = $key.GetValue('Value',$null)
                $kind = if ($exists) { $key.GetValueKind('Value') } else { [Microsoft.Win32.RegistryValueKind]::String }
                $snapshots += [pscustomobject]@{Path=$path;Exists=$exists;Value=$old;Kind=$kind}
                $key.SetValue('Value','Allow',[Microsoft.Win32.RegistryValueKind]::String)
                $key.Flush()
                if ($key.GetValue('Value') -cne 'Allow') { throw "CI capture consent did not update: $path" }
            } finally { $key.Dispose() }
        }
        Start-Sleep -Seconds 3
        return $snapshots
    } catch {
        Restore-CiCaptureConsent $snapshots
        throw
    }
}
function Restore-CiCaptureConsent($snapshots) {
    foreach ($snapshot in @($snapshots)) {
        if ($null -eq $snapshot) { continue }
        $key = [Microsoft.Win32.Registry]::CurrentUser.OpenSubKey($snapshot.Path,$true)
        if ($null -eq $key) { throw "Missing CI consent key on restoration: $($snapshot.Path)" }
        try {
            if ($snapshot.Exists) { $key.SetValue('Value',$snapshot.Value,$snapshot.Kind) }
            else { $key.DeleteValue('Value',$false) }
            $key.Flush()
        } finally { $key.Dispose() }
    }
}
