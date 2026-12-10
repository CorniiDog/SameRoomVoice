# Shared process runner for verified disposable guest scripts.
# Defining this function performs no operations. Only fixed arguments from
# the CI harness are supplied; no shell interpretation or elevation changes.
function Invoke-SrvGuestProcess {
    param(
        [Parameter(Mandatory=$true)][string]$File,
        [string]$Arguments = '',
        [Parameter(Mandatory=$true)][string]$WorkingDirectory,
        [ValidateRange(1,600000)][int]$TimeoutMs = 60000,
        [switch]$Capture
    )
    $ErrorActionPreference = 'Stop'
    $info = [System.Diagnostics.ProcessStartInfo]::new()
    $info.FileName = $File
    $info.Arguments = $Arguments
    $info.WorkingDirectory = $WorkingDirectory
    $info.UseShellExecute = $false
    $info.RedirectStandardOutput = $Capture.IsPresent
    $info.RedirectStandardError = $Capture.IsPresent
    $process = [System.Diagnostics.Process]::new()
    $process.StartInfo = $info
    try {
        # Own the process handle from creation through exit-code retrieval.
        # Start-Process -PassThru can return an object without a retained
        # handle (notably for fast-exiting Windows PowerShell 5.1 children).
        if (!$process.Start()) { throw "Could not start: $File" }
        $handle = $process.Handle
        if ($handle -eq [IntPtr]::Zero) { throw "Process handle unavailable: $File" }
        $clock = [System.Diagnostics.Stopwatch]::StartNew()
        if ($Capture) {
            # Drain both streams concurrently so neither pipe can block exit.
            $outTask = $process.StandardOutput.ReadToEndAsync()
            $errTask = $process.StandardError.ReadToEndAsync()
        }
        if (!$process.WaitForExit($TimeoutMs)) {
            try { $process.Kill(); $null = $process.WaitForExit(5000) } catch {}
            throw "Process timed out: $File $Arguments"
        }
        $code = $process.ExitCode
        if ($null -eq $code -or $code -isnot [int]) {
            throw "Process exited without a valid integer exit code: $File $Arguments"
        }
        $stdout = ''
        $stderr = ''
        if ($Capture) {
            $remaining = [Math]::Max(0, $TimeoutMs - [int]$clock.ElapsedMilliseconds)
            $tasks = [System.Threading.Tasks.Task[]]@($outTask,$errTask)
            if (![System.Threading.Tasks.Task]::WaitAll($tasks,$remaining)) {
                throw "Process output did not drain before deadline: $File $Arguments"
            }
            $stdout = $outTask.Result
            $stderr = $errTask.Result
        }
        [pscustomobject]@{
            ExitCode = $code
            HexCode = ('0x{0:X8}' -f $code)
            Stdout = $stdout
            Stderr = $stderr
        }
    } finally {
        $process.Dispose()
    }
}
